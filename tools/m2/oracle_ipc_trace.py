#!/usr/bin/env python3
"""CTR-376: add the IPCSYNC/IPCFIFOCNT trace to the local melonDS oracle.

The patch is applied to the ignored `build/tmp/melonds-src` checkout, never to a
tracked tree and never to our binary (ADR-013 keeps the oracle a separate
process). It is idempotent: a file that already contains the marker is left
alone. With `DQIX_IPC_TRACE` unset the oracle opens no file and every existing
output stays byte-identical; with it set, each IPCSYNC (0x04000180) and
IPCFIFOCNT (0x04000184) access on either CPU writes one line:

    <cpu> <r|w> addr=0x........ val=0x........ reg=0x........ pc=0x........

`val` is the value written (0 for a read), `reg` is the register value after the
access, and `pc` is the program counter of the accessing CPU.

Usage: python3 tools/m2/oracle_ipc_trace.py [--check]
"""

import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent.parent
SOURCE = ROOT / "build" / "tmp" / "melonds-src" / "src" / "NDS.cpp"
MARKER = "CTR-376: IPCSYNC/IPCFIFOCNT trace"

HELPER = """
// CTR-376: IPCSYNC/IPCFIFOCNT trace, local research patch, never shipped.
namespace {
FILE* IpcTraceFile()
{
    static FILE* file = nullptr;
    static bool opened = false;
    if (!opened)
    {
        opened = true;
        const char* path = getenv("DQIX_IPC_TRACE");
        if (path && path[0]) file = fopen(path, "w");
    }
    return file;
}
bool g_ipcTraceSuppress = false;
void IpcTrace(const char* cpu, char op, u32 addr, u32 value, u32 reg, u32 pc)
{
    if (g_ipcTraceSuppress) return;
    FILE* file = IpcTraceFile();
    if (!file) return;
    fprintf(file, "%s %c addr=0x%08X val=0x%08X reg=0x%08X pc=0x%08X\\n",
            cpu, op, addr, value, reg, pc);
    fflush(file);
}
}
"""

# (anchor, replacement). Each anchor occurs exactly once in melonDS 1.1.
EDITS = [
    (
        "namespace melonDS\n{\n",
        "namespace melonDS\n{\n" + HELPER,
    ),
    (
        "    case 0x04000180: return IPCSync9;\n",
        "    case 0x04000180:\n"
        "        IpcTrace(\"arm9\", 'r', addr, 0, IPCSync9, ARM9.R[15]);\n"
        "        return IPCSync9;\n",
    ),
    (
        "    case 0x04000180: return IPCSync7;\n",
        "    case 0x04000180:\n"
        "        IpcTrace(\"arm7\", 'r', addr, 0, IPCSync7, ARM7.R[15]);\n"
        "        return IPCSync7;\n",
    ),
    (
        "            if (IPCFIFO7.IsEmpty())     val |= 0x0100;\n"
        "            else if (IPCFIFO7.IsFull()) val |= 0x0200;\n"
        "            return val;\n",
        "            if (IPCFIFO7.IsEmpty())     val |= 0x0100;\n"
        "            else if (IPCFIFO7.IsFull()) val |= 0x0200;\n"
        "            IpcTrace(\"arm9\", 'r', addr, 0, val, ARM9.R[15]);\n"
        "            return val;\n",
    ),
    (
        "            if (IPCFIFO9.IsEmpty())     val |= 0x0100;\n"
        "            else if (IPCFIFO9.IsFull()) val |= 0x0200;\n"
        "            return val;\n",
        "            if (IPCFIFO9.IsEmpty())     val |= 0x0100;\n"
        "            else if (IPCFIFO9.IsFull()) val |= 0x0200;\n"
        "            IpcTrace(\"arm7\", 'r', addr, 0, val, ARM7.R[15]);\n"
        "            return val;\n",
    ),
    (
        "        IPCSync9 |= (val & 0x4F00);\n"
        "        if ((val & 0x2000) && (IPCSync7 & 0x4000))\n"
        "        {\n"
        "            SetIRQ(1, IRQ_IPCSync);\n"
        "        }\n"
        "        return;\n",
        "        IPCSync9 |= (val & 0x4F00);\n"
        "        if ((val & 0x2000) && (IPCSync7 & 0x4000))\n"
        "        {\n"
        "            SetIRQ(1, IRQ_IPCSync);\n"
        "        }\n"
        "        IpcTrace(\"arm9\", 'w', addr, val, IPCSync9, ARM9.R[15]);\n"
        "        return;\n",
    ),
    (
        "        IPCSync7 |= (val & 0x4F00);\n"
        "        if ((val & 0x2000) && (IPCSync9 & 0x4000))\n"
        "        {\n"
        "            SetIRQ(0, IRQ_IPCSync);\n"
        "        }\n"
        "        return;\n",
        "        IPCSync7 |= (val & 0x4F00);\n"
        "        if ((val & 0x2000) && (IPCSync9 & 0x4000))\n"
        "        {\n"
        "            SetIRQ(0, IRQ_IPCSync);\n"
        "        }\n"
        "        IpcTrace(\"arm7\", 'w', addr, val, IPCSync7, ARM7.R[15]);\n"
        "        return;\n",
    ),
    (
        "        IPCFIFOCnt9 = (val & 0x8404) | (IPCFIFOCnt9 & 0x4000);\n"
        "        return;\n",
        "        IPCFIFOCnt9 = (val & 0x8404) | (IPCFIFOCnt9 & 0x4000);\n"
        "        {\n"
        "            g_ipcTraceSuppress = true;\n"
        "            const u32 post9 = ARM9IORead16(0x04000184u);\n"
        "            g_ipcTraceSuppress = false;\n"
        "            IpcTrace(\"arm9\", 'w', addr, val, post9, ARM9.R[15]);\n"
        "        }\n"
        "        return;\n",
    ),
    (
        "        IPCFIFOCnt7 = (val & 0x8404) | (IPCFIFOCnt7 & 0x4000);\n"
        "        return;\n",
        "        IPCFIFOCnt7 = (val & 0x8404) | (IPCFIFOCnt7 & 0x4000);\n"
        "        {\n"
        "            g_ipcTraceSuppress = true;\n"
        "            const u32 post7 = ARM7IORead16(0x04000184u);\n"
        "            g_ipcTraceSuppress = false;\n"
        "            IpcTrace(\"arm7\", 'w', addr, val, post7, ARM7.R[15]);\n"
        "        }\n"
        "        return;\n",
    ),
]


def main() -> int:
    check = "--check" in sys.argv
    if not SOURCE.is_file():
        print(f"refused: melonds-source-missing ({SOURCE})", file=sys.stderr)
        return 2
    text = SOURCE.read_text(encoding="utf-8", errors="surrogateescape")
    if MARKER in text:
        print("trace: already applied")
        return 0
    for anchor, replacement in EDITS:
        count = text.count(anchor)
        if count < 1 or count > 2:
            print(f"refused: anchor hits={count} for {anchor.splitlines()[0]!r}",
                  file=sys.stderr)
            return 1
        # A hit count of two means the same case also exists in the 32-bit
        # reader, which logs the same access; tracing both is correct.
        text = text.replace(anchor, replacement)
    if "#include <cstdio>" not in text:
        text = text.replace('#include "GBACart.h"',
                            "#include <cstdio>\n#include <cstdlib>\n"
                            '#include "GBACart.h"', 1)
    if check:
        print("trace: anchors found, would apply")
        return 0
    SOURCE.write_text(text, encoding="utf-8", errors="surrogateescape")
    print("trace: applied to", SOURCE)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
