#!/usr/bin/env bash
# Start FrameFive. Logboeken: ~/FrameFive-logs
exec "$(dirname "$(readlink -f "$0")")/framefive" "$@"
