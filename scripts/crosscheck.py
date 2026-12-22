"""Score build/beats.txt with PhysioNet's own wfdb package.

This shares no code with the C program: wfdb reads the labels and does the
matching, so it checks both the C file reader and the C scoring.
Needs: pip install wfdb
"""
import collections
import sys
import warnings

import numpy as np

warnings.filterwarnings("ignore", category=DeprecationWarning)
import wfdb
from wfdb.processing import compare_annotations

BEATS = set("NLRBAaJSVrFejnE/fQ?")
WINDOW = 54  # 150 ms at 360 Hz

data = sys.argv[1] if len(sys.argv) > 1 else "data"
found = collections.defaultdict(list)
with open("build/beats.txt") as f:
    for line in f:
        name, beat = line.split()
        found[name].append(int(beat))

tp = fp = fn = 0
for name, beats in found.items():
    ann = wfdb.rdann(f"{data}/{name}", "atr")
    ref = np.array([t for t, s in zip(ann.sample, ann.symbol) if s in BEATS])
    c = compare_annotations(ref, np.array(beats), WINDOW)
    tp, fp, fn = tp + c.tp, fp + c.fp, fn + c.fn
print(f"beats {tp + fn}  found {tp}  missed {fn}  extra {fp}")
print(f"sensitivity {100 * tp / (tp + fn):.2f} %  ppv {100 * tp / (tp + fp):.2f} %")
