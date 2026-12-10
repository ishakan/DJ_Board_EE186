#!/bin/sh
set -eu
ROOT="$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)"
OUT="${1:-$(mktemp -d "${TMPDIR:-/tmp}/ee186-mixer.XXXXXX")}"
mkdir -p "$OUT"
OUT="$(cd "$OUT" && pwd)"
python3 "$ROOT/tools/make_test_tracks.py" "$OUT" --seconds 1
set --
format=WAV
if [ "${EE186_TEST_FORMAT:-wav}" = flac ]; then
    "${FLAC:-flac}" --silent -o "$OUT/DECKA.FLAC" "$OUT/DECKA.WAV"
    "${FLAC:-flac}" --silent -o "$OUT/DECKB.FLAC" "$OUT/DECKB.WAV"
    "${CC:-cc}" -std=c99 -Wall -Wextra -Werror -fsanitize=undefined \
        -fno-sanitize-recover=all -c "$ROOT/daisy/src/flac_decoder.c" -o "$OUT/flac_decoder.o"
    set -- -DEE186_FLAC "$OUT/flac_decoder.o"
    format=FLAC
fi
(
    set -C
    cat "$OUT/DECKB.$format" > "$OUT/TRACK007.$format"
    cat "$OUT/DECKA.$format" > "$OUT/TRACK7.$format"
    cat "$OUT/DECKA.$format" > "$OUT/TRACK1.$format"
    cat "$OUT/DECKB.$format" > "$OUT/TRACK42.$format"
    cat "$OUT/DECKA.$format" > "$OUT/TRACK255.$format"
)
"${CXX:-c++}" -std=c++14 -Wall -Wextra -Werror -fsanitize=undefined \
    -fno-sanitize-recover=all -DEE186_HOST_TEST -I"$ROOT/tools" -I"$ROOT/shared" \
    "$ROOT/tools/test_mixer.cpp" "$@" -o "$OUT/test_mixer"
cd "$OUT"
./test_mixer
"${CXX:-c++}" -std=c++14 -Wall -Wextra -Werror -fsanitize=undefined \
    -fno-sanitize-recover=all -I"$ROOT/shared" \
    "$ROOT/tools/test_sd_spi.cpp" -o "$OUT/test_sd_spi"
./test_sd_spi
python3 - <<'PY'
from pathlib import Path
import wave

with wave.open("MIXED.WAV", "wb") as output:
    output.setparams((2, 2, 48000, 0, "NONE", "not compressed"))
    output.writeframes(Path("mix.pcm").read_bytes())
PY
printf 'Mixed WAV written to %s/MIXED.WAV\n' "$OUT"
