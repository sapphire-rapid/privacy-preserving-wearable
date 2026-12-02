/*
 * power_profile - average current per hardware state, measured with a
 * multimeter in series with the battery (USB unplugged).
 *
 * Boot: 5 s settle (everything off), then the 7-phase schedule below, repeated
 * forever. Every phase starts with N LED blinks (50 ms on / 250 ms off,
 * N = phase number), then the LED stays off and the board holds that state
 * for PP_PHASE_MS (60 s). Phases are identifiable without serial.
 *
 *   1 baseline   radio SLEEP, IMU power-down, MAX30102 SHDN, CPU idle
 *   2 imu        IMU 26 Hz DRDY sampling + 9 features + LR per window
 *   3 max        MAX30102 SpO2 100 Hz, FIFO drained every 100 ms + HR peaks
 *   4 sense      2 + 3 (full sensing load)
 *   5 rx         radio listening (IDLE), sensors off
 *   6 rx_tx      5 + one 8-byte UDP packet to [ff02::1]:8888 every 3 s
 *   7 node       4 + 6 = the real HR node duty
 *
 * Reused unchanged (compiled from their home dirs, see Makefile):
 *   fall_imu/imu.c, fall_imu/pipeline.c (+ fall_features.h, fall_model.h)
 *   mesh/mesh_node/max30102_hr.c
 *
 * Serial build: one PHASE line at the end of each phase, handed to a
 * lowest-priority logger thread through a drop-on-full queue, so the schedule
 * can never block on USB (RIOT's CDC-ACM stdio spins while its TX buffer is
 * full, e.g. host opened the port and then stopped reading).
 * Battery build (PP_BATTERY=1): stdio_null, no USB stack, nothing printed.
 */
#include <stdint.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>

#include "board.h"
#include "irq.h"
#include "msg.h"
#include "thread.h"
#include "ztimer.h"
#include "periph/i2c.h"
#include "lsm6dsxx_internal.h"

#include "net/gnrc.h"
#include "net/gnrc/netif.h"
#include "net/netopt.h"
#include "net/sock/udp.h"
#include "net/ipv6/addr.h"

#include "imu.h"
#include "pipeline.h"
#include "max30102_hr.h"

#if !PP_BATTERY
#include "schedstatistics.h"
#endif

#ifndef PP_SETTLE_MS
#define PP_SETTLE_MS        (5000U)
#endif
#ifndef PP_PHASE_MS
#define PP_PHASE_MS         (60000U)
#endif
#define PP_BLINK_ON_MS      (50U)
#define PP_BLINK_OFF_MS     (250U)
#define PP_POLL_MS          (100U)      /* = mesh_node POLL_PERIOD_MS */
#define PP_TX_PERIOD_MS     (3000U)     /* = mesh_node HR SEND_PERIOD_MS */
#define PP_TX_PORT          (8888U)

/* MAX30102 (same bus/address as max30102_hr.c) */
#define MAX_I2C             I2C_DEV(0)
#define MAX_ADDR            (0x57)
#define MAX_REG_MODE_CONFIG (0x09)
#define MAX_REG_PART_ID     (0xFF)
#define MAX_PART_ID         (0x15)
#define MAX_MODE_SHDN       (0x80)
#define MAX_MODE_SPO2       (0x03)

/* LSM6DS3TR-C (same bus/address as fall_imu/imu.c) */
#define IMU_I2C             LSM6DSXX_PARAM_I2C
#define IMU_ADDR            LSM6DSXX_PARAM_ADDR

typedef struct {
    const char *name;
    bool imu;
    bool max;
    bool radio_rx;          /* false: NETOPT_STATE_SLEEP, true: NETOPT_STATE_IDLE */
    bool tx;
} phase_t;

static const phase_t _phases[] = {
    { "baseline", false, false, false, false },
    { "imu",      true,  false, false, false },
    { "max",      false, true,  false, false },
    { "sense",    true,  true,  false, false },
    { "rx",       false, false, true,  false },
    { "rx_tx",    false, false, true,  true  },
    { "node",     true,  true,  true,  true  },
};
#define N_PHASES    (sizeof(_phases) / sizeof(_phases[0]))

/* wire format of mesh_node's uplink: { uint32 seq; uint16 bpm; uint16 rank } */
typedef struct __attribute__((packed)) {
    uint32_t seq;
    uint16_t bpm;
    uint16_t rank;
} pp_pkt_t;
_Static_assert(sizeof(pp_pkt_t) == 8, "8-byte packet");

