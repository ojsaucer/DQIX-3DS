#!/usr/bin/env bash
# Gate: PROJECT_STATE's artifact table against `dist/` and `dist/SHA256SUMS`.
#
# The records are the handoff, so a stale size/hash row, a package nobody
# describes, or a claim that a build is installed must fail loudly rather than
# be copied into a report. This gate only *reads* the records; a drift is
# reported for the coordinator or the owner to correct, never edited here.
#
#   * every package `dist/SHA256SUMS` lists exists and matches its recorded
#     sha256;
#   * every table row's size and sha256 match the file it names, unless the
#     row itself says it is stale/superseded/unknown;
#   * every package in `dist/SHA256SUMS` has a table row;
#   * no row claims a package is on the card while no current upload is
#     recorded (every recent upload timed out, so the card state is unknown).
#
# Exit 0 when the table agrees with the files, 1 on any drift, with each
# differing field named. Nothing is edited; this is a report, not a repair.
set -euo pipefail

cd "$(dirname "$0")/.."

export PATH="/c/msys64/ucrt64/bin:/c/msys64/usr/bin:$PATH"

python tools/tests/test_records_artifacts.py
