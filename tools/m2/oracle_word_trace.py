#!/usr/bin/env python3
"""CTR-380: trace writes to one main-RAM word in the local melonDS oracle.

The question is who writes bit 12 of 0x027FFF8C. This patch answers it from the
reference emulator instead of from reading code: every ARM9 and ARM7 store to
that word prints one line with the CPU, the value and the PC.

Applied to the ignored `build/tmp/melonds-src` checkout only, never to a
tracked tree and never to our binary. Idempotent. With `DQIX_WORD_TRACE` unset
the oracle writes no file and its output is unchanged.

    <cpu> w8|w16|w32 addr=0x........ val=0x........ pc=0x........

Usage: python3 tools/m2/oracle_word_trace.py [--check]
"""

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SOURCE = ROOT / "build" / "tmp" / "melonds-src" / "src" / "NDS.cpp"
MARKER = "// CTR-380: main-RAM word trace"
WATCH = 0x023FFF8C  # masked to 4 MiB; the ARM9 mirror 0x027FFF8C is the same

HELPER_TEMPLATE = """// CTR-380: main-RAM word trace, local research patch, never shipped.
namespace {
FILE* WordTraceFile()
{
    static FILE* file = nullptr;
    static bool opened = false;
    if (!opened)
    {
        opened = true;
        const char* path = getenv("DQIX_WORD_TRACE");
        if (path && path[0]) file = fopen(path, "w");
    }
    return file;
}
void WordTrace(const char* cpu, const char* width, u32 addr, u32 val, u32 pc)
{
    if ((addr & 0x003FFFFF) != @WATCH@u) return;
    FILE* file = WordTraceFile();
    if (!file) return;
    fprintf(file, "%s %s addr=0x%08X val=0x%08X pc=0x%08X\\n",
            cpu, width, addr, val, pc);
    fflush(file);
}
}
"""

HELPER = HELPER_TEMPLATE.replace("@WATCH@", "0x%08X" % WATCH)

EDITS = [
    (
        "void NDS::ARM9Write16(u32 addr, u16 val)\n{\n    addr &= ~0x1;\n",
        "void NDS::ARM9Write16(u32 addr, u16 val)\n{\n"
        '    WordTrace("arm9", "w16", addr, val, ARM9.R[15]);\n'
        "    addr &= ~0x1;\n",
    ),
    (
        "void NDS::ARM9Write32(u32 addr, u32 val)\n{\n    addr &= ~0x3;\n",
        "void NDS::ARM9Write32(u32 addr, u32 val)\n{\n"
        '    WordTrace("arm9", "w32", addr, val, ARM9.R[15]);\n'
        "    addr &= ~0x3;\n",
    ),
    (
        "void NDS::ARM7Write16(u32 addr, u16 val)\n{\n",
        "void NDS::ARM7Write16(u32 addr, u16 val)\n{\n"
        '    WordTrace("arm7", "w16", addr, val, ARM7.R[15]);\n',
    ),
    (
        "void NDS::ARM7Write32(u32 addr, u32 val)\n{\n",
        "void NDS::ARM7Write32(u32 addr, u32 val)\n{\n"
        '    WordTrace("arm7", "w32", addr, val, ARM7.R[15]);\n',
    ),
]


def main() -> int:
    if not SOURCE.exists():
        print(f"error: no oracle source at {SOURCE}", file=sys.stderr)
        return 2
    text = SOURCE.read_text(encoding="utf-8", errors="replace")
    if MARKER in text:
        print("already patched")
        return 0
    if "--check" in sys.argv:
        print("not patched")
        return 1
    for anchor, replacement in EDITS:
        count = text.count(anchor)
        if count != 1:
            print(f"error: anchor occurs {count} times: "
                  f"{anchor.splitlines()[0]}", file=sys.stderr)
            return 2
        text = text.replace(anchor, replacement, 1)
    anchor = "namespace melonDS\n{\n"
    if text.count(anchor) != 1:
        print("error: namespace anchor is not unique", file=sys.stderr)
        return 2
    text = text.replace(anchor, anchor + HELPER, 1)
    SOURCE.write_text(text, encoding="utf-8")
    print("patched")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
