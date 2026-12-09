#!/usr/bin/env bash
# CTR-378: build and run the synthetic IRQ round trip on the production modules.
set -euo pipefail
root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
cd "$root"

CC=${CC:-clang}
out=build/tmp/irq-roundtrip
mkdir -p "$out"
cflags=(-std=c11 -O1 -Wall -Wextra -Werror -Iinclude)

objs=()
# memory.c supplies dq_bus_attach_io, which dq_ds_io_attach references.
for unit in ds_mmio guest_irq guest_cpu ipc memory; do
    "$CC" "${cflags[@]}" -c "src/core/$unit.c" -o "$out/$unit.o"
    objs+=("$out/$unit.o")
done

"$CC" "${cflags[@]}" tools/m2/irq_roundtrip.c "${objs[@]}" -o "$out/irq_roundtrip"
"$out/irq_roundtrip"
