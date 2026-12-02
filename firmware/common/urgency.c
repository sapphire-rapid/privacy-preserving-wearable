/* urgency.c - see urgency.h. Pure C99, no dynamic memory, no library calls. */
#include <string.h>

#include "urgency.h"

static uint16_t _inc(uint16_t v)
{
    return (v == UINT16_MAX) ? v : (uint16_t)(v + 1u);
}

void urgency_init(urg_t *u)
{
    memset(u, 0, sizeof(*u));
}

static uint8_t _compute(const urg_t *u)
{
    if (u->fall == URG_FALL_LYING) {
        if (u->hr_abn_s >= URG_HR_ABN_S || u->nobeat_s >= URG_NOBEAT_S) {
            return 4;
        }
        return 3;
    }
    if (u->fall == URG_FALL_POST_FALL || u->fall == URG_FALL_RECOVERED) {
        return 2;
    }
    if (u->rest_s >= URG_REST_S && u->hr_abn_s >= URG_HR_ABN_S) {
        return 1;
    }
    return 0;
}

uint8_t urgency_update(urg_t *u, const urg_in_t *in)
{
    /* 1. counters */
    u->rest_s = in->still ? _inc(u->rest_s) : 0;
    bool hr_abn = in->hr_valid && (in->hr_bpm < URG_HR_LO || in->hr_bpm > URG_HR_HI);
    u->hr_abn_s = hr_abn ? _inc(u->hr_abn_s) : 0;
    u->nobeat_s = (in->skin_contact && !in->beat_seen) ? _inc(u->nobeat_s) : 0;

    /* 2. fall state machine (RECOVERED lives for exactly one level computation) */
    if (u->fall == URG_FALL_RECOVERED) {
        u->fall = URG_FALL_NONE;
    }
    if (in->fall_trigger) {
        u->fall = URG_FALL_POST_FALL;
        u->lie_s = 0;
        u->nonstill_s = 0;
    }
    else if (u->fall == URG_FALL_POST_FALL) {
        if (in->still) {
            u->lie_s = _inc(u->lie_s);
        }
        else {
            u->lie_s = 0;
            u->nonstill_s = _inc(u->nonstill_s);
        }
        if (u->nonstill_s >= URG_RECOVER_S) {
            u->fall = URG_FALL_RECOVERED;
        }
        else if (u->lie_s >= URG_LIE_S) {
            u->fall = URG_FALL_LYING;
            u->nonstill_s = 0;           /* recovery from LYING is counted from here */
        }
    }
    else if (u->fall == URG_FALL_LYING) {
        if (!in->still) {
            u->nonstill_s = _inc(u->nonstill_s);
        }
        if (u->nonstill_s >= URG_RECOVER_S) {
            u->fall = URG_FALL_RECOVERED;
        }
    }

    /* 3. computed level and output hysteresis */
    u->computed = _compute(u);
    if (u->computed >= u->level) {
        u->level = u->computed;
        u->lower_s = 0;
        u->lower_max = 0;
    }
    else {
        u->lower_s = _inc(u->lower_s);
        if (u->computed > u->lower_max) {
            u->lower_max = u->computed;
        }
        if (u->lower_s >= URG_HOLD_S) {
            u->level = u->lower_max;
            u->lower_s = 0;
            u->lower_max = 0;
        }
    }
    return u->level;
}
