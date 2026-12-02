/*
 * urgency_test - on-device run of the urgency state machine.
 *
 *   * every vector of vectors.h (the same ones the host test runs) through firmware/common/urgency.c
 *   * two vectors whose fall trigger comes from the REAL fall pipeline (fall_imu/pipeline.c, thr 0.835)
 *     fed with a window of the existing test_windows.h instead of an injected trigger
 *   * worst-case microseconds of one urgency_update() (ztimer_usec), plus the cost of the timer
 *     read itself and a 10000-call average
 * No sensors are used. The whole report is printed every ~10 s so a host that opens USB late sees it.
 */
#include <stdint.h>
#include <stdio.h>

#include "ztimer.h"

#include "urgency.h"
#include "vectors.h"
#include "pipeline.h"
#include "test_windows.h"

#ifndef APP_GIT_REV
#define APP_GIT_REV "unknown"
#endif

static fall_pipe_t _pipe;

static uint32_t _now_us(void)
{
    return ztimer_now(ZTIMER_USEC);
}

/* Window `wi` of test_windows.h through the real pipeline, then 1 Hz urgency ticks: the trigger the
 * pipeline raises (if any) is the tick-1 fall_trigger; afterwards the board is still. */
static int _real_pipeline_vector(int wi, int expect_trigger, uint8_t expect_at_1, uint8_t expect_at_61,
                                 uint8_t expect_at_end, uint32_t *worst_us)
{
    const TestWindow *w = &test_windows[wi];
    fall_ev_t ev;
    int trig = 0;
    float p = 0.0f;
    fall_pipe_reset(&_pipe);
    for (int k = 0; k < WIN_SAMPLES; k++) {
        fall_pipe_push(&_pipe, w->xyz[k][0], w->xyz[k][1], w->xyz[k][2], &ev);
        if (ev.window) {
            p = ev.prob;
        }
        if (ev.trigger) {
            trig = 1;
        }
    }
    urg_t u;
    urgency_init(&u);
    int fails = 0;
    uint8_t lv[3] = { 0, 0, 0 };
    for (int tick = 1; tick <= 70; tick++) {
        urg_in_t in = { .fall_trigger = (tick == 1) && trig, .still = (tick != 1), .hr_valid = true,
                        .hr_bpm = 70, .skin_contact = true, .beat_seen = true };
        uint32_t t0 = _now_us();
        uint8_t l = urgency_update(&u, &in);
        uint32_t d = _now_us() - t0;
        if (d > *worst_us) {
            *worst_us = d;
        }
        if (tick == 1) { lv[0] = l; }
        if (tick == 61) { lv[1] = l; }
        if (tick == 70) { lv[2] = l; }
    }
    fails += (trig != expect_trigger) + (lv[0] != expect_at_1) + (lv[1] != expect_at_61) + (lv[2] != expect_at_end);
    printf("URGTEST real-pipeline win=%d p=%.4f pipeline_trigger=%d (expect %d) U@1=%u U@61=%u U@70=%u %s\n",
           wi, (double)p, trig, expect_trigger, lv[0], lv[1], lv[2], fails ? "FAIL" : "PASS");
    return fails == 0;
}

static void _run_all(void)
{
    uint32_t worst_us = 0;
    int pass = 0;
    int chk = 0;
    printf("URGTEST begin build=%s vectors=%d sizeof(urg_t)=%u thresholds: REST_S=%d HR=%d..%d HR_ABN_S=%d LIE_S=%d RECOVER_S=%d NOBEAT_S=%d HOLD_S=%d\n",
           APP_GIT_REV, URG_N_VECTORS, (unsigned)sizeof(urg_t), URG_REST_S, URG_HR_LO, URG_HR_HI,
           URG_HR_ABN_S, URG_LIE_S, URG_RECOVER_S, URG_NOBEAT_S, URG_HOLD_S);
    for (int i = 0; i < URG_N_VECTORS; i++) {
        urg_fail_t f[4];
        const urg_vec_t *v = &URG_VECTORS[i];
        int nf = urg_run_vector(v, _now_us, &worst_us, f, 4);
        chk += v->nchk;
        printf("URGTEST vec %02d chk=%u %s | %s\n", i + 1, (unsigned)v->nchk, nf ? "FAIL" : "PASS", v->name);
        for (int k = 0; k < nf && k < 4; k++) {
            printf("URGTEST   tick %u expected U%u got U%u\n", (unsigned)f[k].tick, (unsigned)f[k].expect, (unsigned)f[k].got);
        }
        pass += (nf == 0);
    }
    int rp = 0;
    rp += _real_pipeline_vector(0, 1, 2, 3, 3, &worst_us);   /* fall impact window: trigger -> U2 -> U3 */
    rp += _real_pipeline_vector(6, 0, 0, 0, 0, &worst_us);   /* ADL window (p=0.63): no trigger -> U0   */

    /* timing: cost of reading the timer, then 10000 updates cycling through a few input patterns */
    uint32_t ovh_min = UINT32_MAX, ovh_max = 0;
    for (int i = 0; i < 1000; i++) {
        uint32_t a = _now_us();
        uint32_t b = _now_us();
        uint32_t d = b - a;
        if (d < ovh_min) { ovh_min = d; }
        if (d > ovh_max) { ovh_max = d; }
    }
    urg_t u;
    urgency_init(&u);
    static const urg_in_t pat[4] = {
        { false, true, true, 70, true, true }, { true, false, true, 45, true, true },
        { false, true, false, 0, true, false }, { false, true, true, 140, true, true },
    };
    uint32_t t0 = _now_us();
    for (int i = 0; i < 10000; i++) {
        (void)urgency_update(&u, &pat[(i >> 3) & 3]);
    }
    uint32_t tot = _now_us() - t0;
    printf("URGTEST timing worst_update_us=%lu (ztimer_usec read overhead: min %lu max %lu us) avg_over_10000=%lu ns\n",
           (unsigned long)worst_us, (unsigned long)ovh_min, (unsigned long)ovh_max, (unsigned long)(tot / 10u));
    printf("URGTEST SUMMARY vectors %d/%d PASS (%d checkpoints), real-pipeline %d/2 PASS => %s\n", pass, URG_N_VECTORS, chk, rp,
           (pass == URG_N_VECTORS && rp == 2) ? "ALL PASS" : "FAIL");
}

int main(void)
{
    ztimer_sleep(ZTIMER_MSEC, 3000);        /* let the host open the CDC port */
    while (1) {
        _run_all();
        ztimer_sleep(ZTIMER_MSEC, 8000);
    }
    return 0;
}