typedef struct {
    uint32_t imu_samples;
    uint32_t imu_windows;
    uint32_t lr_triggers;
    uint32_t fifo_reads;
    uint32_t fifo_ovf;
    int32_t  fifo_ovf_at_ms;    /* phase time of the first poll that saw an overflow, -1: none */
    uint32_t pkts;
    uint32_t tx_err;
} counters_t;

static bool _imu_ok, _max_ok;
static bool _imu_on, _max_on;
static uint8_t _ctrl2_g_init;       /* CTRL2_G as lsm6dsxx_init() left it (gyro 52 Hz) */
static uint8_t _ctrl2_g;            /* CTRL2_G read back after powering the gyro down */
static gnrc_netif_t *_netif;
static fall_pipe_t _pipe;
static uint32_t _seq;

/* ---- serial logger (serial build only) ------------------------------------- */
#if !PP_BATTERY
#define LOG_SLOTS       (12U)       /* > LOG_QUEUE + 1: a slot is never reused in flight */
#define LOG_QUEUE       (8U)        /* power of two (msg queue) */
#define LOG_LINE        (384U)      /* longest PHASE line is ~255 chars at 3-digit counts */

static char _log_buf[LOG_SLOTS][LOG_LINE];
static unsigned _log_wr;
static uint32_t _log_drop;
static kernel_pid_t _log_pid = KERNEL_PID_UNDEF;
static char _log_stack[THREAD_STACKSIZE_DEFAULT];
static msg_t _log_q[LOG_QUEUE];

static void *_logger(void *arg)
{
    (void)arg;
    msg_init_queue(_log_q, LOG_QUEUE);
    while (1) {
        msg_t m;
        msg_receive(&m);
        /* may spin inside CDC-ACM if a host holds the port but does not read;
         * at the lowest priority this only steals idle time, never schedule time */
        fputs((const char *)m.content.ptr, stdout);
        fflush(stdout);
    }
    return NULL;
}

/* format + hand over; never blocks, drops the line if the queue is full */
__attribute__((format(printf, 1, 2)))
static void _log(const char *fmt, ...)
{
    if (_log_pid == KERNEL_PID_UNDEF) {
        return;
    }
    char *slot = _log_buf[_log_wr % LOG_SLOTS];
    va_list ap;
    va_start(ap, fmt);
    int n = vsnprintf(slot, LOG_LINE, fmt, ap);
    va_end(ap);
    if (n >= (int)LOG_LINE) {           /* truncated: keep the line terminated */
        slot[LOG_LINE - 2] = '\n';
    }
    msg_t m = { .content.ptr = slot };
    if (msg_try_send(&m, _log_pid) == 1) {
        _log_wr++;
    }
    else {
        _log_drop++;
    }
}
#define LOG(...)    _log(__VA_ARGS__)
#else
#define LOG(...)    do { } while (0)
#endif

/* ---- helpers ------------------------------------------------------------------ */
static void _sleep_until(uint32_t deadline)
{
    int32_t wait = (int32_t)(deadline - ztimer_now(ZTIMER_MSEC));
    if (wait > 0) {
        ztimer_sleep(ZTIMER_MSEC, (uint32_t)wait);
    }
}

/* sleep in <= PP_POLL_MS steps; a MAX30102 that stays on across a phase
 * boundary keeps being drained (its 32-sample FIFO lasts 320 ms at 100 Hz) */
static void _sleep_polling(uint32_t ms)
{
    while (ms) {
        uint32_t d = (ms > PP_POLL_MS) ? PP_POLL_MS : ms;
        ztimer_sleep(ZTIMER_MSEC, d);
        if (_max_on) {
            hr_poll();
        }
        ms -= d;
    }
}

static void _blink(unsigned n)
{
    for (unsigned i = 0; i < n; i++) {
        LED0_ON;
        _sleep_polling(PP_BLINK_ON_MS);
        LED0_OFF;
        _sleep_polling(PP_BLINK_OFF_MS);
    }
    LED0_OFF;
}

static int _i2c_wr(i2c_t dev, uint8_t addr, uint8_t reg, uint8_t val)
{
    i2c_acquire(dev);
    int r = i2c_write_reg(dev, addr, reg, val, 0);
    i2c_release(dev);
    return r;
}

static int _i2c_rd(i2c_t dev, uint8_t addr, uint8_t reg, uint8_t *val)
{
    i2c_acquire(dev);
    int r = i2c_read_reg(dev, addr, reg, val, 0);
    i2c_release(dev);
    return r;
}

