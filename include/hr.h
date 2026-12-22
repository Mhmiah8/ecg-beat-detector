/* hr.h - heart rate and rate alarms from a stream of beat times. */
#ifndef HR_H
#define HR_H

#include <stdint.h>

#define HR_INTERVALS 8       /* beat intervals averaged                      */
#define HR_MIN_INTERVALS 4   /* needed before a rate is shown or judged      */

#define HR_BRADY_BPM 50      /* alarm below this ...                         */
#define HR_TACHY_BPM 120     /* ... or above this                            */
#define HR_HYSTERESIS_BPM 5  /* how far back inside before the alarm clears  */
#define HR_ASYSTOLE_MS 4000  /* no beat for this long                        */
#define HR_STARTUP_MS 2000   /* extra time allowed while the detector learns */

typedef enum {
    HR_ALARM_NONE,
    HR_ALARM_BRADYCARDIA,
    HR_ALARM_TACHYCARDIA,
    HR_ALARM_ASYSTOLE
} hr_alarm;

typedef struct {
    uint32_t last;                 /* last beat, or the start if none yet */
    uint32_t timeout;              /* samples without a beat before asystole */
    uint32_t interval[HR_INTERVALS];
    uint8_t count, pos;
    uint8_t have_beat;
    hr_alarm alarm;
} hr_monitor;

void hr_init(hr_monitor *h, uint32_t now);

/* Call for each beat, with its sample index. */
void hr_beat(hr_monitor *h, uint32_t beat);

/* Call for every sample; this is what notices that beats have stopped. */
void hr_tick(hr_monitor *h, uint32_t now);

/* Beats per minute, or 0 while there are too few intervals to say. */
uint32_t hr_bpm(const hr_monitor *h);

#endif
