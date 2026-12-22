/* score.h - compare detected beats with expert labels. */
#ifndef SCORE_H
#define SCORE_H

#include <stddef.h>
#include <stdint.h>

typedef struct {
    unsigned long tp, fp, fn;
} score;

/* Both lists are ascending. Each label can match one detection at most. */
score score_beats(const uint32_t *ref, size_t n_ref,
                  const uint32_t *det, size_t n_det, uint32_t tolerance);

#endif