/* IMU: power-down = ODR_XL = 0 (FS bits kept, so imu_set_odr_hz() restores
 * CTRL1_XL to 0x24); power-up = accel 26 Hz (fall_model.h) + the DRDY sampler.
 * The gyroscope stays powered down (CTRL2_G = 0x00) in every phase: the fall
 * model (acc9 LR) uses the accelerometer only. */
static void _imu_set(bool on)
{
    if (!_imu_ok || on == _imu_on) {
        return;
    }
    if (on) {
        imu_set_odr_hz(SAMPLE_RATE_HZ);
        fall_pipe_reset(&_pipe);
        imu_start();
    }
    else {
        imu_stop();
        uint8_t c1 = 0;
        if (_i2c_rd(IMU_I2C, IMU_ADDR, LSM6DSXX_REG_CTRL1_XL, &c1) == 0) {
            _i2c_wr(IMU_I2C, IMU_ADDR, LSM6DSXX_REG_CTRL1_XL, c1 & 0x0F);
        }
    }
    _imu_on = on;
}

/* MAX30102: on = hr_init() (reset + SpO2 100 Hz + LED PA 0x24, unchanged from
 * mesh_node); off = MODE_CONFIG.SHDN (LEDs off, ~0.7 uA typ.) */
static void _max_set(bool on)
{
    if (!_max_ok || on == _max_on) {
        return;
    }
    if (on) {
        if (hr_init() != 0) {
            LOG("[WARN] MAX30102 hr_init failed, sensor part of this phase skipped\n");
            return;
        }
    }
    else {
        _i2c_wr(MAX_I2C, MAX_ADDR, MAX_REG_MODE_CONFIG, MAX_MODE_SHDN | MAX_MODE_SPO2);
    }
    _max_on = on;
}

static void _radio_set(bool rx)
{
    if (!_netif) {
        return;
    }
    netopt_state_t st = rx ? NETOPT_STATE_IDLE : NETOPT_STATE_SLEEP;
    int r = gnrc_netapi_set(_netif->pid, NETOPT_STATE, 0, &st, sizeof(st));
    if (r < 0 && r != -EALREADY) {      /* -EALREADY: already in that state */
        LOG("[WARN] NETOPT_STATE %s failed (%d)\n", rx ? "IDLE" : "SLEEP", r);
    }
}

#if !PP_BATTERY
/* radio state read back from the driver (submac: SLEEP = off, IDLE = RX) */
static const char *_radio_state_str(void)
{
    if (!_netif) {
        return "MISSING";
    }
    netopt_state_t st;
    if (gnrc_netapi_get(_netif->pid, NETOPT_STATE, 0, &st, sizeof(st)) < 0) {
        return "?";
    }
    switch (st) {
    case NETOPT_STATE_SLEEP: return "sleep";
    case NETOPT_STATE_IDLE:  return "rx";
    case NETOPT_STATE_RX:    return "rx";
    case NETOPT_STATE_TX:    return "tx";
    default:                 return "other";
    }
}
#endif

static void _send(counters_t *c)
{
    sock_udp_ep_t remote = { .family = AF_INET6, .port = PP_TX_PORT,
                             .netif = _netif->pid };
    ipv6_addr_set_all_nodes_multicast((ipv6_addr_t *)&remote.addr.ipv6,
                                      IPV6_ADDR_MCAST_SCP_LINK_LOCAL);
    pp_pkt_t pkt = { .seq = _seq++, .bpm = _max_ok ? hr_bpm() : 0, .rank = 0 };
    ssize_t r = sock_udp_send(NULL, &pkt, sizeof(pkt), &remote);
    if (r == (ssize_t)sizeof(pkt)) {
        c->pkts++;
    }
    else {
        c->tx_err++;
    }
}

static void _imu_drain(counters_t *c)
{
    imu_sample_t s;
    fall_ev_t ev;
    while (imu_pop(&s)) {
        c->imu_samples++;
        fall_pipe_push(&_pipe, (float)s.x_mg / 1000.0f, (float)s.y_mg / 1000.0f,
                       (float)s.z_mg / 1000.0f, &ev);
        if (ev.window) {
            c->imu_windows++;
        }
        if (ev.trigger) {
            c->lr_triggers++;
        }
    }
}

#if !PP_BATTERY
/* time with no thread scheduled: with no idle thread (cortex-m), schedstatistics
 * accounts it to slot KERNEL_PID_UNDEF (sched_statistics_cb, core/sched.c) */
