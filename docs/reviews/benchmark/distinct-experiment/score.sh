#!/bin/sh
# Scores one run folder: ./score.sh RUN_DIR [--key KEYFILE]
# Writes RUN_DIR/SCORE.txt and RUN_DIR/score.json. See score.py for what is counted and README.md
# for what the numbers mean.
exec python3 -I "$(dirname "$0")/score.py" "$@"
