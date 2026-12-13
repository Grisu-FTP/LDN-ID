#!/usr/bin/env bash
# Reads tags from stdin and prints the next version. Each part is one digit:
# 0.1.0 is the first, 0.1.9 -> 0.2.0, 0.9.9 -> 1.0.0.
set -euo pipefail
last=$( { grep -E '^v[0-9]+\.[0-9]\.[0-9]$' || true; } | sort -V | tail -n 1)
[ -n "$last" ] || { echo 0.1.0; exit; }
IFS=. read -r major minor patch <<< "${last#v}"
n=$((major * 100 + minor * 10 + patch + 1))
echo "$((n / 100)).$((n / 10 % 10)).$((n % 10))"