static uint64_t _idle_us(void)
{
    unsigned s = irq_disable();
    uint64_t v = sched_pidlist[KERNEL_PID_UNDEF].runtime_us;
    irq_restore(s);
    return v;
}
#endif

/* ---- one phase -------------------------------------------------------------------- */
static void _run_phase(unsigned idx, uint32_t cycle)
{
    const phase_t *ph = &_phases[idx];
    unsigned num = idx + 1;

    _blink(num);

    _radio_set(ph->radio_rx);
    _imu_set(ph->imu);
    _max_set(ph->max);
    bool imu_active = ph->imu && _imu_on;
    bool max_active = ph->max && _max_on;
    bool tx_active = ph->tx && _netif;

    /* flush what accumulated during the blinks / state change, outside the window
     * (the MAX30102 is also drained while blinking, see _sleep_polling()) */
    counters_t c = { 0 };
    if (max_active) {
        hr_poll();
    }
    if (imu_active) {
        _imu_drain(&c);
    }
    c = (counters_t){ .fifo_ovf_at_ms = -1 };
    uint32_t ovf0 = hr_overflows();
#if !PP_BATTERY
    uint64_t idle0 = _idle_us();
#endif
    uint32_t t0 = ztimer_now(ZTIMER_MSEC);
    uint32_t t_end = t0 + PP_PHASE_MS;
    uint32_t next_poll = t0 + PP_POLL_MS;
    uint32_t next_tx = t0 + PP_TX_PERIOD_MS;
    if (tx_active) {
        _send(&c);              /* first packet at phase start, then every 3 s */
    }

    while ((int32_t)(t_end - ztimer_now(ZTIMER_MSEC)) > 0) {
        /* next wake-up: 100 ms poll if a sensor runs, else the next TX, else the end */
        uint32_t wake = t_end;
        if ((imu_active || max_active) && (int32_t)(next_poll - wake) < 0) {
            wake = next_poll;
        }
        if (tx_active && (int32_t)(next_tx - wake) < 0) {
            wake = next_tx;
        }
        _sleep_until(wake);
        uint32_t now = ztimer_now(ZTIMER_MSEC);

        if ((imu_active || max_active) && (int32_t)(now - next_poll) >= 0) {
            next_poll += PP_POLL_MS;
            if (max_active) {
                uint32_t ovf_before = hr_overflows();
                hr_poll();
                c.fifo_reads++;
                if (c.fifo_ovf_at_ms < 0 && hr_overflows() != ovf_before) {
                    c.fifo_ovf_at_ms = (int32_t)(now - t0);
                }
            }
            if (imu_active) {
                _imu_drain(&c);
            }
        }
        if (tx_active && (int32_t)(now - next_tx) >= 0) {
            next_tx += PP_TX_PERIOD_MS;
            if ((int32_t)(t_end - now) > 0) {
                _send(&c);
            }
        }
    }

    uint32_t dur = ztimer_now(ZTIMER_MSEC) - t0;
    c.fifo_ovf = hr_overflows() - ovf0;

#if !PP_BATTERY
    uint64_t idle = _idle_us() - idle0;
    uint8_t c1 = 0xFF, c2 = 0xFF;       /* IMU config read back (0xFF: no IMU/read error) */
    if (_imu_ok) {
        _i2c_rd(IMU_I2C, IMU_ADDR, LSM6DSXX_REG_CTRL1_XL, &c1);
        _i2c_rd(IMU_I2C, IMU_ADDR, LSM6DSXX_REG_CTRL2_G, &c2);
    }
    uint64_t dur_us = (uint64_t)dur * 1000U;
    unsigned act_x100 = (idle >= dur_us) ? 0
                      : (unsigned)(((dur_us - idle) * 10000U) / dur_us);
    LOG("PHASE %u/%u cycle=%lu name=%s dur_ms=%lu cpu_active=%u.%02u%% "
        "imu_win=%lu lr_trig=%lu imu_samples=%lu imu_ovr=%lu "
        "fifo_reads=%lu fifo_ovf=%lu fifo_ovf_at_ms=%ld pkts=%lu tx_err=%lu bpm=%u "
        "imu=%s ctrl1_xl=0x%02X ctrl2_g=0x%02X max=%s radio=%s radio_end=%s log_drop=%lu\n",
        num, (unsigned)N_PHASES, (unsigned long)cycle, ph->name, (unsigned long)dur,
        act_x100 / 100, act_x100 % 100,
        (unsigned long)c.imu_windows, (unsigned long)c.lr_triggers,
        (unsigned long)c.imu_samples, (unsigned long)(imu_active ? imu_overruns() : 0),
        (unsigned long)c.fifo_reads, (unsigned long)c.fifo_ovf, (long)c.fifo_ovf_at_ms,
        (unsigned long)c.pkts, (unsigned long)c.tx_err,
        (unsigned)(max_active ? hr_bpm() : 0),
        imu_active ? "on" : (_imu_ok ? "off" : "MISSING"), c1, c2,
        max_active ? "on" : (_max_ok ? "off" : "MISSING"),
        _netif ? (ph->radio_rx ? "rx" : "sleep") : "MISSING",
        _radio_state_str(), (unsigned long)_log_drop);
#else
    (void)dur;
    (void)cycle;
#endif
}

