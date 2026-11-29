#!/usr/bin/env bash
# Kääntää DSP:n kartoitustyökalun (S16, docs/dsp-kartoitus.md).
#
#   bash tools/dsp_sweep/build.sh                       # -> tools/dsp_sweep/build/dsp_sweep
#   SAN=0 bash tools/dsp_sweep/build.sh                 # ilman ASan/UBSania (MinGW-g++)
#   DSP=polku/dsp.h NAME=c bash tools/dsp_sweep/build.sh       # -> build/dsp_sweep-c
#   DSP_REF=3b1f5bd NAME=c bash tools/dsp_sweep/build.sh       # dsp.h git-versiosta
#   CXX=clang++ bash tools/dsp_sweep/build.sh
#
# DSP:n vaihto: processor.h sisältää "dsp.h":n lainausmerkein, jolloin kääntäjä
# etsii sen ensin processor.h:n omasta hakemistosta, eikä pelkkä -I-polku
# riitä. Siksi vaihdettaessa firmware/src/core/*.h kopioidaan
# build/overlay-NAME/core/:een, dsp.h korvataan, ja käännös näkee vain tämän
# kopion (-Ifirmware/src jätetään pois). Muut corin otsakkeet ovat siis aina
# työpuun versioita; vain dsp.h vaihtuu. Vaihdettavan dsp.h:n on toteutettava
# sama julkinen rajapinta (Dsp::configure/reset/push/channel/rpm).
#
# Ohjelma tulostaa käytetyn dsp.h:n tunnisteen (SBX_SWEEP_DSP_ID: lähde ja
# git hash-object), jotta CSV:stä näkee, millä DSP:llä se on ajettu.
#
# Samat varoitusliput kuin tools/replay/build.sh:ssa; -O2, koska oletusruudukko
# on 2304 x 8 s = 18 milj. Processor::pushia.
set -eu
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
FW="$ROOT/firmware"
OUT="$ROOT/tools/dsp_sweep/build"
CXX="${CXX:-g++}"
NAME="${NAME:-}"
mkdir -p "$OUT"

SUFFIX=""
[ -n "$NAME" ] && SUFFIX="-$NAME"
if [ -n "${DSP:-}" ] || [ -n "${DSP_REF:-}" ]; then
  [ -n "$NAME" ] || { echo "DSP/DSP_REF vaatii NAME=..., ettei oletusohjelma korvaudu" >&2; exit 2; }
  OV="$OUT/overlay-$NAME"
  rm -rf "$OV"
  mkdir -p "$OV/core"
  cp "$FW"/src/core/*.h "$OV/core/"
  if [ -n "${DSP_REF:-}" ]; then
    git -C "$ROOT" show "$DSP_REF:firmware/src/core/dsp.h" > "$OV/core/dsp.h"
    SRC_ID="git $DSP_REF:firmware/src/core/dsp.h"
  else
    cp "$DSP" "$OV/core/dsp.h"
    SRC_ID="$DSP"
  fi
  INC=(-I"$OV")
  HASH="$(git -C "$ROOT" hash-object "$OV/core/dsp.h")"
else
  INC=(-I"$FW/src")
  SRC_ID="firmware/src/core/dsp.h (työpuu)"
  HASH="$(git -C "$ROOT" hash-object "$FW/src/core/dsp.h")"
fi
ID="$SRC_ID, blob ${HASH:0:12}"

FLAGS=(-std=gnu++17 -O2 -g -Wall -Wextra -Wshadow -Wdouble-promotion -Werror
       "${INC[@]}" -I"$FW/test/support" -DSUCKBOXX_NATIVE_TEST "-DSBX_SWEEP_DSP_ID=\"$ID\"")
if [ "${SAN:-1}" != "0" ]; then
  FLAGS+=(-fsanitize=address,undefined -fno-sanitize-recover=undefined)
fi
"$CXX" "${FLAGS[@]}" "$ROOT/tools/dsp_sweep/dsp_sweep.cpp" -o "$OUT/dsp_sweep$SUFFIX"
echo "käännetty: $OUT/dsp_sweep$SUFFIX ($ID)"
