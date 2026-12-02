/*
 * vectors.h - per-second input sequences + expected urgency level at checkpoints.
 * Header-only, no RIOT: included by host/test_urgency.c (gcc) and by main.c (XIAO),
 * so exactly the same vectors run through the same urgency.c in both places.
 *
 * A vector is a list of segments (N identical ticks; the first tick of a segment
 * with .trig also carries fall_trigger) and a list of checkpoints "after TICK
 * ticks have been executed the output level must be EXPECT". Ticks are counted
 * from 1 over the whole vector.
 */
#ifndef URG_VECTORS_H
#define URG_VECTORS_H

#include <stddef.h>
#include <stdint.h>

#include "urgency.h"

typedef struct {
    uint16_t n;          /* ticks in this segment                                  */
    bool     trig;       /* first tick of the segment carries fall_trigger         */
    bool     still;
    bool     hrv;        /* hr_valid                                               */
    uint16_t bpm;
    bool     skin;
    bool     beat;
} urg_seg_t;

typedef struct { uint16_t tick; uint8_t expect; } urg_chk_t;

typedef struct {
    const char      *name;
    const urg_seg_t *seg;
    uint8_t          nseg;
    const urg_chk_t *chk;
    uint8_t          nchk;
} urg_vec_t;

typedef struct { uint16_t tick; uint8_t expect, got; } urg_fail_t;

/* ---- segment shorthands: S(ticks, still, hr_valid, bpm, skin, beat) ---------- */
#define S(n, st, hv, b, sk, be)  { (n), false, (st), (hv), (b), (sk), (be) }
#define T(n, st, hv, b, sk, be)  { (n), true,  (st), (hv), (b), (sk), (be) }
#define REST70(n)    S(n, 1, 1, 70, 1, 1)     /* still, HR 70, on skin, beats        */
#define MOVE70(n)    S(n, 0, 1, 70, 1, 1)     /* moving, HR 70                       */
#define CHK(t, e)    { (t), (e) }

/* 1. normal rest */
static const urg_seg_t  _s01[] = { REST70(120) };
static const urg_chk_t  _c01[] = { CHK(61, 0), CHK(120, 0) };
/* 2. rest 60 s, then HR 45: 29 abnormal seconds -> U0, 30 -> U1, 31 -> U1 */
static const urg_seg_t  _s02[] = { REST70(60), S(31, 1, 1, 45, 1, 1) };
static const urg_chk_t  _c02[] = { CHK(60, 0), CHK(89, 0), CHK(90, 1), CHK(91, 1) };
/* 3a. HR 49 is abnormal (low edge) */
static const urg_seg_t  _s03a[] = { REST70(60), S(30, 1, 1, 49, 1, 1) };
static const urg_chk_t  _c03a[] = { CHK(89, 0), CHK(90, 1) };
/* 3b. HR 50 is normal */
static const urg_seg_t  _s03b[] = { REST70(60), S(60, 1, 1, 50, 1, 1) };
static const urg_chk_t  _c03b[] = { CHK(120, 0) };
/* 3c. HR 100 is normal */
static const urg_seg_t  _s03c[] = { REST70(60), S(60, 1, 1, 100, 1, 1) };
static const urg_chk_t  _c03c[] = { CHK(120, 0) };
/* 3d. HR 101 is abnormal (high edge) */
static const urg_seg_t  _s03d[] = { REST70(60), S(30, 1, 1, 101, 1, 1) };
static const urg_chk_t  _c03d[] = { CHK(89, 0), CHK(90, 1) };
/* 4. HR 140 while moving: motion gate, no U1 */
static const urg_seg_t  _s04[] = { S(120, 0, 1, 140, 1, 1) };
static const urg_chk_t  _c04[] = { CHK(60, 0), CHK(120, 0) };
/* 5. rest-time boundary: abnormal HR from the start, U1 only once rest_s reaches 60 */
static const urg_seg_t  _s05[] = { S(90, 1, 1, 45, 1, 1) };
static const urg_chk_t  _c05[] = { CHK(59, 0), CHK(60, 1), CHK(90, 1) };
/* 6. U1 -> U0 hysteresis: HR back to normal, output holds 29 s, drops by 31 s */
static const urg_seg_t  _s06[] = { REST70(60), S(40, 1, 1, 45, 1, 1), REST70(40) };
static const urg_chk_t  _c06[] = { CHK(100, 1), CHK(100 + 29, 1), CHK(100 + 31, 0) };
/* 7. fall then movement: U2, U0 only after HOLD_S (recovered at the 5th moving second, tick 16) */
static const urg_seg_t  _s07[] = { REST70(10), T(1, 0, 1, 70, 1, 1), MOVE70(50) };
static const urg_chk_t  _c07[] = { CHK(10, 0), CHK(11, 2), CHK(15, 2), CHK(16, 2),
                                   CHK(16 + 29, 2), CHK(16 + 31, 0), CHK(60, 0) };
/* 8. fall, still 59 s -> U2; 60th still second -> U3 */
static const urg_seg_t  _s08[] = { T(1, 0, 1, 70, 1, 1), REST70(70) };
static const urg_chk_t  _c08[] = { CHK(1, 2), CHK(60, 2), CHK(61, 3), CHK(62, 3), CHK(71, 3) };
/* 9. 4 moving seconds do not recover; the 60 still seconds are counted from the last movement */
static const urg_seg_t  _s09[] = { T(1, 0, 1, 70, 1, 1), MOVE70(4), REST70(70) };
static const urg_chk_t  _c09[] = { CHK(5, 2), CHK(5 + 59, 2), CHK(5 + 60, 3) };
/* 10. fall + lie + HR 40: 29 s -> U3, 30 s -> U4; then HR normal: U4 holds 29 s, U3 after 31 s */
static const urg_seg_t  _s10[] = { T(1, 0, 1, 70, 1, 1), REST70(60), S(40, 1, 1, 40, 1, 1), REST70(40) };
static const urg_chk_t  _c10[] = { CHK(61, 3), CHK(61 + 29, 3), CHK(61 + 30, 4), CHK(61 + 40, 4),
                                   CHK(101 + 29, 4), CHK(101 + 31, 3) };
