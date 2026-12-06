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

# The ARM GCC on Windows inherits TMP/TEMP=C:\WINDOWS, which an unprivileged
# build cannot write to ("Cannot create temporary file"). Point its temporaries
# at the OS temp folder, outside this tree; the script itself runs no Python.
GCC_TMP="$(cygpath -w /tmp 2>/dev/null || printf '%s' /tmp)"
export TMP="$GCC_TMP" TEMP="$GCC_TMP" TMPDIR="$GCC_TMP"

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
FORBIDDEN='\b(vld1|vst1|vld2|vst2|vadd\.i|vmul\.i|vmla\.i|vcvt\.f32|vmov\.i|vdup\.|vldr?\.(8|16|32|64)|cbz|cbnz|tbb|tbh|sdiv|udiv|it(eq|ne|cc|cs|mi|pl|vs|vc|hi|ls|ge|lt|gt|le))\b'
# NEON is found by its encoding space, not only by mnemonic: the named list
# misses most NEON operations (vpmax, vmlsl, vmull, veor, ...), while every
# ARM-state Advanced SIMD instruction encodes with 0xF2/0xF3/0xF4 in its
# first byte, and VFPv2 (allowed, -mfpu=vfp) encodes with 0xEE/0xED. Raw
# data in .text could decode as one of those, but then the audit names the
# line and it is checked, not silently passed.
NEON_ENCODING='^[[:space:]]*[0-9a-f]+:[[:space:]]+[fF][234][0-9a-fA-F]{6}[[:space:]]'
# Scans one object set by name. An empty set is a named skip, never a pass,
# and a forbidden instruction names the set it came from: a NEON or Thumb-2
# instruction in a CTR object is the same hazard as in a core module.
scan_forbidden() {
    local name="$1" dir="$2"
    if [ -z "$(ls "$dir"/*.o 2>/dev/null)" ]; then
        echo "   $name: skipped (no objects)"
        return 0
    fi
    "$OBJDUMP" -d "$dir"/*.o > "$OUT/$name.dis"
    if grep -Eq "$FORBIDDEN|$NEON_ENCODING" "$OUT/$name.dis"; then
        echo "error: $name: NEON or Thumb-2-only instruction emitted:" >&2
        grep -E "$FORBIDDEN|$NEON_ENCODING" "$OUT/$name.dis" | head -5 >&2
        return 1
    fi
    echo "   $name: clean (no NEON, no Thumb-2, no ARMv7 divide)"
}
scan_forbidden core "$OUT/core" || exit 1

# One shared pin table (M2-121): scripts/references.pins.tsv. This audit and
# bootstrap_references.sh read the same rows, so a pin change cannot drift
# between them; REFERENCES.md stays the authority for the pins themselves.
PINS_TABLE="scripts/references.pins.tsv"
pin_rows() {
    { grep -vE '^[[:space:]]*(#|$)' "$PINS_TABLE" || true; }
}
if [ ! -f "$PINS_TABLE" ]; then
    echo "error: pins-table-missing ($PINS_TABLE)" >&2
    exit 2
fi
LIBCTRU_INC=""
while IFS=$'\t' read -r r_name _r_lang _r_url _r_commit _r_path r_include _r_header; do
    if [ "$r_name" = libctru ]; then
        LIBCTRU_INC="references/$r_include"
    fi
done <<EOF
$(pin_rows)
EOF

echo "== CTR sources against pinned libctru headers =="
if [ -n "$LIBCTRU_INC" ] && [ -d "$LIBCTRU_INC" ]; then
    for source in src/ctr/*.c; do
        "$GCC" -c "${FLAGS[@]}" -I "$LIBCTRU_INC" \
            -D__3DS__ "$source" -o "$OUT/ctr/$(basename "${source%.c}").o"
    done
    echo "   $(ls "$OUT"/ctr/*.o | wc -l) objects (not linked: needs devkitARM)"
else
    echo "   skipped: references/libctru not present (see" \
         "scripts/references.pins.tsv; run scripts/bootstrap_references.sh)"
fi

if [ -n "$LIBCTRU_INC" ] && [ -d "$LIBCTRU_INC" ]; then
    scan_forbidden ctr "$OUT/ctr" || exit 1
else
    echo "   ctr: skipped (no CTR objects: references/libctru not present)"
fi

# citro3d, citro2d and picasso are pinned ahead of the M3 renderer and not used
# yet, but their public headers must parse with our ARMv6K flags: a header that
# does not is a pin or flag problem found now, not in M3. Third-party headers
# are not held to our -Werror; the check is that they parse.
REF_FLAGS=(-std=gnu11 -O2 -march=armv6k -mtune=mpcore -mfloat-abi=hard
           -mfpu=vfp -mtp=soft -mword-relocations -Iinclude -D__3DS__)
# citro2d.h includes <citro3d.h> and citro3d's headers include <3ds.h>, so
# every pinned reference's include dir is on the path when it is present.
REF_INCLUDES=()
while IFS=$'\t' read -r _r_name _r_lang _r_url _r_commit _r_path r_include _r_header; do
    if [ -d "references/$r_include" ]; then
        REF_INCLUDES+=(-I "references/$r_include")
    fi
done <<EOF
$(pin_rows)
EOF
echo "== pinned reference headers (citro3d / citro2d / picasso) =="
while IFS=$'\t' read -r name lang _r_url _r_commit _r_path dir header; do
    if [ "$header" = "-" ]; then
        continue
    fi
    if [ ! -f "references/$dir/$header" ]; then
        echo "   $name: skipped (references/$dir/$header not present)"
        continue
    fi
    # picasso is a C++ library (its headers include <vector>), so it is parsed
    # with the ARM C++ driver when one is installed, and named as a skip
    # otherwise — it is never compiled as C and reported as passing.
    if [ "$lang" = cpp ]; then
        if [ -x "$PREFIX/arm-none-eabi-g++" ]; then
            printf '#include <%s>\nint main() { return 0; }\n' "$header" \
                > "$OUT/ref-$name.cpp"
            "$PREFIX/arm-none-eabi-g++" -c -x c++ -std=c++14 ${REF_INCLUDES[@]} \
                "$OUT/ref-$name.cpp" -o "$OUT/ref-$name.o"
            echo "   $name: $header parses (C++)"
        else
            echo "   $name: skipped (C++; no arm-none-eabi-g++ here)"
        fi
        continue
    fi
    printf '#include <%s>\nint main(void) { return 0; }\n' "$header" \
        > "$OUT/ref-$name.c"
    "$GCC" -c "${REF_FLAGS[@]}" "${REF_INCLUDES[@]}" \
        "$OUT/ref-$name.c" -o "$OUT/ref-$name.o"
    echo "   $name: $header parses"
done <<EOF
$(pin_rows)
EOF

echo "== object size =="
du -ch "$OUT"/core/*.o | tail -1

echo "ARMv6K verification passed"
