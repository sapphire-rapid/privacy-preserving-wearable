/*
 * urgency.h - urgency level U0..U4 from fall events, stillness and heart rate.
 *
 * Pure C99, no RIOT (or any other) dependency: the same urgency.c runs on the
 * XIAO and in the host test (firmware/urgency_test/host). Call urgency_update()
 * exactly once per second.
 *
 * Inputs per 1 Hz tick (urg_in_t):
 *   fall_trigger  the fall pipeline raised a trigger during this second (event)
 *   still         accel-magnitude std over this second < URG_STILL_STD_G (the
 *                 same stillness criterion as the fall pipeline; see urg_is_still)
 *   hr_valid, hr_bpm   a valid heart-rate estimate is available this second
 *   skin_contact  the sensor is on skin (e.g. IR level above the contact threshold)
 *   beat_seen     at least one heart beat was detected during this second
 *
 * Counters (consecutive seconds, saturating at 65535):
 *   rest_s    still
 *   hr_abn_s  hr_valid && bpm outside [URG_HR_LO, URG_HR_HI]  (50..100 is normal)
 *   nobeat_s  skin_contact && !beat_seen
 *
 * Fall state:
 *   NONE      --trigger-->  POST_FALL
 *   POST_FALL --still URG_LIE_S s continuously since the trigger--> LYING
 *   POST_FALL --non-still URG_RECOVER_S s cumulative since the trigger--> RECOVERED
 *   LYING     --non-still URG_RECOVER_S s cumulative since entering LYING--> RECOVERED
 *   RECOVERED is evaluated for exactly one tick (its level is U2) and then
 *   returns to NONE; the output hold below keeps the level up.
 *   A new trigger always restarts POST_FALL.
 *   Tick convention: the tick carrying fall_trigger only starts the fall (it
 *   resets all fall counters); the continuous / cumulative counts begin with the
 *   next tick.
 *
 * Level (computed, highest match wins):
 *   U4  LYING && (hr_abn_s >= URG_HR_ABN_S || nobeat_s >= URG_NOBEAT_S)
 *   U3  LYING
 *   U2  POST_FALL or RECOVERED
 *   U1  rest_s >= URG_REST_S && hr_abn_s >= URG_HR_ABN_S   (motion gate: rest first)
 *   U0  otherwise
 *
 * Hysteresis: the output level rises immediately to the computed level and only
 * falls after the computed level has stayed below it for URG_HOLD_S consecutive
 * seconds; it then falls to the highest level computed during that window.
 */
#ifndef URGENCY_H
#define URGENCY_H

#include <stdbool.h>
#include <stdint.h>

/* ---- thresholds (override with -D on the compiler command line) -------------- */
#ifndef URG_STILL_STD_G
#define URG_STILL_STD_G   0.05f   /* accel-magnitude std below this = still (g) */
#endif
#ifndef URG_REST_S
#define URG_REST_S        60      /* U1: seconds of continuous stillness        */
#endif
#ifndef URG_HR_LO
#define URG_HR_LO         50      /* normal band is URG_HR_LO..URG_HR_HI incl.  */
#endif
#ifndef URG_HR_HI
#define URG_HR_HI         100
#endif
#ifndef URG_HR_ABN_S
#define URG_HR_ABN_S      30      /* seconds of abnormal HR                     */
#endif
#ifndef URG_LIE_S
#define URG_LIE_S         60      /* still seconds after a fall -> LYING        */
#endif
#ifndef URG_RECOVER_S
#define URG_RECOVER_S     5       /* cumulative non-still seconds -> RECOVERED  */
#endif
#ifndef URG_NOBEAT_S
#define URG_NOBEAT_S      10      /* skin contact but no beat -> U4 when LYING  */
#endif
#ifndef URG_HOLD_S
#define URG_HOLD_S        30      /* output hysteresis (seconds)                */
#endif

typedef enum {
    URG_FALL_NONE = 0,
    URG_FALL_POST_FALL,
    URG_FALL_LYING,
    URG_FALL_RECOVERED,
} urg_fall_t;

typedef struct {
    bool     fall_trigger;
    bool     still;
    bool     hr_valid;
    uint16_t hr_bpm;
    bool     skin_contact;
    bool     beat_seen;
} urg_in_t;

typedef struct {
    urg_fall_t fall;
    uint16_t   rest_s;
    uint16_t   hr_abn_s;
    uint16_t   nobeat_s;
    uint16_t   lie_s;        /* continuous still seconds since the trigger (POST_FALL) */
    uint16_t   nonstill_s;   /* cumulative non-still seconds (POST_FALL, then LYING)   */
    uint16_t   lower_s;      /* consecutive seconds the computed level is below output */
    uint8_t    lower_max;    /* highest computed level during that window              */
    uint8_t    computed;     /* level computed this tick                               */
    uint8_t    level;        /* output level 0..4 (what the node reports)              */
} urg_t;

void    urgency_init(urg_t *u);

/* One 1 Hz tick; returns the output level (0..4, i.e. U0..U4). */
uint8_t urgency_update(urg_t *u, const urg_in_t *in);

/* The shared stillness criterion, for callers that have the per-second std. */
static inline bool urg_is_still(float accel_mag_std_g)
{
    return accel_mag_std_g < URG_STILL_STD_G;
}

#endif /* URGENCY_H */