/* 11. fall + lie + skin contact, no beats: 9 s -> U3, 10 s -> U4 */
static const urg_seg_t  _s11[] = { T(1, 0, 1, 70, 1, 1), REST70(60), S(20, 1, 0, 0, 1, 0) };
static const urg_chk_t  _c11[] = { CHK(61, 3), CHK(61 + 9, 3), CHK(61 + 10, 4), CHK(81, 4) };
/* 12. fall + lie + NO skin contact, no beats: stays U3 */
static const urg_seg_t  _s12[] = { T(1, 0, 1, 70, 1, 1), REST70(60), S(120, 1, 0, 0, 0, 0) };
static const urg_chk_t  _c12[] = { CHK(61, 3), CHK(61 + 11, 3), CHK(181, 3) };
/* 13. lying, then 5 cumulative moving seconds (separated by stillness): RECOVERED at tick 71,
 *     the output steps down U3 -> U2 (after HOLD_S) -> U0 (after another HOLD_S) */
static const urg_seg_t  _s13[] = { T(1, 0, 1, 70, 1, 1), REST70(60), MOVE70(3), REST70(5), MOVE70(2), REST70(70) };
static const urg_chk_t  _c13[] = { CHK(61, 3), CHK(64, 3), CHK(71, 3), CHK(99, 3), CHK(100, 2), CHK(129, 2), CHK(130, 0) };
/* 14. new trigger while recovered restarts the fall */
static const urg_seg_t  _s14[] = { T(1, 0, 1, 70, 1, 1), MOVE70(6), T(1, 0, 1, 70, 1, 1), REST70(61) };
static const urg_chk_t  _c14[] = { CHK(7, 2), CHK(8, 2), CHK(8 + 59, 2), CHK(8 + 60, 3) };

#define VEC(nm, s, c)  { (nm), (s), (uint8_t)(sizeof(s) / sizeof((s)[0])), (c), (uint8_t)(sizeof(c) / sizeof((c)[0])) }
static const urg_vec_t URG_VECTORS[] = {
    VEC("01 normal rest HR70 -> U0", _s01, _c01),
    VEC("02 rest + HR45 31s -> U1 (29s -> U0)", _s02, _c02),
    VEC("03a HR49 abnormal (low edge)", _s03a, _c03a),
    VEC("03b HR50 normal", _s03b, _c03b),
    VEC("03c HR100 normal", _s03c, _c03c),
    VEC("03d HR101 abnormal (high edge)", _s03d, _c03d),
    VEC("04 HR140 while moving -> U0 (motion gate)", _s04, _c04),
    VEC("05 U1 needs rest_s>=60", _s05, _c05),
    VEC("06 U1->U0 hold 29s/31s", _s06, _c06),
    VEC("07 fall + movement -> U2, U0 after HOLD_S", _s07, _c07),
    VEC("08 fall + still 59s U2 / 61s U3", _s08, _c08),
    VEC("09 4 moving s do not recover, lie counted from last move", _s09, _c09),
    VEC("10 fall+lie+HR40 30s -> U4, hold, U3", _s10, _c10),
    VEC("11 fall+lie+skin+no beat 10s -> U4", _s11, _c11),
    VEC("12 fall+lie+NO skin no beat -> U3", _s12, _c12),
    VEC("13 lying, 5 cumulative moving s -> recovered", _s13, _c13),
    VEC("14 new trigger restarts the fall", _s14, _c14),
};
#define URG_N_VECTORS  ((int)(sizeof(URG_VECTORS) / sizeof(URG_VECTORS[0])))

/* Run one vector through urgency.c. now_us may be NULL; otherwise the worst-case
 * duration of one urgency_update() in microseconds is stored in *worst_us.
 * Returns the number of failed checkpoints (details of the first max_fails in fails[]). */
static inline int urg_run_vector(const urg_vec_t *v, uint32_t (*now_us)(void), uint32_t *worst_us,
                                 urg_fail_t *fails, int max_fails)
{
    urg_t u;
    urgency_init(&u);
    uint16_t tick = 0;
    uint8_t level = 0;
    int nfail = 0;
    uint8_t ci = 0;
    for (uint8_t si = 0; si < v->nseg; si++) {
        for (uint16_t k = 0; k < v->seg[si].n; k++) {
            urg_in_t in;
            in.fall_trigger = v->seg[si].trig && k == 0;
            in.still = v->seg[si].still;
            in.hr_valid = v->seg[si].hrv;
            in.hr_bpm = v->seg[si].bpm;
            in.skin_contact = v->seg[si].skin;
            in.beat_seen = v->seg[si].beat;
            uint32_t t0 = now_us ? now_us() : 0;
            level = urgency_update(&u, &in);
            if (now_us && worst_us) {
                uint32_t d = now_us() - t0;
                if (d > *worst_us) {
                    *worst_us = d;
                }
            }
            tick++;
            for (ci = 0; ci < v->nchk; ci++) {
                if (v->chk[ci].tick == tick && v->chk[ci].expect != level) {
                    if (nfail < max_fails && fails) {
                        fails[nfail].tick = tick;
                        fails[nfail].expect = v->chk[ci].expect;
                        fails[nfail].got = level;
                    }
                    nfail++;
                }
            }
        }
    }
    return nfail;
}

#endif /* URG_VECTORS_H */
