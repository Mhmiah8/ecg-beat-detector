/*
 * qrs.h - streaming heartbeat (QRS) detector for a single ECG lead.
 *
 * Integer arithmetic only, no heap, no libc calls beyond memset. All state
 * lives in a struct the caller owns, so RAM use is known at compile time.
 */
#ifndef QRS_H
#define QRS_H

#include <stdbool.h>
#include <stdint.h>

/* Every window below is derived from this rate. Only 360 Hz has been tested. */
#define QRS_FS_HZ 360

#define QRS_MS(ms) (((ms) * QRS_FS_HZ + 500) / 1000)

#define QRS_LP_LEN 11              /* 30 ms, applied twice: low-pass          */
#define QRS_HP_LEN 57              /* 160 ms mean, subtracted: high-pass      */
#define QRS_MWI_LEN QRS_MS(150)    /* energy window, about one wide QRS       */
#define QRS_HISTORY 256            /* band-passed samples kept (power of two) */
#define QRS_RR_COUNT 8             /* beat intervals averaged for search-back */

typedef struct {
    int32_t sum;
    uint16_t pos;
} qrs_boxcar;

typedef struct {
    bool valid;
    uint32_t beat;   /* sample index of the R peak          */
    int32_t energy;  /* height of the energy peak           */
    int32_t slope;   /* steepest slope inside the QRS       */
} qrs_peak;

typedef struct {
    /* filter chain */
    bool started;
    int32_t offset;  /* first sample, removed so filters start at rest */
    qrs_boxcar lp1, lp2, hp, mwi;
    int32_t lp1_buf[QRS_LP_LEN];
    int32_t lp2_buf[QRS_LP_LEN];
    int32_t hp_buf[QRS_HP_LEN];
    int32_t mwi_buf[QRS_MWI_LEN];
    int32_t band[QRS_HISTORY];

    uint32_t now;    /* index of the sample being processed; may wrap */

    /* the energy peak currently being followed */
    int32_t prev_energy;
    int32_t cand_energy;
    uint32_t cand_time;

    /* adaptive decision levels */
    bool learning;
    uint32_t learn_start;
    int32_t learn_max;
    int32_t signal_level;
    int32_t noise_level;
    int32_t min_energy;

    /* rhythm */
    bool have_beat;
    uint32_t last_beat;
    int32_t last_slope;
    uint32_t last_progress;    /* time of the last beat or re-learn */
    uint32_t rr[QRS_RR_COUNT];
    uint8_t rr_len, rr_pos;
    qrs_peak missed;           /* best rejected peak since the last beat */
} qrs_detector;

/*
 * counts_per_mv: ADC counts per millivolt; sets the smallest QRS accepted.
 * The first 2 s of signal set the thresholds and report no beats;
 * the same happens again if 8 s pass without a beat.
 */
void qrs_init(qrs_detector *d, uint16_t counts_per_mv);

/*
 * Feed one sample. Returns true when a beat has been confirmed and writes the
 * sample index of its R peak to *beat. Confirmation comes at least 200 ms
 * after the R peak, and later for beats recovered by search-back.
 */
bool qrs_push(qrs_detector *d, int16_t sample, uint32_t *beat);

#endif
