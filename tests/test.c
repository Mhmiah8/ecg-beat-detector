/* test.c - unit tests. No framework: CHECK prints the line that failed. */
#include "hr.h"
#include "qrs.h"
#include "score.h"
#include "wfdb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;

#define CHECK(cond)                                                       \
    do {                                                                  \
        if (!(cond)) {                                                    \
            printf("%s:%d: %s: failed: %s\n", __FILE__, __LINE__,         \
                   __func__, #cond);                                      \
            failures++;                                                   \
        }                                                                 \
    } while (0)

#define SEC(s) ((uint32_t)(s) * QRS_FS_HZ)
#define GAIN 200 /* counts per mV, as in MIT-BIH */

/* ---- a synthetic heartbeat, so the right answer is known exactly ---- */

/* Triangle of the given height centred on 0, zero beyond +/-half. */
static int triangle(int t, int half, int height)
{
    int a = abs(t);
    return a >= half ? 0 : height * (half - a) / half;
}

/* t: samples from the R peak. QRS 80 ms wide, T wave 250 ms later. */
static int heartbeat(int t, int r_height, int t_height)
{
    return triangle(t, QRS_MS(40), r_height)
         + triangle(t - QRS_MS(250), QRS_MS(80), t_height);
}

typedef struct {
    qrs_detector d;
    uint32_t t;
    uint32_t found[512];
    size_t n;
} rig;

static void rig_init(rig *r)
{
    memset(r, 0, sizeof *r);
    qrs_init(&r->d, GAIN);
}

static void rig_push(rig *r, int v)
{
    uint32_t beat;
    if (qrs_push(&r->d, (int16_t)v, &beat) && r->n < 512) {
        r->found[r->n++] = beat;
    }
    r->t++;
}

/* Beats every rr samples; R peaks fall rr/2 into each period. */
static void rig_beats(rig *r, int count, int rr, int height, int t_height, int base)
{
    for (int i = 0; i < count * rr; i++) {
        rig_push(r, base + heartbeat(i % rr - rr / 2, height, t_height));
    }
}

static void rig_flat(rig *r, uint32_t samples, int level)
{
    for (uint32_t i = 0; i < samples; i++) {
        rig_push(r, level);
    }
}

/* Every detection after the first must be rr from the one before, +/-1. */
static int evenly_spaced(const rig *r, size_t from, int rr)
{
    for (size_t i = from + 1; i < r->n; i++) {
        int gap = (int)(r->found[i] - r->found[i - 1]);
        if (abs(gap - rr) > 1) {
            return 0;
        }
    }
    return 1;
}

/* ---- detector ---- */

static void test_steady_rhythm(void)
{
    static const int rates[] = { 40, 60, 100, 150, 200 };
    for (size_t k = 0; k < sizeof rates / sizeof *rates; k++) {
        rig r;
        int rr = 60 * QRS_FS_HZ / rates[k];
        rig_init(&r);
        rig_beats(&r, rates[k], rr, 200, 0, 0);     /* one minute */
        CHECK(r.n >= (size_t)rates[k] * 55 / 60);
        CHECK(evenly_spaced(&r, 0, rr));
        /* and in the right place: on an R peak, within 2 samples */
        CHECK(r.n > 0 && abs((int)(r.found[0] % (uint32_t)rr) - rr / 2) <= 2);
    }
}

static void test_inverted_and_offset(void)
{
    rig r;
    rig_init(&r);
    rig_beats(&r, 30, 360, -200, 0, 1024);
    CHECK(r.n >= 27 && evenly_spaced(&r, 0, 360));
}

static void test_t_wave_is_not_a_beat(void)
{
    rig r;
    rig_init(&r);
    rig_beats(&r, 30, 360, 200, 170, 0);
    CHECK(r.n >= 27 && evenly_spaced(&r, 0, 360));
}

static void test_split_qrs_counts_once(void)
{
    /* A second peak 180 ms after the first, as in a wide conduction defect. */
    rig r;
    rig_init(&r);
    for (int i = 0; i < 30 * 360; i++) {
        int t = i % 360 - 120;
        rig_push(&r, triangle(t, QRS_MS(40), 200)
                   + triangle(t - QRS_MS(180), QRS_MS(40), 100));
    }
    CHECK(r.n >= 27 && evenly_spaced(&r, 0, 360));
}

static void test_silence_and_faint_noise(void)
{
    rig r;
    rig_init(&r);
    rig_flat(&r, SEC(30), 500);
    CHECK(r.n == 0);

    /* Up to 0.05 mV of repeatable noise: never a heartbeat, even though the
     * detector re-learns its thresholds from it every few seconds. */
    uint32_t lfsr = 1;
    rig_init(&r);
    for (uint32_t i = 0; i < SEC(60); i++) {
        lfsr = lfsr >> 1 ^ ((lfsr & 1u) ? 0xB4BCD35Cu : 0u);
        rig_push(&r, (int)(lfsr % 21u) - 10);
    }
    CHECK(r.n == 0);
}

static void test_search_back_finds_weak_beat(void)
{
    rig r;
    rig_init(&r);
    rig_beats(&r, 20, 360, 200, 0, 0);
    size_t before = r.n;
    rig_beats(&r, 1, 360, 85, 0, 0);    /* energy falls with the square */
    rig_beats(&r, 10, 360, 200, 0, 0);
    CHECK(r.n == before + 11);
    CHECK(evenly_spaced(&r, 0, 360));
}

static void test_recovers_after_signal_shrinks(void)
{
    rig r;
    rig_init(&r);
    rig_beats(&r, 20, 360, 1000, 0, 0);
    size_t before = r.n;
    rig_beats(&r, 40, 360, 100, 0, 0);
    CHECK(r.n >= before + 27);          /* 8 s to give up, 2 s to re-learn */
}

static void test_extreme_input(void)
{
    /* Full-scale square wave. Run with sanitizers, this proves no overflow. */
    rig r;
    rig_init(&r);
    for (uint32_t i = 0; i < SEC(30); i++) {
        rig_push(&r, i / 60 % 2 ? INT16_MAX : INT16_MIN);
    }
    CHECK(r.n < 512);

    qrs_init(&r.d, INT16_MAX);
    CHECK(r.d.min_energy > 0);
}

static void test_sample_counter_wraps(void)
{
    rig r;
    rig_init(&r);
    /* Start 10 s before the 32-bit counter wraps (138 days at 360 Hz). */
    r.d.now = r.d.learn_start = r.d.last_progress = 0u - SEC(10);
    rig_beats(&r, 30, 360, 200, 170, 0);
    CHECK(r.n >= 27 && evenly_spaced(&r, 0, 360));
    CHECK(r.n > 0 && r.found[0] > r.found[r.n - 1]);
}

/* ---- heart rate and alarms ---- */

/* Feed n beats rr apart, ticking every sample as the firmware would. */
static uint32_t hr_run(hr_monitor *h, uint32_t t, int n, uint32_t rr)
{
    for (int i = 0; i < n; i++) {
        for (uint32_t k = 0; k < rr; k++) {
            hr_tick(h, ++t);
        }
        hr_beat(h, t);
    }
    return t;
}

static void test_heart_rate(void)
{
    hr_monitor h;
    hr_init(&h, 0);
    uint32_t t = hr_run(&h, 0, HR_MIN_INTERVALS, 288);
    CHECK(hr_bpm(&h) == 0);             /* one interval short */
    t = hr_run(&h, t, 1, 288);
    CHECK(hr_bpm(&h) == 75);
    CHECK(h.alarm == HR_ALARM_NONE);
    hr_run(&h, t, 8, 270);
    CHECK(hr_bpm(&h) == 80);            /* old intervals have dropped out */
}

static void test_rate_alarms_with_hysteresis(void)
{
    hr_monitor h;
    hr_init(&h, 0);
    uint32_t t = hr_run(&h, 0, 10, 180);    /* 120: on the limit, not over */
    CHECK(h.alarm == HR_ALARM_NONE);
    t = hr_run(&h, t, 10, 170);             /* 127 */
    CHECK(h.alarm == HR_ALARM_TACHYCARDIA);
    t = hr_run(&h, t, 10, 183);             /* 118: still held */
    CHECK(h.alarm == HR_ALARM_TACHYCARDIA);
    t = hr_run(&h, t, 10, 200);             /* 108 */
    CHECK(h.alarm == HR_ALARM_NONE);
    t = hr_run(&h, t, 10, 450);             /* 48 */
    CHECK(h.alarm == HR_ALARM_BRADYCARDIA);
    t = hr_run(&h, t, 10, 415);             /* 52: still held */
    CHECK(h.alarm == HR_ALARM_BRADYCARDIA);
    hr_run(&h, t, 10, 360);
    CHECK(h.alarm == HR_ALARM_NONE);
}

static void test_asystole(void)
{
    hr_monitor h;
    hr_init(&h, 0);
    uint32_t t = hr_run(&h, 0, 10, 360);
    uint32_t last = t;
    while (t - last < SEC(4) - 1) {
        hr_tick(&h, ++t);
    }
    CHECK(h.alarm == HR_ALARM_NONE);
    hr_tick(&h, ++t);
    CHECK(h.alarm == HR_ALARM_ASYSTOLE);

    t = hr_run(&h, t + 100, 1, 1);          /* one stray beat ... */
    CHECK(h.alarm == HR_ALARM_ASYSTOLE);    /* ... does not silence it */
    hr_run(&h, t, 5, 360);
    CHECK(h.alarm == HR_ALARM_NONE);
    CHECK(hr_bpm(&h) == 60);
}

static void test_asystole_when_no_beat_ever_comes(void)
{
    hr_monitor h;
    hr_init(&h, 0);
    for (uint32_t t = 0; t < SEC(6); t++) {
        hr_tick(&h, t);
    }
    CHECK(h.alarm == HR_ALARM_NONE);
    hr_tick(&h, SEC(6));
    CHECK(h.alarm == HR_ALARM_ASYSTOLE);
}

/* The two modules together: a heart that stops, then restarts. */
static void test_heart_stops_and_restarts(void)
{
    static const struct { int seconds; int height; hr_alarm expect; } phase[] = {
        { 20, 200, HR_ALARM_NONE },
        { 20, 0, HR_ALARM_ASYSTOLE },
        { 20, 200, HR_ALARM_NONE },
    };
    qrs_detector d;
    hr_monitor h;
    uint32_t t = 0;
    qrs_init(&d, GAIN);
    hr_init(&h, 0);
    for (size_t p = 0; p < 3; p++) {
        for (int i = 0; i < phase[p].seconds * QRS_FS_HZ; i++, t++) {
            uint32_t beat;
            int v = heartbeat(i % 360 - 180, phase[p].height, 0);
            if (qrs_push(&d, (int16_t)v, &beat)) {
                hr_beat(&h, beat);
            }
            hr_tick(&h, t);
        }
        CHECK(h.alarm == phase[p].expect);
    }
}

/* ---- file formats and scoring ---- */

static void test_unpack212(void)
{
    static const uint8_t packed[3] = { 0xE3, 0x33, 0xF3 };  /* 995, 1011 */
    static const uint8_t extremes[3] = { 0xFF, 0x8F, 0x00 }; /* -1, -2048 */
    int16_t a, b;
    wfdb_unpack212(packed, &a, &b);
    CHECK(a == 995 && b == 1011);
    wfdb_unpack212(extremes, &a, &b);
    CHECK(a == -1 && b == -2048);
}

#define WORD(code, value) \
    (uint8_t)((value) & 0xFF), (uint8_t)((code) << 2 | (value) >> 8)

static void test_decode_beats(void)
{
    static const uint8_t data[] = {
        WORD(28, 18), WORD(63, 3), '(', 'N', 0, 0,  /* rhythm note + text */
        WORD(1, 59),                                /* normal beat at 77  */
        WORD(59, 0), 0x01, 0x00, 0x02, 0x00,        /* skip 65538         */
        WORD(61, 1), WORD(5, 300),                  /* PVC at 65915       */
        WORD(14, 5),                                /* noise mark         */
        WORD(0, 0),
    };
    uint32_t out[4];
    CHECK(wfdb_decode_beats(data, sizeof data, out, 4) == 2);
    CHECK(out[0] == 77 && out[1] == 65915);

    /* Damaged files are refused, not read past the end. */
    CHECK(wfdb_decode_beats(data, sizeof data, out, 1) == -1);
    for (size_t cut = 0; cut < sizeof data; cut++) {
        uint8_t *part = malloc(cut + 1);
        CHECK(part != NULL);
        if (part) {
            memcpy(part, data, cut);
            CHECK(wfdb_decode_beats(part, cut, out, 4) == -1);
            free(part);
        }
    }
}

static void test_scoring(void)
{
    static const uint32_t ref[] = { 100, 500, 900, 1300 };
    static const uint32_t det[] = { 95, 510, 540, 700, 1310 };
    score s = score_beats(ref, 4, det, 5, 54);
    CHECK(s.tp == 3 && s.fn == 1 && s.fp == 2);

    s = score_beats(ref, 4, det, 0, 54);
    CHECK(s.tp == 0 && s.fn == 4 && s.fp == 0);
    s = score_beats(ref, 0, det, 5, 54);
    CHECK(s.tp == 0 && s.fn == 0 && s.fp == 5);

    static const uint32_t edge[] = { 154, 555 };    /* 54 away, 55 away */
    s = score_beats(ref, 2, edge, 2, 54);
    CHECK(s.tp == 1 && s.fn == 1 && s.fp == 1);
}

int main(void)
{
    test_steady_rhythm();
    test_inverted_and_offset();
    test_t_wave_is_not_a_beat();
    test_split_qrs_counts_once();
    test_silence_and_faint_noise();
    test_search_back_finds_weak_beat();
    test_recovers_after_signal_shrinks();
    test_extreme_input();
    test_sample_counter_wraps();
    test_heart_rate();
    test_rate_alarms_with_hysteresis();
    test_asystole();
    test_asystole_when_no_beat_ever_comes();
    test_heart_stops_and_restarts();
    test_unpack212();
    test_decode_beats();
    test_scoring();
    if (failures) {
        printf("%d check(s) failed\n", failures);
        return 1;
    }
    puts("17 tests passed");
    return 0;
}
