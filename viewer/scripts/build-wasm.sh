#!/usr/bin/env bash
# Builds the two WebAssembly modules of the viewer with the pinned wasi-sdk:
#   viewer/src/wasm/conker_audio.wasm: the game's own audio C (conker/src, compiled unchanged), the shims
#     in viewer/wasm/audio/ and the RSP interpreter in viewer/wasm/rsp/. See docs/formats/audio-engine.md.
#   viewer/src/wasm/conker_gfx.wasm: the same RSP interpreter with the graphics-task harness in
#     viewer/wasm/gfx/ (an RDRAM and an RDP command capture; no game C). See docs/formats/gfx-ucode.md.
# Usage: scripts/build-wasm.sh  (or: npm run build:wasm)
#
# The outputs hold compiled code of this repository only: no ROM data. They are build artefacts (gitignored).
set -euo pipefail

here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
viewer="$(dirname "$here")"
repo="$(dirname "$viewer")"
C="$repo/conker"
W="$viewer/wasm"
out="$viewer/src/wasm/conker_audio.wasm"

sdk="$("$here/wasi-sdk.sh")"
CC="$sdk/bin/clang"

obj="$(mktemp -d "${TMPDIR:-/tmp}/conker-wasm.XXXXXX")"
trap 'rm -rf "$obj"' EXIT

# The game's C. Order does not matter; the list is explicit so that a new file is a deliberate addition.
GAME_SRCS=(
  # n_audio: synthesizer, sequence player, sound player (Rare's copies of the SDK library)
  src/libultra/audio/bnkf.c src/libultra/audio/cents2ratio.c src/libultra/audio/heap.c src/libultra/audio/osc.c
  src/libultra/audio/n_auxbus.c src/libultra/audio/n_cseqnextdelta.c src/libultra/audio/n_cspgetstate.c
  src/libultra/audio/n_cspgettempo.c src/libultra/audio/n_csplayer.c src/libultra/audio/n_cspplay.c
  src/libultra/audio/n_cspsendmidi.c src/libultra/audio/n_cspsetbank.c src/libultra/audio/n_cspsetpan.c
  src/libultra/audio/n_cspsetseq.c src/libultra/audio/n_cspsetvol.c src/libultra/audio/n_cspstop.c
  src/libultra/audio/n_csq.c src/libultra/audio/n_drvrNew.c src/libultra/audio/n_env.c src/libultra/audio/n_event.c
  src/libultra/audio/n_mainbus.c src/libultra/audio/n_resample.c src/libultra/audio/n_reverb.c
  src/libultra/audio/n_seqplayer.c src/libultra/audio/n_sl.c src/libultra/audio/n_sndplayer.c
  src/libultra/audio/n_synaddplayer.c src/libultra/audio/n_synallocfx.c src/libultra/audio/n_synallocvoice.c
  src/libultra/audio/n_syndelete.c src/libultra/audio/n_synfreevoice.c src/libultra/audio/n_syngetfxref.c
  src/libultra/audio/n_synsetfxmix.c src/libultra/audio/n_synsetfxparam.c src/libultra/audio/n_synsetpan.c
  src/libultra/audio/n_synsetpitch.c src/libultra/audio/n_synsetpriority.c src/libultra/audio/n_synsetvol.c
  src/libultra/audio/n_synstartvoiceparam.c src/libultra/audio/n_synstopvoice.c src/libultra/audio/n_synthesizer.c
  # Rare's additions (audiomgr.c and seqplayer.c are compiled through viewer/wasm/audio/*_unit.c)
  src/init/Audio/AdpcmLoad/adpcmload.c src/init/Audio/OutputMode/outputmode.c src/init/Audio/SeqChannel/seqchannel.c
  src/init/Audio/SeqCtrl/seqctrl.c src/init/Audio/SeqFxMix/seqfxmix.c src/init/Audio/SeqFxParam/seqfxparam.c
  src/init/Audio/SeqPause/seqpause.c src/init/Audio/SynLowPassCount/synlowpasscount.c
  src/init/Audio/SynLowPassCutoff/synlowpasscutoff.c src/init/Audio/SynLowPassGain/synlowpassgain.c
  src/init/Audio/VoiceLowPass/voicelowpass.c
  # the math the audio code calls
  src/libultra/gu/sinf.c src/game/Math/Atan2/atan2.c src/game/Math/AcosLookup/acoslookup.c
  src/game/Math/AcosTable/acostable.c
)
SHIM_SRCS=(audio/implicit.c audio/audiomgr_unit.c audio/seqplayer_unit.c audio/platform.c audio/game.c audio/swap.c audio/task.c audio/engine.c)

