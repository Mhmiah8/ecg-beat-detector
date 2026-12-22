/*
 * qrs.c - QRS detection after Pan & Tompkins (1985), "A Real-Time QRS
 * Detection Algorithm", IEEE Trans. Biomed. Eng. BME-32(3).
 *
 *   sample -> low-pass -> high-pass -> slope -> square -> 150 ms sum -> peaks
 *
 * The paper's filters are defined at 200 Hz. Written as moving averages they
 * have a length in milliseconds, which is how they are carried over to 360 Hz.
 */
#include "qrs.h"

#include <string.h>

#define REFRACTORY   ((uint32_t)QRS_MS(200))  /* heart cannot beat again sooner */
#define T_WAVE_LIMIT ((uint32_t)QRS_MS(360))
#define LEARN_TIME   ((uint32_t)QRS_MS(2000))
#define RELEARN_TIME ((uint32_t)QRS_MS(8000))

/* Slope is taken over +/-4 samples (11 ms), the paper's 5 points at 200 Hz. */
#define SLOPE_STEP 2
#define SLOPE_SPAN (4 * SLOPE_STEP)
#define SLOPE_MAX  32767

/* Samples by which the band-passed signal lags the input. */
#define BAND_DELAY ((QRS_LP_LEN - 1) + (QRS_HP_LEN - 1) / 2)

#define HISTORY_MASK (QRS_HISTORY - 1)

_Static_assert((QRS_HISTORY & HISTORY_MASK) == 0,
               "history length must be a power of two");
_Static_assert(QRS_HISTORY > QRS_MS(200) + QRS_MWI_LEN + 2 * SLOPE_SPAN,
               "history must reach back past a confirmed peak");
_Static_assert(QRS_LP_LEN % 2 == 1 && QRS_HP_LEN % 2 == 1,
               "odd lengths give a whole-sample delay");

/* Moving sum of the last len values, in constant time per sample. */
static int32_t boxcar(qrs_boxcar *b, int32_t *buf, uint16_t len, int32_t v)
{
    b->sum += v - buf[b->pos];
    buf[b->pos] = v;
    b->pos = (uint16_t)(b->pos + 1u == len ? 0u : b->pos + 1u);
    return b->sum;
}

static int32_t band_at(const qrs_detector *d, uint32_t t)
{
    return d->band[t & HISTORY_MASK];
}

static int32_t abs32(int32_t v)
{
    return v < 0 ? -v : v;
}

/* Slope of the band-passed signal ending at time t, limited to 16 bits. */
static int32_t slope_at(const qrs_detector *d, uint32_t t)
{
    int32_t s = 2 * band_at(d, t)
              + band_at(d, t - SLOPE_STEP)
              - band_at(d, t - 3 * SLOPE_STEP)
              - 2 * band_at(d, t - 4 * SLOPE_STEP);
    s /= 8;
    if (s > SLOPE_MAX) {
        s = SLOPE_MAX;
    } else if (s < -SLOPE_MAX) {
        s = -SLOPE_MAX;
    }
    return s;
}

/*
 * Run the filters on one sample and return the QRS energy.
 *
 * Worst case for a 16-bit input: low-pass 65535 * 11 * 11 = 7.9e6, high-pass
 * 2 * 57 * 7.9e6 = 9.0e8, energy 54 * 32767^2 / 64 = 9.1e8. All fit int32_t.
 */
static int32_t filter(qrs_detector *d, int32_t x)
{
    int32_t low = boxcar(&d->lp1, d->lp1_buf, QRS_LP_LEN, x);
    low = boxcar(&d->lp2, d->lp2_buf, QRS_LP_LEN, low);

    int32_t sum = boxcar(&d->hp, d->hp_buf, QRS_HP_LEN, low);
    /* hp.pos is now the oldest entry; half a window on is the centre. */
    uint16_t centre = (uint16_t)((d->hp.pos + (QRS_HP_LEN - 1) / 2) % QRS_HP_LEN);
    int32_t high = QRS_HP_LEN * d->hp_buf[centre] - sum;
    d->band[d->now & HISTORY_MASK] = high / 1024;

    int32_t slope = slope_at(d, d->now);
    return boxcar(&d->mwi, d->mwi_buf, QRS_MWI_LEN, slope * slope / 64);
}

/* Locate the R peak and steepest slope that produced an energy peak at t. */
static qrs_peak measure(const qrs_detector *d, uint32_t t, int32_t energy)
{
    qrs_peak p = { .valid = true, .beat = t, .energy = energy, .slope = 0 };
    int32_t tallest = -1;

    for (uint32_t back = 0; back < QRS_MWI_LEN + SLOPE_SPAN; back++) {
        int32_t height = abs32(band_at(d, t - back));
        if (height > tallest) {
            tallest = height;
            p.beat = t - back - BAND_DELAY;
        }
        if (back < QRS_MWI_LEN) {
            int32_t slope = abs32(slope_at(d, t - back));
            if (slope > p.slope) {
                p.slope = slope;
            }
        }
    }
    return p;
}

