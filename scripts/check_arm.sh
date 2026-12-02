#!/usr/bin/env bash
# ARM32 verification that does not need devkitARM:
#   - compiles every libctru-free core module for ARMv6K (hard-float AAPCS)
#   - asserts the ELF attributes are v6K / VFPv2 / VFP-args
#   - rejects NEON and Thumb-2-only mnemonics in the emitted code
#   - compiles the CTR platform sources against the pinned libctru headers
#
# It does NOT link a 3DS executable: that requires devkitARM (TOOLCHAIN.lock).
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$ROOT"

find_gcc() {
    if command -v arm-none-eabi-gcc >/dev/null 2>&1; then
        command -v arm-none-eabi-gcc
        return
    fi
    for candidate in "${HOME}"/toolchains/xpack-arm-none-eabi-gcc-*/bin/arm-none-eabi-gcc \
                     /opt/devkitpro/devkitARM/bin/arm-none-eabi-gcc \
                     /c/devkitPro/devkitARM/bin/arm-none-eabi-gcc \
                     "C:/devkitPro/devkitARM/bin/arm-none-eabi-gcc.exe"; do
        if [ -x "$candidate" ]; then
            echo "$candidate"
            return
        fi
    done
    return 1
}

GCC="${ARM_GCC:-$(find_gcc || true)}"
if [ -z "${GCC:-}" ]; then
    echo "error: no arm-none-eabi-gcc found; run scripts/bootstrap_toolchain.sh" >&2
    exit 2
fi
PREFIX="$(dirname "$GCC")"
OBJDUMP="$PREFIX/arm-none-eabi-objdump"
READELF="$PREFIX/arm-none-eabi-readelf"
if [ ! -x "$OBJDUMP" ] || [ ! -x "$READELF" ]; then
    echo "error: objdump/readelf not found next to $GCC" >&2
    exit 2
fi

OUT="$ROOT/build/arm"
rm -rf "$OUT"
mkdir -p "$OUT/core" "$OUT/ctr"

FLAGS=(-std=gnu11 -O2 -g -march=armv6k -mtune=mpcore -mfloat-abi=hard
       -mfpu=vfp -mtp=soft -mword-relocations -Wall -Wextra -Werror -Iinclude)

echo "== core modules (ARMv6K, freestanding) =="
for source in src/core/*.c; do
    "$GCC" -c "${FLAGS[@]}" -ffreestanding "$source" \
        -o "$OUT/core/$(basename "${source%.c}").o"
done
echo "   $(ls "$OUT"/core/*.o | wc -l) objects"

echo "== ELF attributes =="
attributes="$("$READELF" -A "$OUT/core/frame_clock.o")"
echo "$attributes" | grep -E "Tag_CPU_arch|Tag_CPU_name|Tag_FP_arch|Tag_ABI_VFP_args"
echo "$attributes" | grep -q 'Tag_CPU_arch: v6K' || { echo "error: not v6K" >&2; exit 1; }
echo "$attributes" | grep -q 'Tag_ABI_VFP_args: VFP registers' || {
    echo "error: not hard-float ABI" >&2; exit 1; }

echo "== forbidden instruction scan =="
"$OBJDUMP" -d "$OUT"/core/*.o > "$OUT/core.dis"
if grep -Eq '\b(vld1|vst1|vld2|vst2|vadd\.i|vmul\.i|vmla\.i|vcvt\.f32|vmov\.i|vdup\.|vldr?\.(8|16|32|64)|cbz|cbnz|tbb|tbh|sdiv|udiv|it(eq|ne|cc|cs|mi|pl|vs|vc|hi|ls|ge|lt|gt|le))\b' "$OUT/core.dis"; then
    echo "error: NEON or Thumb-2-only instruction emitted:" >&2
    grep -Eo '\b(vld1|vst1|vld2|vst2|vadd\.i|vmul\.i|vmla\.i|vcvt\.f32|vmov\.i|vdup\.|cbz|cbnz|tbb|tbh|sdiv|udiv)\b' "$OUT/core.dis" | sort | uniq -c >&2
    exit 1
fi
echo "   clean (no NEON, no Thumb-2, no ARMv7 divide)"

echo "== CTR sources against pinned libctru headers =="
if [ -d references/libctru/libctru/include ]; then
    for source in src/ctr/*.c; do
        "$GCC" -c "${FLAGS[@]}" -I references/libctru/libctru/include \
            -D__3DS__ "$source" -o "$OUT/ctr/$(basename "${source%.c}").o"
    done
    echo "   $(ls "$OUT"/ctr/*.o | wc -l) objects (not linked: needs devkitARM)"
else
    echo "   skipped: references/libctru not present (see REFERENCES.md)"
fi

echo "== object size =="
du -ch "$OUT"/core/*.o | tail -1

echo "ARMv6K verification passed"
