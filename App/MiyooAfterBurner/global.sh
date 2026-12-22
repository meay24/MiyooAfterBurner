# MiyooAfterBurner: sourced by .tmp_update/runtime.sh once keymon is up.
# 1) starts the overlay daemon (menus, apps, anything that is not hooked)
# 2) everything runtime.sh starts afterwards (MainUI, games, apps, game switcher) loads the in-process library
AB_DIR=/mnt/SDCARD/App/MiyooAfterBurner
AB_PRELOAD=""
[ -f "$AB_DIR/daemon.sh" ] && sh "$AB_DIR/daemon.sh" start
if grep -q '^enabled=1' "$AB_DIR/afterburner.conf" 2> /dev/null && [ -f "$AB_DIR/afterburner.so" ]; then
    AB_PRELOAD="$AB_DIR/afterburner.so:"
    export LD_PRELOAD="$AB_DIR/afterburner.so${LD_PRELOAD:+:$LD_PRELOAD}"
fi
