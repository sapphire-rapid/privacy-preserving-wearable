# power_profile: average current per hardware state

Firmware for measuring the HR node's average current, one hardware state at a time,
with a multimeter in series with the battery. Each phase is marked by LED blinks,
so no serial connection is needed during the measurement.

It runs the real code, compiled unchanged from its home directories through
`reuse/Makefile`:

| Reused file | What it does here |
|---|---|
| `../fall_imu/imu.c` | LSM6DS3TR-C on I2C_DEV(1)/0x6A, DRDY-gated sampling, accelerometer 26 Hz (`CTRL1_XL = 0x24`); gyroscope powered down here (see below) |
| `../fall_imu/pipeline.c` + `include/fall_features.h`, `fall_model.h` | 52-sample window, stride 13, 9 features + LR, trigger at p ≥ 0.835 |
| `../mesh/mesh_node/max30102_hr.c` | MAX30102 SpO2 mode 100 Hz, LED PA 0x24, FIFO drained every 100 ms, HR peak detector |
| `../mesh/rpl_tuning.mk` | TX power +8 dBm (its RPL settings do nothing here: `gnrc_rpl` is not built in) |

## Schedule

The firmware waits 5 s after power-on (everything off), then runs phases 1 to 7 and
repeats them forever. Each phase starts with **N short blinks** (50 ms on, 250 ms off,
where N is the phase number). Then the LED stays off and the board holds that state
for **60 s**.

| Phase | Blinks | State held for 60 s |
|--:|--:|---|
| 1 | 1 | **baseline**: radio `NETOPT_STATE_SLEEP`, IMU powered down (ODR_XL = 0, gyro off), MAX30102 shutdown (`MODE_CONFIG.SHDN`), CPU idle |
| 2 | 2 | **IMU only**: accelerometer 26 Hz DRDY sampling + features + LR on every window (gyro off) |
| 3 | 3 | **MAX30102 only**: SpO2 mode at 100 Hz, FIFO read every 100 ms + HR algorithm |
| 4 | 4 | **IMU + MAX30102 + inference** (full sensing load) |
| 5 | 5 | **radio listening** (`NETOPT_STATE_IDLE`), sensors off |
| 6 | 6 | **radio listening + TX**: one 8-byte UDP packet to `[ff02::1]:8888` every 3 s (link-local multicast, no RPL) |
| 7 | 7 | **everything** (4 + 6): the real HR node duty |

One cycle takes about 7 min 10 s (7 × 60 s, plus 8.4 s of blinks, plus a few ms of
state changes). If the MAX30102 is missing, the timing stays the same and phases
3, 4 and 7 run without the sensor.

## Builds

Every flash needs a manual double-tap on reset (UF2 bootloader) and `UF2_SOFTDEV=DROP`:

```sh
make -C firmware/power_profile flash UF2_SOFTDEV=DROP              # (a) serial
make -C firmware/power_profile flash UF2_SOFTDEV=DROP BATTERY=1    # (b) battery
```

* **(a) serial (default)**: prints one `PHASE` line at the end of each phase over
  USB CDC-ACM, for example:
  `PHASE 7/7 cycle=1 name=node dur_ms=60000 cpu_active=… imu_win=… lr_trig=… imu_samples=… imu_ovr=… fifo_reads=… fifo_ovf=… pkts=… tx_err=… bpm=… imu=on ctrl1_xl=0x24 ctrl2_g=0x00 max=on radio=rx radio_end=rx log_drop=0`.
  `radio` is the state the phase asked for. `radio_end` is the state read back from the
  driver at the end of the phase; the two must match. `ctrl1_xl` / `ctrl2_g` are the
  IMU registers read back at the end of the phase: `0x24` / `0x00` in the IMU phases,
  `0x04` / `0x00` otherwise. `fifo_ovf_at_ms` is the time into the phase of the first
  poll that found MAX30102 samples lost (`-1`: none). `bpm` is printed only while the
  MAX30102 is running (0 otherwise).
  `cpu_active` is 100 % minus the time no thread was scheduled (`schedstatistics`).
  It is the CPU on-time for the datasheet energy model. ISR time while the CPU is
  sleeping counts as idle. The other counters give the duty of each part (IMU
  windows, LR runs, FIFO reads, packets).
  Printing never blocks the schedule: lines go to a lowest-priority logger thread
  through a queue that drops lines when full (`log_drop`). RIOT's CDC-ACM write
  spins while its buffer is full, for example when a host keeps the port open but
  stops reading.
  **Do not use this build for current measurements.** The USB stack and
  `schedstatistics` (which keeps `ztimer_usec` running) add current.
