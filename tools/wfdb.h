/* wfdb.h - minimal reader for the MIT-BIH record files (PhysioNet WFDB). */
#ifndef WFDB_H
#define WFDB_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    int16_t *samples;    /* first signal only */
    size_t n_samples;
    uint32_t *beats;     /* sample index of each expert-labelled beat */
    size_t n_beats;
    int fs;
    int counts_per_mv;
} wfdb_record;

/* Both return 0 on success, or -1 after printing the reason to stderr. */
int wfdb_load_signal(const char *dir, const char *name, wfdb_record *r);
int wfdb_load_beats(const char *dir, const char *name, wfdb_record *r);

void wfdb_free(wfdb_record *r);

/* Decoders, exposed for testing. */

/* Two 12-bit samples packed in three bytes. */
void wfdb_unpack212(const uint8_t in[3], int16_t *a, int16_t *b);

/* Returns the number of beats written to out (at most max), or -1 if the
 * data ends in the middle of an entry or holds more than max beats. */
long wfdb_decode_beats(const uint8_t *data, size_t len, uint32_t *out, size_t max);

#endif
