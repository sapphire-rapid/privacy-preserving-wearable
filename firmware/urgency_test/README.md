# urgency_test

On-device test of the urgency state machine `firmware/common/urgency.{h,c}` (pure C99, no RIOT).
The same vectors (`vectors.h`) run on the host (`host/test_urgency.c`, gcc) and on the XIAO (`main.c`).

```
# host (17 vectors, 59 checkpoints)
gcc -std=c99 -Wall -Wextra -Werror -pedantic -I../common -I. host/test_urgency.c ../common/urgency.c -o /tmp/test_urgency && /tmp/test_urgency
# board: double-tap reset, then
UF2_SOFTDEV=DROP make flash          # builds with -Werror
```

## Levels

U4 lying and (HR abnormal >= 30 s or skin contact without beats >= 10 s); U3 lying (still 60 s after a fall trigger);
U2 post-fall / just recovered; U1 still >= 60 s and HR outside 50..100 for >= 30 s; U0 otherwise. The output rises
immediately and falls only after the computed level stayed lower for 30 s. All thresholds are `#define`s in `urgency.h`.

Interpretations to confirm (the spec left them open):
* `RECOVERED` is evaluated for exactly one tick (level U2), then the state returns to `NONE`; the 30 s output hold does the rest.
* When the output falls it falls to the highest level computed during the hold window, so a lying person who recovers steps
  down U3 -> U2 -> U0 (about 60 s).
* The tick carrying `fall_trigger` only starts the fall; the 60 s lying and 5 s recovery counts begin with the next tick.
* Recovery from LYING counts non-still seconds cumulatively from the moment LYING was entered.

## Results (`results/urgency_test.log`, build `d06fe94`, XIAO nRF52840 Sense, prototype 1)

* Host: 17/17 vectors PASS (59 checkpoints); three mutations (`HOLD_S=29`, `HR_LO=49`, `LIE_S=59`) make 4, 1 and 3 vectors fail.
* Device: 17/17 vectors PASS (59 checkpoints) + 2/2 real-pipeline vectors (window 0 of `test_windows.h` through
  `fall_imu/pipeline.c` raises the trigger, p = 0.9999 -> U2 then U3; ADL window 6, p = 0.6295 -> no trigger, U0), in 4 consecutive
  reports with no resets.
* `urgency.o`: 360 B text, 0 data, 0 bss (arm-none-eabi-gcc -Os, Cortex-M4F). `sizeof(urg_t)` = 18 B.
* Time per `urgency_update()` (`ztimer_usec`): average 2.05 us over 10000 calls (identical in all four reports); worst single
  call 41-52 us, which is interrupt preemption (two back-to-back timer reads alone show up to 22 us), not work done by the function.

`results/urgency_test_first_flash_failed.log`: the first flash had the default ~1.5 kB main stack and printed truncated lines
while USB kept re-enumerating; `THREAD_STACKSIZE_MAIN=4096` + `printf_float` fixed it (as in `power_profile`).
