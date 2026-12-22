#!/bin/sh
# Download the MIT-BIH Arrhythmia Database (about 100 MB) and check it.
set -eu
base=https://physionet-open.s3.amazonaws.com/mitdb/1.0.0
dir=${1:-data}
mkdir -p "$dir"
cd "$dir"
curl -fsS -O "$base/RECORDS" -O "$base/SHA256SUMS.txt"
for r in $(cat RECORDS); do
    for ext in hea dat atr; do
        [ -f "$r.$ext" ] || curl -fsS --retry 3 -O "$base/$r.$ext"
    done
done
grep -E ' [0-9]{3}\.(hea|dat|atr)$' SHA256SUMS.txt | sha256sum -c --quiet
echo "$(wc -l < RECORDS) records ready in $dir"
