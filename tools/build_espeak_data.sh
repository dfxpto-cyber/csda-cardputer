#!/usr/bin/env bash
# Recompila os dados de voz do eSpeak NG (PC Linux/macOS) e gera
# data/espeak-pt.bin. Só é preciso se quiseres mudar de versão do eSpeak,
# acrescentar línguas/variantes ou alterar o dicionário (pt_list/pt_rules).
# Requisitos: git, cmake, compilador C.
set -euo pipefail
cd "$(dirname "$0")/.."
COMMIT=$(cat components/espeak-ng/UPSTREAM_COMMIT)
WORK=${WORK:-/tmp/espeak-ng-build}
if [ ! -d "$WORK/src" ]; then
    git clone https://github.com/espeak-ng/espeak-ng.git "$WORK/src"
fi
git -C "$WORK/src" checkout -q "$COMMIT"
# Para personalizar a pronúncia: edita $WORK/src/dictsource/pt_list antes de compilar.
cmake -S "$WORK/src" -B "$WORK/build" -DCMAKE_BUILD_TYPE=Release \
      -DUSE_MBROLA=OFF -DUSE_LIBSONIC=OFF -DUSE_LIBPCAUDIO=OFF -DUSE_ASYNC=OFF \
      -DUSE_SPEECHPLAYER=OFF -DUSE_KLATT=OFF
cmake --build "$WORK/build" -j
python3 tools/make_espeak_pack.py "$WORK/build/espeak-ng-data" data/espeak-pt.bin "$@"
# Teste rápido no PC (gera /tmp/teste.wav):
ESPEAK_DATA_PATH="$WORK/build" "$WORK/build/src/espeak-ng" -v roa/pt -w /tmp/teste.wav \
    "Olá. O leitor de documentos está pronto." && echo "Áudio de teste: /tmp/teste.wav"