# -std=gnu89, signed char, wrapping overflow, no strict aliasing: the dialect the decompiled C is written in
# (IDO, K&R-tolerant). -ffp-contract=off: no fused multiply-add, as on the R4300. -w: the C is not ours to
# clean up for clang's diagnostics; real problems (wrong prototypes) surface as link errors below.
COMMON=(--target=wasm32-wasip1 -O2 -std=gnu89 -ffreestanding -fsigned-char -fno-strict-aliasing -fwrapv
  -fno-delete-null-pointer-checks -ffp-contract=off -fvisibility=hidden -w
  -D_LANGUAGE_C -D_FINALROM -DF3DEX_GBI_2 -D_MIPS_SZLONG=32 -DVERSION=VERSION_US '-DGLOBAL_ASM(...)='
  -I "$C" -I "$C/include" -I "$C/include/2.0L" -I "$C/include/2.0L/PR" -I "$C/include/libc"
  -I "$C/src/libultra/os" -I "$C/src/libultra/audio" -I "$C/src/libultra/io" -I "$C/src")

# viewer/wasm/audio/audiomgr_unit.c redefines these names of audiomgr.c to make its bank state one struct
# (see the comment there). A rename in audiomgr.c would switch that off with no compile error and corrupt
# the bank lists at run time, so the exact text it relies on must still be there.
bank_guard="$C/src/init/Audio/AudioMgr/audiomgr.c"
for line in \
  '#define BANK_STATE (*(BankState *)&gBankListsReady)' \
  'static u8 gBankListsReady;' \
  'static struct BankRecord *gLoadedBanks;' \
  'static struct BankRecord *gFreeBanks;' \
  'static struct BankRecord *gDmaBanks;' \
  'static struct BankRecord *gReleaseBanks;'; do
  if ! grep -qF -- "$line" "$bank_guard"; then
    echo "build-wasm.sh: $bank_guard no longer contains: $line" >&2
    echo "  Update viewer/wasm/audio/audiomgr_unit.c (the #defines and this list) to the new names." >&2
    exit 1
  fi
done

objs=()
for f in "${GAME_SRCS[@]}"; do
  o="$obj/game_$(basename "$f" .c).o"
  "$CC" "${COMMON[@]}" -nostdinc -c -o "$o" "$C/$f"
  objs+=("$o")
done
for f in "${SHIM_SRCS[@]}"; do
  o="$obj/shim_$(basename "$f" .c).o"
  "$CC" "${COMMON[@]}" -nostdlibinc -Werror=implicit-function-declaration -c -o "$o" "$W/$f"
  objs+=("$o")
done
"$CC" --target=wasm32-wasip1 -O2 -std=c11 -ffreestanding -nostdlibinc -fvisibility=hidden -Wall -Wextra -Werror \
  -c -o "$obj/rsp.o" "$W/rsp/rsp.c"
objs+=("$obj/rsp.o")

# The linear memory is the console's RDRAM, linked at KSEG0: data, bss and stack all sit in
# [0x80000400, 0x80800000). --fatal-warnings turns a function signature mismatch (a call through a wrong
# K&R prototype, which would trap at run time) into a build error.
mkdir -p "$(dirname "$out")"
"$CC" --target=wasm32-wasip1 -nostdlib -o "$out" "${objs[@]}" \
  -Wl,--no-entry -Wl,--fatal-warnings -Wl,--gc-sections -Wl,--strip-all \
  -Wl,--global-base=2147484672 -Wl,--no-stack-first -Wl,-z,stack-size=262144 \
  -Wl,--initial-memory=2155872256 -Wl,--max-memory=2155872256

echo "built $out ($(wc -c < "$out") bytes) with $("$CC" --version | head -1)"

# The graphics harness: its own small module. RDRAM and the capture buffer are plain arrays in its memory
# (8 MB + 16 MB of bss), so 32 MB of linear memory hold everything.
gfx_out="$viewer/src/wasm/conker_gfx.wasm"
"$CC" --target=wasm32-wasip1 -O2 -std=c11 -ffreestanding -nostdlibinc -fvisibility=hidden -Wall -Wextra -Werror \
  -c -o "$obj/gfx_host.o" "$W/gfx/host.c"
"$CC" --target=wasm32-wasip1 -nostdlib -o "$gfx_out" "$obj/gfx_host.o" "$obj/rsp.o" \
  -Wl,--no-entry -Wl,--fatal-warnings -Wl,--gc-sections -Wl,--strip-all \
  -Wl,-z,stack-size=65536 -Wl,--initial-memory=33554432 -Wl,--max-memory=33554432

echo "built $gfx_out ($(wc -c < "$gfx_out") bytes)"
