# ECG beat detector

A real-time heartbeat detector and heart-rate alarm in C11, written the way
firmware for a patient monitor would be: integer arithmetic only, no heap, and
all state in a struct of fixed size. It is tested against 48 half-hour hospital
recordings in which cardiologists labelled every beat.

It is a learning project, not a medical device.

## Results

MIT-BIH Arrhythmia Database, first signal of each record, 150 ms match window:

| Records | Labelled beats | Missed | Extra | Sensitivity | Positive predictivity |
|---|---:|---:|---:|---:|---:|
| 100–124 (used for tuning) | 47,647 | 220 | 90 | 99.54 % | 99.81 % |
| 200–234 (held out) | 61,847 | 362 | 418 | 99.41 % | 99.32 % |
| **All 48** | **109,494** | **582** | **508** | **99.47 %** | **99.54 %** |

Nothing is left out of these figures. They include the first two seconds of each
record, when the detector is still setting its thresholds and cannot report a
beat. Two settings were chosen on the 100-series; the 200-series was scored
only after the detector was committed, and the algorithm has not changed since.
[Per-record table](results/mitdb.txt).

Compiled for a Cortex-M4 with `arm-none-eabi-gcc` 13.2 `-Os`, the detector and
alarms take **1,234 bytes of flash and 1,748 bytes of RAM**, with `memset` as
the only library call. This is a compile-time size; it has not been run on a board.

## Try it

```sh
make data      # download the recordings (about 100 MB) and verify checksums
make check     # score all 48 and compare with the table above
make test      # unit tests under address and undefined-behaviour sanitizers
make size      # flash and RAM on a Cortex-M4

make && ./build/monitor data 232     # replay a patient with long pauses
```

`scripts/crosscheck.py` repeats the scoring with PhysioNet's own `wfdb` Python
package, as an independent check on the C file reader and scoring. The counts agree
exactly.

## How it works

```
sample → low-pass → high-pass → slope → square → 150 ms sum → peak → beat? → rate → alarm
         └──────────────── src/qrs.c ─────────────────────────────┘   └─ src/hr.c ─┘
```

The method is Pan and Tompkins (1985). The filters keep the band where the QRS
complex, the sharp spike of a heartbeat, has most of its energy. Slope, squaring
and summing turn each spike into one smooth hump of energy. A hump counts as a
beat if it clears a threshold that follows the recent signal and noise levels.
Three further rules handle the hard cases:

- **Refractory period.** Two beats cannot be less than 200 ms apart.
- **T waves.** A hump within 360 ms of a beat, with under half its slope, is the
  heart recovering rather than beating again.
- **Search-back.** If a beat is overdue by 66 %, the best peak that was turned
  down is reconsidered at half the threshold.

### Design choices

- **Filters as moving averages.** The paper gives its filters for 200 Hz. As
  moving averages their lengths are times (30 ms and 160 ms), so they carry over
  to 360 Hz, and each costs one addition and one subtraction per sample.
- **Overflow is worked out, not hoped for.** The worst case for every stage is
  in a comment in `qrs.c`, and a test drives full-scale input under the sanitizer.
- **A minimum beat size.** After 8 s without a beat the detector re-learns its
  thresholds, in case the signal has shrunk. Without a floor it would learn the
  noise of a stopped heart and report beats that are not there.
- **Asystole is sticky.** One stray beat does not clear the alarm; a steady rate does.
- **Time may wrap.** Times are compared by subtraction, so the 32-bit sample
  counter can roll over (after 138 days) without a fault. This is tested.

## Limits

- It finds beats; it does not recognise rhythms. In ventricular flutter it counts
  the flutter waves: 357 of the 508 extra detections fall in the labelled flutter
  episodes of record 207. A real monitor needs a separate detector for this.
- Weakest records: 228 (131 missed) and 114 (91 missed).
- A beat is confirmed about 0.4 s after it happens (median, all records).
- One lead, 360 Hz only. There is no check for a loose electrode.
- Alarm limits are fixed, and the alarms have only been tested on synthetic beats.

## Layout

| Path | Contents |
|---|---|
| `include/`, `src/` | the detector and alarms: the part that would go on a device |
| `tools/` | PhysioNet file reader, scoring, and the two command-line programs |
| `tests/` | unit tests, using synthetic heartbeats with known answers |

## Data and references

- Moody GB, Mark RG. The impact of the MIT-BIH Arrhythmia Database. *IEEE Eng in
  Med and Biol* 20(3):45–50, 2001. Data from [PhysioNet](https://physionet.org/content/mitdb/1.0.0/).
- Pan J, Tompkins WJ. A Real-Time QRS Detection Algorithm. *IEEE Trans Biomed Eng*
  BME-32(3):230–236, 1985.
