#include "hr.h"
#include "qrs.h"

#include <string.h>

void hr_init(hr_monitor *h, uint32_t now)
{
    memset(h, 0, sizeof *h);
    h->last = now;
    h->timeout = QRS_MS(HR_ASYSTOLE_MS + HR_STARTUP_MS);
}

uint32_t hr_bpm(const hr_monitor *h)
{
    if (h->count < HR_MIN_INTERVALS) {
        return 0;
    }
    uint32_t total = 0;
    for (uint8_t i = 0; i < h->count; i++) {
        total += h->interval[i];
    }
    if (total == 0) {
        return 0;
    }
    return (60u * QRS_FS_HZ * h->count + total / 2) / total;
}

/* Each limit moves by the hysteresis while its own alarm is active, so a rate
 * sitting on the limit does not switch the alarm on and off. */
static hr_alarm judge(uint32_t bpm, hr_alarm current)
{
    uint32_t low = HR_BRADY_BPM, high = HR_TACHY_BPM;
    if (current == HR_ALARM_BRADYCARDIA) {
        low += HR_HYSTERESIS_BPM;
    } else if (current == HR_ALARM_TACHYCARDIA) {
        high -= HR_HYSTERESIS_BPM;
    }
    if (bpm < low) {
        return HR_ALARM_BRADYCARDIA;
    }
    return bpm > high ? HR_ALARM_TACHYCARDIA : HR_ALARM_NONE;
}

void hr_beat(hr_monitor *h, uint32_t beat)
{
    if (h->have_beat) {
        h->interval[h->pos] = beat - h->last;
        h->pos = (uint8_t)((h->pos + 1u) % HR_INTERVALS);
        if (h->count < HR_INTERVALS) {
            h->count++;
        }
    }
    h->have_beat = 1;
    h->last = beat;
    h->timeout = QRS_MS(HR_ASYSTOLE_MS);

    /* With too few intervals the alarm is left as it is. After asystole this
     * means one stray beat cannot silence it. */
    uint32_t bpm = hr_bpm(h);
    if (bpm != 0) {
        h->alarm = judge(bpm, h->alarm);
    }
}

void hr_tick(hr_monitor *h, uint32_t now)
{
    if (now - h->last >= h->timeout) {
        h->alarm = HR_ALARM_ASYSTOLE;
        h->have_beat = 0;       /* the pause is not a beat interval */
        h->count = 0;
        h->pos = 0;
        /* Hold the clock at the limit so it cannot wrap in a long pause. */
        h->last = now - h->timeout;
    }
}
