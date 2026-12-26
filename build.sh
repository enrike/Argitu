#!/bin/sh
# Compila el motor (solo necesita gcc) y la interfaz (necesita las cabeceras de X11 y Cairo).
set -e
cd "$(dirname "$0")"
CC=${CC:-gcc}
FLAGS="-std=gnu11 -O3 -Wall -Wextra -fno-math-errno -fno-trapping-math -fvisibility=hidden -fPIC -shared -Isrc"
$CC $FLAGS src/argitu.c -o Argitu.lv2/argitu.so -lm
python3 src/make_ttl.py 2>/dev/null || echo "ttl: se usan los incluidos"
echo "motor: Argitu.lv2/argitu.so"
if [ -f src/argitu_ui.c ] && pkg-config --exists x11 cairo; then
    $CC $FLAGS src/argitu_ui.c -o Argitu.lv2/argitu_ui.so $(pkg-config --cflags --libs x11 cairo) -lm
    echo "interfaz: Argitu.lv2/argitu_ui.so"
else
    echo "interfaz: omitida (faltan libx11-dev y libcairo2-dev)"
fi
