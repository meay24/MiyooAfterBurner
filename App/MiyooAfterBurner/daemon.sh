#!/bin/sh
# MiyooAfterBurner: start / stop the system-wide overlay daemon (afterburnd).
AB_DIR=$(cd "$(dirname "$0")" && pwd)
PIDFILE=/tmp/.afterburnd
running() { [ -f "$PIDFILE" ] && kill -0 "$(cat "$PIDFILE")" 2> /dev/null; }
case "$1" in
start)
    running && exit 0
    grep -q '^enabled=1' "$AB_DIR/afterburner.conf" 2> /dev/null && [ -x "$AB_DIR/afterburnd" ] || exit 0
    LD_PRELOAD= "$AB_DIR/afterburnd" > /dev/null 2>&1 &
    ;;
stop)
    running && kill "$(cat "$PIDFILE")"
    rm -f "$PIDFILE" /tmp/.afterburner_active
    ;;
esac
exit 0