static int32_t threshold(const qrs_detector *d)
{
    int32_t t = d->noise_level + (d->signal_level - d->noise_level) / 4;
    return t > d->min_energy ? t : d->min_energy;
}

static void start_learning(qrs_detector *d)
{
    d->learning = true;
    d->learn_start = d->now;
    d->learn_max = 0;
    d->last_progress = d->now;
    d->cand_energy = 0;
    d->have_beat = false;
    d->rr_len = 0;
    d->rr_pos = 0;
    d->missed.valid = false;
}

static void accept(qrs_detector *d, const qrs_peak *p, uint32_t *beat)
{
    if (d->have_beat) {
        d->rr[d->rr_pos] = p->beat - d->last_beat;
        d->rr_pos = (uint8_t)((d->rr_pos + 1u) % QRS_RR_COUNT);
        if (d->rr_len < QRS_RR_COUNT) {
            d->rr_len++;
        }
    }
    d->have_beat = true;
    d->last_beat = p->beat;
    d->last_slope = p->slope;
    d->last_progress = d->now;
    d->missed.valid = false;
    *beat = p->beat;
}

/* Decide whether a confirmed energy peak is a heartbeat. */
static bool classify(qrs_detector *d, const qrs_peak *p, uint32_t *beat)
{
    uint32_t since = p->beat - d->last_beat;

    /* R peaks closer than this belong to the same beat (the index difference
     * is read as signed because a peak can be placed before the last one). */
    if (d->have_beat && (int32_t)since < (int32_t)REFRACTORY) {
        return false;
    }

    bool t_wave = d->have_beat && since < T_WAVE_LIMIT
               && p->slope < d->last_slope / 2;

    if (p->energy > threshold(d) && !t_wave) {
        d->signal_level += (p->energy - d->signal_level) / 8;
        accept(d, p, beat);
        return true;
    }

    d->noise_level += (p->energy - d->noise_level) / 8;
    if (!t_wave && (!d->missed.valid || p->energy > d->missed.energy)) {
        d->missed = *p;
    }
    return false;
}

/*
 * Search-back: if the next beat is well overdue, go back to the best peak that was turned
 * down and accept it at half the threshold.
 */
static bool search_back(qrs_detector *d, uint32_t *beat)
{
    if (!d->missed.valid || d->rr_len == 0) {
        return false;
    }

    uint32_t total = 0;
    for (uint8_t i = 0; i < d->rr_len; i++) {
        total += d->rr[i];
    }
    uint32_t limit = total * 5 / (3u * d->rr_len);   /* 166 % of the mean */
    if (d->now - d->last_beat < limit) {
        return false;
    }

    qrs_peak p = d->missed;
    if (p.energy <= threshold(d) / 2 || p.energy <= d->min_energy) {
        return false;
    }
    d->signal_level += (p.energy - d->signal_level) / 4;
    accept(d, &p, beat);
    return true;
}

void qrs_init(qrs_detector *d, uint16_t counts_per_mv)
{
    memset(d, 0, sizeof *d);
    /* Energy grows with the square of amplitude. The divisor was chosen on the
     * MIT-BIH 1xx records: small enough for the faint beats of record 114. */
    d->min_energy = (int32_t)((uint32_t)counts_per_mv * counts_per_mv / 128u);
    start_learning(d);
}

bool qrs_push(qrs_detector *d, int16_t sample, uint32_t *beat)
{
    if (!d->started) {
        d->offset = sample;
        d->started = true;
    }

    int32_t energy = filter(d, (int32_t)sample - d->offset);
    bool rising = energy > d->prev_energy;
    bool found = false;
    d->prev_energy = energy;

    if (d->learning) {
        if (energy > d->learn_max) {
            d->learn_max = energy;
        }
        if (d->now - d->learn_start >= LEARN_TIME) {
            d->signal_level = d->learn_max / 2;
            d->noise_level = d->learn_max / 16;
            d->learning = false;
        }
        d->now++;
        return false;
    }

    /* A peak is confirmed once nothing taller has followed it for 200 ms. */
    if (rising && energy > d->cand_energy) {
        d->cand_energy = energy;
        d->cand_time = d->now;
    } else if (d->cand_energy > 0 && d->now - d->cand_time >= REFRACTORY) {
        qrs_peak p = measure(d, d->cand_time, d->cand_energy);
        d->cand_energy = 0;
        found = classify(d, &p, beat);
    }

    if (!found) {
        found = search_back(d, beat);
    }
    if (!found && d->now - d->last_progress >= RELEARN_TIME) {
        start_learning(d);
    }

    d->now++;
    return found;
}
