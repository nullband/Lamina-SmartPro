#!/bin/bash
# Lamina for handhelds: "./build.sh" builds for your computer, "./build.sh arm" for the TrimUI Smart Pro (aarch64 Linux).
# Needs SDL2. The arm build also needs zig.
set -e
cd "$(dirname "$0")"
SDLI="$(sdl2-config --prefix)/include/SDL2"; FLAGS=""; LIBS=""; mkdir -p build
if [ "$1" = "arm" ]; then
  # ON AIR needs the LAME MP3 encoder. Point LAME_DIR at a static aarch64 build to include it.
  [ -n "$LAME_DIR" ] && { FLAGS="-DHAVE_LAME -I$LAME_DIR/include"; LIBS="$LAME_DIR/lib/libmp3lame.a"; }
  # link against a stand-in SDL2 holding just the symbols used; the device supplies the real one
  c++ -std=c++17 -O1 -I"$SDLI" -c src/main.cpp -o build/probe.o
  nm -u build/probe.o | grep -oE 'SDL_[A-Za-z0-9_]+' | sort -u | sed 's/.*/void *&(void){return 0;}/' > build/sdlstub.c
  zig cc -target aarch64-linux-gnu.2.28 -shared -o build/libSDL2-2.0.so.0 build/sdlstub.c -Wl,-soname,libSDL2-2.0.so.0
  zig c++ -target aarch64-linux-gnu.2.28 -O3 -ffast-math -mcpu=cortex_a53 -std=c++17 -s $FLAGS -I"$SDLI" src/main.cpp $LIBS -Lbuild -l:libSDL2-2.0.so.0 -o build/lamina-arm64
else
  if P=$(brew --prefix lame 2>/dev/null) && [ -f "$P/include/lame/lame.h" ]; then FLAGS="-DHAVE_LAME -I$P/include"; LIBS="-L$P/lib -lmp3lame"; fi
  c++ -std=c++17 -O2 $FLAGS $(sdl2-config --cflags) src/main.cpp $(sdl2-config --libs) $LIBS -o build/lamina
fi
echo built
