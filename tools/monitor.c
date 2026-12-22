/* monitor.c - replay a record and print each alarm change, like a bedside unit. */
#include "hr.h"
#include "qrs.h"
#include "wfdb.h"

#include <stdio.h>

static const char *const alarm_name[] = {
    [HR_ALARM_NONE] = "normal rate",
    [HR_ALARM_BRADYCARDIA] = "BRADYCARDIA",
    [HR_ALARM_TACHYCARDIA] = "TACHYCARDIA",
    [HR_ALARM_ASYSTOLE] = "ASYSTOLE",
};

int main(int argc, char **argv)
{
    if (argc != 3) {
        fprintf(stderr, "usage: %s DATA_DIR RECORD\n", argv[0]);
        return 2;
    }
    wfdb_record r = { 0 };
    if (wfdb_load_signal(argv[1], argv[2], &r)) {
        wfdb_free(&r);
        return 1;
    }
    if (r.fs != QRS_FS_HZ) {
        fprintf(stderr, "%s: expected %d Hz, got %d\n", argv[2], QRS_FS_HZ, r.fs);
        wfdb_free(&r);
        return 1;
    }

    qrs_detector d;
    hr_monitor h;
    hr_alarm shown = HR_ALARM_NONE;
    unsigned long beats = 0;
    qrs_init(&d, (uint16_t)r.counts_per_mv);
    hr_init(&h, 0);

    for (size_t i = 0; i < r.n_samples; i++) {
        uint32_t beat;
        if (qrs_push(&d, r.samples[i], &beat)) {
            beats++;
            hr_beat(&h, beat);
        }
        hr_tick(&h, (uint32_t)i);
        if (h.alarm != shown) {
            unsigned long s = (unsigned long)(i / QRS_FS_HZ);
            shown = h.alarm;
            printf("%02lu:%02lu  %-12s %3lu bpm\n", s / 60, s % 60,
                   alarm_name[shown], (unsigned long)hr_bpm(&h));
        }
    }
    printf("%lu beats, final rate %lu bpm\n", beats, (unsigned long)hr_bpm(&h));
    wfdb_free(&r);
    return 0;
}