int main(void)
{
    LED0_OFF;
#if !PP_BATTERY
    _log_pid = thread_create(_log_stack, sizeof(_log_stack), THREAD_PRIORITY_MIN,
                             THREAD_CREATE_STACKTEST, _logger, NULL, "log");
#endif

    /* radio */
    _netif = gnrc_netif_iter(NULL);

    /* IMU: fall_imu init (accel 26 Hz FS 16 g, BDU; lsm6dsxx_init() also starts
     * the gyro at 52 Hz), then power the gyro down right away and read it back */
    _imu_ok = (imu_init() == 0);
    if (_imu_ok) {
        _imu_on = true;
        if (_i2c_rd(IMU_I2C, IMU_ADDR, LSM6DSXX_REG_CTRL2_G, &_ctrl2_g_init) != 0) {
            _ctrl2_g_init = 0xFF;
        }
        _i2c_wr(IMU_I2C, IMU_ADDR, LSM6DSXX_REG_CTRL2_G, 0x00);
        if (_i2c_rd(IMU_I2C, IMU_ADDR, LSM6DSXX_REG_CTRL2_G, &_ctrl2_g) != 0) {
            _ctrl2_g = 0xFF;
        }
        _imu_set(false);
    }

    /* MAX30102: probe PART_ID first so a bare XIAO never touches the driver */
    uint8_t part = 0;
    int pr = _i2c_rd(MAX_I2C, MAX_ADDR, MAX_REG_PART_ID, &part);
    _max_ok = (pr == 0 && part == MAX_PART_ID);
    if (_max_ok) {
        _max_on = false;
        _i2c_wr(MAX_I2C, MAX_ADDR, MAX_REG_MODE_CONFIG, MAX_MODE_SHDN | MAX_MODE_SPO2);
    }

    _radio_set(false);

    /* settle (also gives a serial host time to open the port) */
    ztimer_sleep(ZTIMER_MSEC, PP_SETTLE_MS);

    LOG("\n### power_profile %s phases=%u phase_ms=%u settle_ms=%u poll_ms=%u tx_ms=%u\n",
        PP_BATTERY ? "battery" : "serial", (unsigned)N_PHASES, (unsigned)PP_PHASE_MS,
        (unsigned)PP_SETTLE_MS, (unsigned)PP_POLL_MS, (unsigned)PP_TX_PERIOD_MS);
    LOG("INIT imu=%s ctrl2_g_init=0x%02X ctrl2_g=0x%02X (gyro %s) odr=%u Hz thr=%.3f max30102=%s (probe rc=%d id=0x%02X) "
        "netif=%d\n",
        _imu_ok ? "ok" : "FAIL", _ctrl2_g_init, _ctrl2_g,
        (_ctrl2_g & 0xF0) ? "ON" : "off", (unsigned)SAMPLE_RATE_HZ, (double)FALL_PROB_THR,
        _max_ok ? "ok" : "MISSING", pr, part, _netif ? (int)_netif->pid : -1);
    if (!_max_ok) {
        LOG("[WARN] MAX30102 not found on I2C_DEV(0)/0x%02X: phases 3/4/7 keep their "
            "timing but run without the HR sensor\n", MAX_ADDR);
    }
    if (!_imu_ok) {
        LOG("[WARN] LSM6DS3TR-C init failed: phases 2/4/7 run without the IMU\n");
    }
    if (!_netif) {
        LOG("[WARN] no network interface: radio phases run without radio\n");
    }

    for (uint32_t cycle = 1; ; cycle++) {
        for (unsigned i = 0; i < N_PHASES; i++) {
            _run_phase(i, cycle);
        }
    }
    return 0;
}
