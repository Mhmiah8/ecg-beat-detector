/*
 * wfdb.c - reads format 212 signals and MIT-format annotations.
 * Formats: https://physionet.org/physiotools/wag/signal-5.htm
 *          https://physionet.org/physiotools/wag/annot-5.htm
 */
#include "wfdb.h"

#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { ANN_SKIP = 59, ANN_NUM = 60, ANN_SUB = 61, ANN_CHN = 62, ANN_AUX = 63 };

static FILE *open_part(const char *dir, const char *name, const char *ext)
{
    char path[512];
    int n = snprintf(path, sizeof path, "%s/%s.%s", dir, name, ext);
    if (n < 0 || (size_t)n >= sizeof path) {
        fprintf(stderr, "%s: path too long\n", name);
        return NULL;
    }
    FILE *f = fopen(path, "rb");
    if (!f) {
        perror(path);
    }
    return f;
}

/* Read a whole file into a buffer the caller frees. */
static uint8_t *slurp(const char *dir, const char *name, const char *ext, size_t *len)
{
    FILE *f = open_part(dir, name, ext);
    if (!f) {
        return NULL;
    }
    uint8_t *data = NULL;
    long size = -1;
    if (fseek(f, 0, SEEK_END) == 0) {
        size = ftell(f);
    }
    if (size > 0 && fseek(f, 0, SEEK_SET) == 0) {
        data = malloc((size_t)size);
    }
    if (data && fread(data, 1, (size_t)size, f) != (size_t)size) {
        free(data);
        data = NULL;
    }
    fclose(f);
    if (!data) {
        fprintf(stderr, "%s.%s: could not read file\n", name, ext);
        return NULL;
    }
    *len = (size_t)size;
    return data;
}

static int16_t sign12(unsigned v)
{
    return (int16_t)(v & 0x800u ? (int)v - 4096 : (int)v);
}

void wfdb_unpack212(const uint8_t in[3], int16_t *a, int16_t *b)
{
    *a = sign12(in[0] | (in[1] & 0x0Fu) << 8);
    *b = sign12(in[2] | (in[1] & 0xF0u) << 4);
}

int wfdb_load_signal(const char *dir, const char *name, wfdb_record *r)
{
    FILE *f = open_part(dir, name, "hea");
    if (!f) {
        return -1;
    }
    char line[256];
    int signals = 0, format = 0;
    double gain = 0;
    bool ok = fgets(line, sizeof line, f)
           && sscanf(line, "%*s %d %d", &signals, &r->fs) == 2
           && fgets(line, sizeof line, f)
           && sscanf(line, "%*s %d %lf", &format, &gain) == 2;
    fclose(f);
    if (!ok || signals != 2 || format != 212 || gain < 1 || gain > 10000) {
        fprintf(stderr, "%s: unsupported header\n", name);
        return -1;
    }
    r->counts_per_mv = (int)gain;

    size_t len;
    uint8_t *raw = slurp(dir, name, "dat", &len);
    if (!raw) {
        return -1;
    }
    r->n_samples = len / 3;
    r->samples = malloc(r->n_samples * sizeof *r->samples);
    if (!r->samples) {
        free(raw);
        fprintf(stderr, "%s: out of memory\n", name);
        return -1;
    }
    for (size_t i = 0; i < r->n_samples; i++) {
        int16_t second_signal;
        wfdb_unpack212(raw + 3 * i, &r->samples[i], &second_signal);
    }
    free(raw);
    return 0;
}

/* Codes that mark a heartbeat, as opposed to a rhythm or noise comment. */
static bool is_beat(unsigned code)
{
    return (code >= 1 && code <= 13) || code == 30 || code == 34
        || code == 35 || code == 38 || code == 41;
}

long wfdb_decode_beats(const uint8_t *data, size_t len, uint32_t *out, size_t max)
{
    uint32_t t = 0;
    size_t n = 0, i = 0;

    while (len - i >= 2) {
        unsigned word = data[i] | (unsigned)data[i + 1] << 8;
        unsigned code = word >> 10, value = word & 0x3FFu;
        i += 2;

        if (word == 0) {
            return (long)n;                     /* end marker */
        }
        if (code == ANN_SKIP) {                 /* 32-bit gap, high half first */
            if (len - i < 4) {
                return -1;
            }
            t += (uint32_t)data[i] << 16 | (uint32_t)data[i + 1] << 24
               | (uint32_t)data[i + 2] | (uint32_t)data[i + 3] << 8;
            i += 4;
        } else if (code == ANN_AUX) {           /* text, padded to even length */
            size_t skip = value + (value & 1u);
            if (len - i < skip) {
                return -1;
            }
            i += skip;
        } else if (code != ANN_NUM && code != ANN_SUB && code != ANN_CHN) {
            t += value;
            if (is_beat(code)) {
                if (n == max) {
                    return -1;
                }
                out[n++] = t;
            }
        }
    }
    return -1;                                  /* no end marker */
}

int wfdb_load_beats(const char *dir, const char *name, wfdb_record *r)
{
    size_t len;
    uint8_t *raw = slurp(dir, name, "atr", &len);
    if (!raw) {
        return -1;
    }
    size_t max = len / 2;                       /* an entry is at least 2 bytes */
    long n = -1;
    r->beats = malloc((max + 1) * sizeof *r->beats);
    if (r->beats) {
        n = wfdb_decode_beats(raw, len, r->beats, max);
    }
    free(raw);
    if (n < 0) {
        fprintf(stderr, "%s.atr: could not decode annotations\n", name);
        return -1;
    }
    r->n_beats = (size_t)n;
    return 0;
}

void wfdb_free(wfdb_record *r)
{
    free(r->samples);
    free(r->beats);
    memset(r, 0, sizeof *r);
}
