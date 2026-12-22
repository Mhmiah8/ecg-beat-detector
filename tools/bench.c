/* bench.c - score the detector against the MIT-BIH expert labels. */
#include "qrs.h"
#include "score.h"
#include "wfdb.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TOLERANCE QRS_MS(150)

static void print_row(const char *name, score s)
{
    double se = (s.tp + s.fn) ? 100.0 * (double)s.tp / (double)(s.tp + s.fn) : 0;
    double ppv = (s.tp + s.fp) ? 100.0 * (double)s.tp / (double)(s.tp + s.fp) : 0;
    printf("%-8s %7lu %7lu %6lu %6lu %8.2f %8.2f\n",
           name, s.tp + s.fn, s.tp, s.fn, s.fp, se, ppv);
}

static void add(score *total, score s)
{
    total->tp += s.tp;
    total->fp += s.fp;
    total->fn += s.fn;
}

/* Detected beat positions are also written to dump, if it is not NULL. */
static int run_record(const char *dir, const char *name, FILE *dump, score *out)
{
    wfdb_record r = { 0 };
    uint32_t *found = NULL;
    int rc = -1;

    if (wfdb_load_signal(dir, name, &r) || wfdb_load_beats(dir, name, &r)) {
        goto done;
    }
    if (r.fs != QRS_FS_HZ) {
        fprintf(stderr, "%s: expected %d Hz, got %d\n", name, QRS_FS_HZ, r.fs);
        goto done;
    }
    /* Beats are at least 200 ms apart, so this cannot overflow. */
    size_t max = r.n_samples / QRS_MS(200) + 1, n = 0;
    found = malloc(max * sizeof *found);
    if (!found) {
        fprintf(stderr, "%s: out of memory\n", name);
        goto done;
    }

    qrs_detector d;
    qrs_init(&d, (uint16_t)r.counts_per_mv);
    for (size_t i = 0; i < r.n_samples; i++) {
        uint32_t beat;
        if (qrs_push(&d, r.samples[i], &beat) && n < max) {
            found[n++] = beat;
            if (dump) {
                fprintf(dump, "%s %lu\n", name, (unsigned long)beat);
            }
        }
    }
    *out = score_beats(r.beats, r.n_beats, found, n, TOLERANCE);
    rc = 0;
done:
    free(found);
    wfdb_free(&r);
    return rc;
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        fprintf(stderr, "usage: %s [-d beats.txt] DATA_DIR RECORD...\n", argv[0]);
        return 2;
    }
    int arg = 1;
    FILE *dump = NULL;
    if (strcmp(argv[arg], "-d") == 0 && argc > 4) {
        dump = fopen(argv[arg + 1], "w");
        if (!dump) {
            perror(argv[arg + 1]);
            return 1;
        }
        arg += 2;
    }
    const char *dir = argv[arg++];

    score total = { 0, 0, 0 }, tuning = { 0, 0, 0 }, held_out = { 0, 0, 0 };
    int rc = 0;
    printf("%-8s %7s %7s %6s %6s %8s %8s\n",
           "record", "beats", "found", "missed", "extra", "sens %", "ppv %");
    for (; arg < argc; arg++) {
        score s;
        if (run_record(dir, argv[arg], dump, &s)) {
            rc = 1;
            continue;
        }
        print_row(argv[arg], s);
        add(&total, s);
        add(argv[arg][0] == '1' ? &tuning : &held_out, s);
    }
    print_row("1xx", tuning);
    print_row("2xx", held_out);
    print_row("all", total);
    if (dump && fclose(dump) != 0) {
        perror("beats file");
        rc = 1;
    }
    return rc;
}
