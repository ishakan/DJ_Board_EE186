#!/bin/zsh
set -eu
cd "$(dirname "$0")/.."
programmer="$(find /Applications/STM32CubeIDE.app -name STM32_Programmer_CLI -print -quit)"
case "${1:-}" in
  --daisy-only) ;;
  "") "$programmer" -c port=SWD -w "nucleo/treedix test/build_onboard/ee186_controller.elf" -v -rst ;;
  *) echo "Usage: $0 [--daisy-only]" >&2; exit 2 ;;
esac
"$programmer" -c port=USB1 -w "daisy/build_mixer/ee186_mixer.bin" 0x08000000 -v
if [[ "${1:-}" == --daisy-only ]]; then
  echo 'Daisy image verified. Tap RESET once on the Daisy with BOOT released.'
else
  echo 'Both images verified. Tap RESET once on the Daisy with BOOT released.'
fi
