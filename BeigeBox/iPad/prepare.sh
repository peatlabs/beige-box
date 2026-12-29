#!/bin/sh
# Prepare what the iPad apps' Xcode project needs, then make the project itself. Run it once,
# and again after a change to project.yml or to the emulators' tables.
# Usage: BeigeBox/iPad/prepare.sh <folder with the source archives of GMP and MPFR>
# The archives, which this script checks but doesn't download:
#   https://ftp.gnu.org/gnu/gmp/gmp-6.3.0.tar.xz
#   https://ftp.gnu.org/gnu/mpfr/mpfr-4.2.2.tar.xz
# It also needs XcodeGen (https://github.com/yonaskolb/XcodeGen).
set -e
HERE="$(cd "$(dirname "$0")" && pwd)"
SRC="$(cd "$HERE/../../BasiliskII/src" && pwd)"
OUT="$HERE/build"
MIN=17.0
mkdir -p "$OUT/generated"

# The paths have spaces, which GMP's and MPFR's build scripts can't handle
WORK="$(mktemp -d /tmp/beigebox-ipad.XXXXXX)"
trap 'rm -rf "$WORK"' EXIT

# GMP and MPFR, for the 68K's floating-point numbers
library() { # <SDK> <target>
  export CC="$(xcrun -sdk $1 -f clang) -target $2 -isysroot $(xcrun -sdk $1 --show-sdk-path)" CFLAGS=-O2 CC_FOR_BUILD=clang
  for p in gmp-6.3.0 mpfr-4.2.2; do
    mkdir -p "$WORK/$1/src"
    tar -xf "$ARCHIVES/$p.tar.xz" -C "$WORK/$1/src"
    cd "$WORK/$1/src/$p"
    # A made-up --build, so that they don't try to run what they compile
    ./configure --build=x86_64-apple-darwin20 --host=aarch64-apple-darwin20 --prefix="$WORK/$1" \
      --enable-static --disable-shared --with-pic $([ $p = gmp-6.3.0 ] || echo --with-gmp="$WORK/$1") &&
    make -j "$(( $(sysctl -n hw.ncpu) / 3 + 1 ))" && make install || return 1
  done
}
if [ ! -f "$OUT/iphoneos/lib/libmpfr.a" ] || [ ! -f "$OUT/iphonesimulator/lib/libmpfr.a" ]; then
  [ -n "$1" ] || { sed -n '4,8s/^# //p' "$0" >&2; exit 1; }
  ARCHIVES="$(cd "$1" && pwd)"
  (cd "$ARCHIVES" && shasum -a 256 -c - <<SUMS
a3c2b80201b89e68616f4ad30bc66aee4927c3ce50e33929ca819d5c43538898  gmp-6.3.0.tar.xz
b67ba0383ef7e8a8563734e2e889ef5ec3c3b898a01d00fa0a6869ad81c6ce01  mpfr-4.2.2.tar.xz
SUMS
  )
  (library iphoneos arm64-apple-ios$MIN) > "$WORK/iphoneos.log" 2>&1 & a=$!
  (library iphonesimulator arm64-apple-ios$MIN-simulator) > "$WORK/iphonesimulator.log" 2>&1 & b=$!
  wait $a || { tail -30 "$WORK/iphoneos.log" >&2; exit 1; }
  wait $b || { tail -30 "$WORK/iphonesimulator.log" >&2; exit 1; }
  for s in iphoneos iphonesimulator; do
    mkdir -p "$OUT/$s/lib" "$OUT/$s/include"
    cp "$WORK/$s/lib/libgmp.a" "$WORK/$s/lib/libmpfr.a" "$OUT/$s/lib/"
    cp "$WORK/$s/include/"*.h "$OUT/$s/include/"
  done
  echo "Built GMP and MPFR"
fi

# The 68K emulator's instructions, written by a program that runs on this Mac
cd "$WORK"
FLAGS="-O1 -w -DDIRECT_ADDRESSING -DFPU_MPFR"
set -- -include "$SRC/iOS/config.h" -I"$SRC/iOS" -I"$SRC/uae_cpu" -I"$SRC/include" -I"$SRC/Unix" -I"$SRC/CrossPlatform"
clang $FLAGS "$@" "$SRC/uae_cpu/build68k.c" -o build68k
./build68k < "$SRC/uae_cpu/table68k" > cpudefs.cpp
clang $FLAGS "$@" -c "$SRC/uae_cpu/gencpu.c" -o gencpu.o
clang++ $FLAGS "$@" gencpu.o "$SRC/uae_cpu/readcpu.cpp" cpudefs.cpp -o gencpu
./gencpu
cp cpudefs.cpp cpuemu.cpp cpustbl.cpp cputbl.h "$OUT/generated/"
for i in 1 2 3 4 5 6 7 8; do
  printf '#define PART_%s 1\n#include "cpuemu.cpp"\n' $i > "$OUT/generated/cpuemu$i.cpp"
done

# The PowerPC emulator's, which a script makes from its own source
PPC="$HERE/../../SheepShaver/src"
clang++ -target arm64-apple-ios$MIN -isysroot "$(xcrun -sdk iphoneos --show-sdk-path)" -std=gnu++17 -w -E -DGENEXEC \
  -DHAVE_CONFIG_H=1 -DOS_darwin=1 -I"$PPC/iOS" -I"$PPC/include" -I"$PPC/Unix" -I"$PPC/CrossPlatform" \
  -I"$PPC/kpx_cpu/include" -I"$PPC/kpx_cpu/src" -idirafter "$SRC/include" \
  "$PPC/kpx_cpu/src/cpu/ppc/ppc-decode.cpp" > ppc-decode.i
perl "$PPC/kpx_cpu/src/cpu/ppc/genexec.pl" < ppc-decode.i > ppc-execute-impl.cpp
[ -s ppc-execute-impl.cpp ] && cp ppc-execute-impl.cpp "$OUT/generated/"

# Mach exception messages: macOS has these functions in its system library, iPadOS doesn't
SDK="$(xcrun -sdk macosx --show-sdk-path)"
xcrun mig -arch arm64 -isysroot "$SDK" -server mach_exc_server.c -user mach_exc_user.c \
  -header mach_exc.h -sheader mach_exc_server.h "$SDK/usr/include/mach/mach_exc.defs"
cp mach_exc* "$OUT/generated/"
echo "Generated the emulators' sources"

if command -v xcodegen > /dev/null; then
  cd "$HERE" && xcodegen generate --quiet && echo "Made $HERE/Beige Box.xcodeproj"
else
  echo "XcodeGen is missing, so there's no Xcode project yet" >&2; exit 1
fi
