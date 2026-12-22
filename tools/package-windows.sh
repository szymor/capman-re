#!/bin/sh
# Builds the Windows version with mingw-w64 and packs it into dist/capman-win64.zip:
# capman.exe, capman-server.exe, assets\ and the DLLs they need.
#   tools/package-windows.sh [extra cmake options]
# On Linux it cross-compiles: needs x86_64-w64-mingw32-gcc and SDL3 / SDL3_mixer built for
# mingw-w64. In an MSYS2 shell (UCRT64 or MINGW64) it builds natively. Without ENet the
# package has no network play. MINGW_PREFIX (default /usr/x86_64-w64-mingw32; MSYS2 sets it)
# is where the libraries and their DLLs (in bin/) are.
set -eu
cd "$(dirname "$0")/.."
TRIPLET=x86_64-w64-mingw32
BUILD=build-win
OUT=dist/capman-win64
case "$(uname -s)" in
MINGW* | MSYS*) # native
    PREFIX=$MINGW_PREFIX
    OBJDUMP=objdump
    ;;
*)
    PREFIX=${MINGW_PREFIX:-/usr/$TRIPLET}
    OBJDUMP=$TRIPLET-objdump
    set -- -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-w64-x86_64.cmake -DMINGW_PREFIX="$PREFIX" "$@"
    ;;
esac

cmake -S . -B "$BUILD" -DCMAKE_BUILD_TYPE=Release -DCAPMAN_REQUIRE_ENET=OFF "$@"
cmake --build "$BUILD" --parallel
rm -rf "$OUT"
cmake --install "$BUILD" --prefix "$OUT" --strip

# The DLLs each binary imports, and theirs in turn, from the mingw tree. System DLLs
# (KERNEL32, api-ms-win-*, ...) are not there and are left out.
todo="$OUT/capman.exe $OUT/capman-server.exe"
while [ -n "$todo" ]; do
    next=""
    for f in $todo; do
        for dll in $($OBJDUMP -p "$f" | sed -n 's/^\s*DLL Name: //p'); do
            [ -e "$OUT/$dll" ] && continue
            src=$(find "$PREFIX/bin" "$PREFIX/lib" -maxdepth 1 -iname "$dll" 2>/dev/null | head -n 1)
            [ -n "$src" ] || continue
            cp "$src" "$OUT/"
            next="$next $OUT/$dll"
        done
    done
    todo=$next
done

if grep -q "ENET_FOUND:INTERNAL=1" "$BUILD/CMakeCache.txt"; then net=yes; else net="no (no mingw ENet)"; fi
(cd dist && rm -f capman-win64.zip && cmake -E tar cf capman-win64.zip --format=zip capman-win64)
echo "dist/capman-win64.zip: $(ls "$OUT" | tr '\n' ' ')"
echo "network play: $net"
