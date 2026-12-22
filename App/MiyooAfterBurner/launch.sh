#!/bin/sh
# MiyooAfterBurner: installs the hooks on first run (and after an Onion update), then opens the settings app.
appdir=$(cd "$(dirname "$0")" && pwd)
runtime=${AB_RUNTIME:-/mnt/SDCARD/.tmp_update/runtime.sh}
conf="$appdir/afterburner.conf"
panel() { command -v infoPanel > /dev/null 2>&1 && infoPanel --title "AFTERBURNER" --message "$1" --auto || echo "$1"; }

changed=0
patch_runtime() { # $1 = tmp file written by awk/sed
    [ -s "$1" ] && mv "$1" "$runtime" && chmod a+x "$runtime" && changed=1
}

# sanity: only touch an Onion runtime.sh we understand
if ! grep -q 'cmd_to_run.sh' "$runtime" 2> /dev/null; then
    panel "Unsupported Onion version.\nNothing was changed."
    exit 1
fi
[ -f "$runtime.afterburner.bak" ] || cp "$runtime" "$runtime.afterburner.bak"

# 1) per-game hook, right before the game command runs
if ! grep -q 'MiyooAfterBurner hook' "$runtime" && grep -q '^[[:space:]]*TZ="\$TZ_VALUE" \$sysdir/cmd_to_run.sh' "$runtime"; then
    awk '/^[ \t]*TZ="\$TZ_VALUE" \$sysdir\/cmd_to_run.sh/ && !d { print "    # MiyooAfterBurner hook"
            print "    [ -f /mnt/SDCARD/App/MiyooAfterBurner/hook.sh ] && . /mnt/SDCARD/App/MiyooAfterBurner/hook.sh"; d = 1 }
         { print }' "$runtime" > "$runtime.new" && patch_runtime "$runtime.new"
fi
# 2) system-wide: after keymon is started, everything launched later gets the library (MainUI, apps, switcher)
if ! grep -q 'MiyooAfterBurner global' "$runtime" && grep -q '^[[:space:]]*keymon &' "$runtime"; then
    awk '{ print } /^[ \t]*keymon &/ && !d { print "    # MiyooAfterBurner global"
            print "    [ -f /mnt/SDCARD/App/MiyooAfterBurner/global.sh ] && . /mnt/SDCARD/App/MiyooAfterBurner/global.sh"; d = 1 }' \
        "$runtime" > "$runtime.new" && patch_runtime "$runtime.new"
fi
# 3) the game switcher starts with its own LD_PRELOAD
if ! grep -q 'AB_PRELOAD' "$runtime" && grep -q 'LD_PRELOAD="\$miyoodir/lib/libpadsp.so" gameSwitcher' "$runtime"; then
    sed 's#LD_PRELOAD="\$miyoodir/lib/libpadsp.so" gameSwitcher#LD_PRELOAD="${AB_PRELOAD}$miyoodir/lib/libpadsp.so" gameSwitcher#' \
        "$runtime" > "$runtime.new" && patch_runtime "$runtime.new"
fi

if [ $changed -eq 1 ]; then
    sed -i 's/^enabled=.*/enabled=1/' "$conf"
    sh "$appdir/daemon.sh" start
    panel "Hooks installed. Overlay is ON.\nRestart the console once so\ngames load it too."
elif grep -q '^enabled=1' "$conf" && ! [ -f /tmp/.afterburnd ]; then
    sh "$appdir/daemon.sh" start      # e.g. the daemon was stopped
fi

# the settings app: no overlay of its own inside it (it draws a live preview instead)
sysdir=/mnt/SDCARD/.tmp_update
export LD_LIBRARY_PATH="/lib:/config/lib:/mnt/SDCARD/miyoo/lib:$sysdir/lib:$sysdir/lib/parasyte"
cd "$appdir" || exit 1
[ -x "$appdir/abconfig" ] && AB_OFF=1 LD_PRELOAD= "$appdir/abconfig" 2> "$appdir/abconfig.log"
exit 0
