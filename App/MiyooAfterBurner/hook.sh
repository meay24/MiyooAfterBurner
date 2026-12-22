# MiyooAfterBurner: sourced by .tmp_update/runtime.sh right before a game is started.
# Puts the overlay library into the game's LD_PRELOAD when enabled, and logs what it did to ab.log.
AB_DIR=/mnt/SDCARD/App/MiyooAfterBurner
AB_LOGF="$AB_DIR/ab.log"
[ -f "$AB_LOGF" ] && [ "$(wc -c < "$AB_LOGF")" -gt 65536 ] && : > "$AB_LOGF"
if grep -q '^enabled=1' "$AB_DIR/afterburner.conf" 2> /dev/null && [ -f "$AB_DIR/afterburner.so" ]; then
    if ! grep -q afterburner.so "$sysdir/cmd_to_run.sh" 2> /dev/null; then
        if grep -q 'LD_PRELOAD=' "$sysdir/cmd_to_run.sh"; then
            sed -i "s#LD_PRELOAD=#LD_PRELOAD=$AB_DIR/afterburner.so:#" "$sysdir/cmd_to_run.sh"
        elif head -n1 "$sysdir/cmd_to_run.sh" | grep -q '^["/.$]'; then
            sed -i "1s#^#LD_PRELOAD=$AB_DIR/afterburner.so #" "$sysdir/cmd_to_run.sh"
        fi
    fi
    echo "hook: $(head -c 300 "$sysdir/cmd_to_run.sh" 2> /dev/null | head -n1)" >> "$AB_LOGF"
else
    echo "hook: overlay disabled" >> "$AB_LOGF"
fi