* **(b) `BATTERY=1`**: `stdio_null`, so there is no USB device stack, no CDC-ACM and
  no `usb_board_reset`, and nothing is printed. The schedule is identical.
  **Use this build for the multimeter run.** To get back into the bootloader
  afterwards, double-tap reset (the 1200-baud touch reset is not built in).

## Measurement procedure (HR node, build b)

1. Flash build **(a)** once, open the serial port and check one full cycle
   (`MAX30102` found, no warnings, `fifo_ovf=0`, `pkts=20` in phases 6 and 7).
2. Flash build **(b)**. **Unplug USB.** From now on the battery is the only supply.
3. Set the slide switch to **off** (open). Put the multimeter on the **mA (DC)
   range** and connect its probes across the two switch terminals, so the whole
   battery current flows through the meter.
   * Choose the range before powering up and do not change it during the run.
     Switching ranges on most meters briefly opens the circuit and resets the board.
     Write down the burden voltage / resolution of the range you used.
   * If the baseline reads below the range's resolution, measure it in a separate
     run on the µA range (the board needs only the baseline phase to be steady).
4. The board boots as soon as the meter closes the circuit. Count the blinks to
   know the phase. **Read the steady value about 20 s after each phase's blinks**
   (mid-phase, after any start-up transient). In phases with periodic activity
   (100 ms sensor polls, 3 s TX), use the meter's average/REL mode if it has one,
   otherwise write down the value it settles around.
5. Record **2 full cycles** (about 15 min). Leave the probes in place for the whole run.
6. Switch the slide switch back on before removing the probes, so the board is not
   left unpowered by accident.

## Results (fill in)

Board: ______  Battery: 250 mAh LiPo, V at start ____ V  Meter / range: ______  Date: ______

| Phase | State | mA cycle 1 | mA cycle 2 | mean (mA) |
|--:|---|--:|--:|--:|
| 1 | baseline (all asleep) | | | |
| 2 | IMU only (26 Hz + features + LR) | | | |
| 3 | MAX30102 only (SpO2 100 Hz + HR) | | | |
| 4 | IMU + MAX30102 + inference | | | |
| 5 | radio listening | | | |
| 6 | radio listening + TX every 3 s | | | |
| 7 | full HR node duty (4 + 6) | | | |

Contribution of each part, with phase 1 as the floor: IMU path = 2 − 1, HR path = 3 − 1,
radio RX = 5 − 1, TX on top of RX = 6 − 5. Check for additivity: 7 ≈ 4 + 6 − 1.

## Battery life

```
life_h = 250 mAh × 0.8 / I_avg
```

`I_avg` for the real node is the **phase 7** reading (mean of the two cycles). The
factor 0.8 is the usable fraction of the nominal capacity. Example: I_avg = 7.5 mA gives
250 × 0.8 / 7.5 = 26.7 h.

## Router solicitations are disabled

The firmware is built with `CONFIG_GNRC_IPV6_NIB_NO_RTR_SOL=1`. A 6LoWPAN host keeps
sending router solicitations forever (RFC 6775 backoff, up to one every 60 s), and the
IEEE 802.15.4 SubMAC leaves the radio in RX after every transmission. In the first
test run this woke the radio during the "asleep" phases (phase 5 found it already in
RX). Without router solicitations nothing transmits on its own, and phase 6 needs only
link-local multicast.

## Known effects included in every phase (same as the real firmware)

* `ztimer_usec` (TIMER0 at 1 MHz, so HFCLK runs) stays on permanently, because
  `ztimer_ondemand` is not used. mesh_node is built the same way, so the baseline
  is the floor of *this firmware*, not of the bare chip.
* Once `imu_init()` has run, the fall_imu sampler thread wakes every 5 ms
  (`ztimer_usec`) even while stopped. This happens in phases 1, 3, 5 and 6 as well;
  `cpu_active` in build (a) shows how much it costs.
* (Not an extra cost here, but different from the existing firmware.) `lsm6dsxx_init()`
  starts the gyroscope at 52 Hz (`CTRL2_G = 0x30`), but the fall model (acc9 LR) uses
  the accelerometer only. power_profile writes `CTRL2_G = 0x00` right after init, reads
  it back (`INIT … ctrl2_g_init=0x30 ctrl2_g=0x00 (gyro off)`), and keeps the gyro off in
  every phase. For comparison (checked, not changed): fall_imu (PR #3) leaves the gyro
  running at 52 Hz. Its `imu.c` passes `gyro_odr = 52 Hz` to `lsm6dsxx_init()`, and its
  logged `i` output shows `CTRL2_G=0x30` after every successful init, including the
  final 26 Hz build `1703861`. mesh_node never initialises the IMU, so the IMU stays at
  its power-on defaults: accelerometer and gyro both powered down, but still supplied
  through P1.08 by `board_init()`.
