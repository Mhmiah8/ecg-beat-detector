#include "score.h"

static uint32_t gap(uint32_t a, uint32_t b)
{
    return a > b ? a - b : b - a;
}

score score_beats(const uint32_t *ref, size_t n_ref,
                  const uint32_t *det, size_t n_det, uint32_t tolerance)
{
    score s = { 0, 0, 0 };
    size_t i = 0, j = 0;

    while (i < n_ref && j < n_det) {
        uint32_t here = gap(ref[i], det[j]);
        if (here <= tolerance) {
            /* Leave this pair if the next one on either side fits better. */
            if (j + 1 < n_det && gap(ref[i], det[j + 1]) < here) {
                s.fp++;
                j++;
            } else if (i + 1 < n_ref && gap(ref[i + 1], det[j]) < here) {
                s.fn++;
                i++;
            } else {
                s.tp++;
                i++;
                j++;
            }
        } else if (det[j] < ref[i]) {
            s.fp++;
            j++;
        } else {
            s.fn++;
            i++;
        }
    }
    s.fn += n_ref - i;
    s.fp += n_det - j;
    return s;
}
