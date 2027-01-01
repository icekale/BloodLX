#!/bin/bash
# start.sh BloodLX.exe SETTINGS: how long the song at the head of the queue takes to start, and the one after it, by the log of that run.
# SETTINGS is a folder to start with (its Bloodlx/config.json has the queue): a copy of %APPDATA%, never the one in use. See README.md.
set -e
[ -f "$2/Bloodlx/config.json" ] || { echo "no Bloodlx/config.json in $2"; exit 1; }
bash "$(dirname "$0")/drive.sh" "$1" "$2" "$2/start" "idle:${IDLE:-60000};wait:3;key:32;wait:${WAIT:-8};inv:下一首;wait:${WAIT:-8};info"
log=$(ls -t "$2"/Bloodlx/logs/*.log | head -n 1)
# The time since the line before it, in ms.
awk '{ split($1, t, /[:.]/); at = ((t[1] * 60 + t[2]) * 60 + t[3]) * 1000 + t[4]; printf "%7s  %s\n", (NR > 1 ? "+" (at - was) : ""), $0; was = at }' "$log"
