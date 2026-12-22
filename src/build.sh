#!/bin/sh
# Cross-build for the Miyoo Mini (Plus). Run from the repo root:  TC=/path/to/miyoomini-toolchain SDKLIB=/path/to/dir-with-libSDL-1.2.so.0 sh src/build.sh
# TC: the community toolchain (https://github.com/shauninman/union-miyoomini-toolchain); SDKLIB: a copy of the device's /usr/lib (libSDL-1.2.so.0)
set -e
TC=${TC:-/opt/miyoomini-toolchain}; SDKLIB=${SDKLIB:-$TC/arm-linux-gnueabihf/libc/lib}
CC=$TC/bin/arm-linux-gnueabihf-gcc
F="-O2 -mcpu=cortex-a7 -mfpu=neon-vfpv4 -mfloat-abi=hard -D_GNU_SOURCE -Isrc"
OUT=App/MiyooAfterBurner
$CC $F -fPIC -shared -o $OUT/afterburner.so src/afterburner.c -ldl
$CC $F -DAB_DAEMON -o $OUT/afterburnd src/afterburner.c -ldl
$CC $F -I$TC/arm-linux-gnueabihf/libc/usr/include/SDL -D_REENTRANT src/abconfig.c src/gui/gfx.c -o $OUT/abconfig -L$SDKLIB -lSDL -lm
echo "built into $OUT"
