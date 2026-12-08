#!/usr/bin/env python3
"""Wrap a picasso SHBIN binary in a C header.

picasso's own -h header only carries uniform offsets, so the DVLB bytes have to
be embedded separately. devkitPro examples do that with bin2s and a .s file;
this build instead generates a plain byte array header, which keeps the shader a
normal prerequisite of the application (no extra linker input, no checked-in
blob) and works the same on every host.

Usage: emit_shbin_header.py <input.shbin> <output.h>
"""
import sys


def main(argv):
    if len(argv) != 3:
        sys.stderr.write("usage: emit_shbin_header.py <in.shbin> <out.h>\n")
        return 2
    with open(argv[1], "rb") as handle:
        data = handle.read()
    if not data:
        sys.stderr.write("empty shader binary: %s\n" % argv[1])
        return 1
    lines = [
        "/* Generated from the picasso output by tools/emit_shbin_header.py.\n"
        " * Do not edit: rebuild the .pica source instead. */\n",
        "#pragma once\n",
        "#include <stddef.h>\n",
        "\nstatic const unsigned char model_shbin[] = {\n",
    ]
    for offset in range(0, len(data), 12):
        chunk = data[offset:offset + 12]
        lines.append("    " + ", ".join("0x%02X" % byte for byte in chunk) + ",\n")
    lines.append("};\n")
    lines.append("\nstatic const size_t model_shbin_size = %d;\n" % len(data))
    with open(argv[2], "w", encoding="utf-8", newline="\n") as handle:
        handle.write("".join(lines))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
