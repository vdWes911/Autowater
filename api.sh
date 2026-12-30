#!/bin/bash
# Usage: AUTOWATER_PASSWORD=... ./api.sh [path]
# For example: ./api.sh "relay?id=0&action=timed&duration=300"

HOST=${AUTOWATER_HOST:-192.168.0.26}
JAR=$(mktemp)
trap 'rm -f "$JAR"' EXIT

# Passed through stdin, so the password doesn't show up in the process list
printf '{"password":"%s"}' "$AUTOWATER_PASSWORD" |
    curl -sf -c "$JAR" -H 'X-Autowater: 1' -d @- "http://$HOST/api/login" >/dev/null ||
    { echo "Couldn't sign in" >&2; exit 1; }

curl -s -b "$JAR" "http://$HOST/api/${1:-status}"
echo

# Sign out again, so scripts don't push browsers off the list of sessions
curl -s -b "$JAR" -H 'X-Autowater: 1' -X POST "http://$HOST/api/logout" >/dev/null
