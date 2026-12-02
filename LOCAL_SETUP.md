# Run everything on your own PC

This is the local-only path: compile the app, identify your own cartridge dump
and install the result. No cloud service is involved, and the ROM never leaves
your computer.

Two things still use the internet, both optional after setup:

1. the one-time devkitPro toolchain download;
2. the optional QR install page (skip it — install from the SD card instead).

Nothing else needs a network connection.

## 1. Install devkitPro (one time)

1. Download the Windows installer from
   <https://devkitpro.org/wiki/Getting_Started>.
2. Let it install to the default `C:\devkitPro`.
3. In the installer's package list, make sure **3DS development** is selected
   (`devkitARM` + `3ds-dev`). That includes `make`, `smdhtool`, and the 3DS
   libraries.

macOS/Linux: install the same devkitPro package set; the commands below are
identical.

## 2. Get this project

Either clone the repository:

```sh
git clone https://github.com/ojsaucer/DQ9-Modern-3DS.git C:/dqix3ds
```

or download [dqix3ds-source.zip](dist/dqix3ds-source.zip) and extract it to
`C:\dqix3ds`. Both give the same tree.

Keep your ROM **outside** this folder. The build does not read it.

## 3. Build with the official toolchain

### Windows (verified path)

The recursive devkitARM make expects to run inside devkitPro's MSYS shell, not
the Git Bash shell used for the Python tools. From **Git Bash**, enter that
shell with the project path and build:

```sh
"/c/devkitPro/msys2/usr/bin/bash.exe" -lc '
  cd /c/path/to/DQ9-Modern-3DS-main &&
  export DEVKITPRO=/opt/devkitpro &&
  export DEVKITARM=/opt/devkitpro/devkitARM &&
  make clean &&
  make -j2
'
```

Or open **MSYS2 MSYS** from the Start menu and run the same three lines:

```sh
cd /c/path/to/DQ9-Modern-3DS-main
export DEVKITPRO=/opt/devkitpro
export DEVKITARM=/opt/devkitpro/devkitARM
make clean && make -j2
```

A successful build writes `dqix3ds.elf`, `dqix3ds.3dsx` and `dqix3ds.smdh` in
the project folder. The last lines should include `linking dqix3ds.elf` and
`built ... dqix3ds.3dsx`. The map is `build/ctr/dqix3ds.map`.

Check the important attributes and the local ARMv6K barrier:

```sh
/c/devkitPro/devkitARM/bin/arm-none-eabi-readelf -A dqix3ds.elf |
  grep -E 'Tag_CPU_arch|Tag_THUMB|Tag_FP_arch|Tag_ABI_VFP'
```

Expected:

```text
Tag_CPU_arch: v6K
Tag_THUMB_ISA_use: Thumb-1
Tag_FP_arch: VFPv2
Tag_ABI_VFP_args: VFP registers
```

The current Makefile supplies `__sync_synchronize_dmb` locally, so the v7-tagged
libgcc member must not appear. Check with:

```sh
if grep -q '_sync_dmb.o' build/ctr/dqix3ds.map; then
  echo 'unexpected: v7 libgcc _sync_dmb.o was linked'
else
  echo 'no _sync_dmb.o; local barrier is in use'
fi
```

### Windows ELF audit (run outside the devkitPro shell)

The devkitPro MSYS shell has no Python in this local setup. Run the audit from
**Git Bash** (or any shell with the MSYS2 Python), using the absolute Python
path so it still works when `python` is not on `PATH`:

```sh
cd /c/path/to/DQ9-Modern-3DS-main
PYTHON=/c/msys64/ucrt64/bin/python.exe \
  bash scripts/check_elf_audit.sh dqix3ds.elf
```

Expected: the compiled VFP fixture is rejected with exactly two operand
findings, then `linked ELF passed` appears. The linked ELF must report
`v6K`/`Thumb-1` and zero instruction findings.

### macOS/Linux

Install devkitPro plus the 3DS package set, then from the project folder:

```sh
make clean && make -j2
```

If `make` is missing: `pacman -S make`. If `arm-none-eabi-gcc` is missing, the
3DS package was not installed; rerun the devkitPro installer.

**Known local caveat:** running `make` directly from Git Bash can fail with
`Please set DEVKITARM` or resolve the wrong recursive make. Set `DEVKITARM` and
run `make` inside the devkitPro MSYS shell as shown above; do not treat an
export in Git Bash as sufficient.

## 4. Optional: host tests (no 3DS needed)

```sh
make -f Makefile.host check
```

This needs a normal computer C compiler (`pacman -S gcc` in MSYS2) and Python 3.
It runs 192k assertions plus the Python tooling tests.

## 5. Identify your dump (local, no network)

In **PowerShell** or **cmd** (not the devkitPro shell), from the project folder:

```powershell
python tools\dqixrom.py "C:\path\to\yourdump.nds"
```

If `python` is not found, install Python from <https://www.python.org/downloads/>
and tick "Add python.exe to PATH". The script uses only the standard library.

The output is header metadata plus a SHA-1 — safe to send in chat. Do **not**
send the `.nds` itself.

## 5b. Inventory the game files (local, metadata only)

```powershell
python tools\dqixfs.py "C:\path\to\yourdump.nds" --summary
```

This reads the file-name and file-allocation tables plus the overlay table and
prints counts, directory sizes, overlay totals and a structural fingerprint.
It does not read or write any file contents, so the summary is safe to paste.
`--list` prints every path (keep that local) and `--json` writes the full
inventory locally if you want to inspect it.

## 5c. Probe a data folder (metadata only)

After extracting a slice, for example `data/scenario`:

```powershell
python tools\dqixprobe.py --dir "C:\Users\johnn\dqix-extract\data\scenario"
```

It prints counts, size ranges, alignment, 4-byte magics and header-field
classes. No file contents are shown, so that report is safe to paste. You can
skip the extraction and point it at the ROM instead:

```powershell
python tools\dqixprobe.py --rom "C:\path\to\yourdump.nds" --only data/scenario
```

## 5d. Inspect the scenario archives (metadata only)

```powershell
python tools\dqixgpc.py --rom "C:\path\to\yourdump.nds" --only data/scenario --summary
```

This reads the 791 GPC2 archives inside `data/scenario` and prints entry counts,
sizes, compression methods and stored/expanded totals. No entry contents are
shown. `--list` prints entry names and stays on your machine.

To decode every entry and check it expands to its declared length (takes a
minute or two), add `--verify`. To write the decoded entries locally with a
hash manifest, then probe what formats they contain:

```powershell
python tools\dqixgpc.py --rom "C:\path\to\yourdump.nds" --only data/scenario --extract "C:\Users\johnn\dqix-gp2"
python tools\dqixprobe.py --dir "C:\Users\johnn\dqix-gp2"
```

## 5e. Inspect the NARC archives and the SB2 files (metadata only)

```powershell
python tools\dqixnarc.py --rom "C:\path\to\yourdump.nds" --only data/scenario
python tools\dqixprobe.py --rom "C:\path\to\yourdump.nds" --only data/scenario --ext stb
```

The first reports entry counts, sizes and name coverage for the 76 NARCs. The
second reports the structure of the 33 `SB2` files, whose format is not yet
documented; no contents are printed.

## 5f. Read the string tables (metadata only)

```powershell
python tools\dqixnat.py --dir "C:\Users\johnn\dqix-gp2"
```

This scans the 115 `.nat` files and prints entry counts, string-length ranges,
empty strings and index ranges — never the text itself. The other 43,395 decoded
files are script bytecode, read by `tools/dqixscript.py` (see 5g).

## 5g. Read the script bytecode (metadata only)

```powershell
python tools\dqixscript.py --dir "C:\Users\johnn\dqix-gp2"
```

This walks the 43,395 scripts and prints instruction counts, the common
opcodes, parameter types and how many strings they reference — never the text.

## 5h. Extract the script strings (game text, keep it outside the project)

```powershell
python tools\dqixscript.py --dir "C:\Users\johnn\dqix-gp2" --strings "C:\Users\johnn\dqix-strings"
```

Writes one JSON per script holding each referenced string as hex bytes, plus
`manifest.json` with SHA-256 hashes and counts. The terminal summary prints
counts and lengths only. The output **is game text**, so keep it outside this
folder — the tool refuses to write inside the project. No text encoding is
assumed (95 strings are not UTF-8 and look like Shift-JIS), so bytes stay hex.
Expect roughly 247 MB for the full dump.

## 6. Install without the internet

**Homebrew Launcher (simplest):** copy `dqix3ds.3dsx` to `sd:/3ds/`, launch it
from the Homebrew Launcher. Nothing is installed permanently.

**CIA via FBI (appears on the Home Menu):**

```sh
sh scripts/fetch_makerom.sh     # one-time download, picks your OS build
sh scripts/build_cia.sh         # -> dist/dqix3ds.cia
```

Copy `dist/dqix3ds.cia` to the SD card, then in FBI choose **SD → the .cia →
Install**. No QR code or server is needed. The package is unsigned homebrew,
which installs on Luma3DS with signature patches (the default).

## Troubleshooting

- **`make` builds nothing / wrong compiler:** check `echo $DEVKITARM` prints
  `/opt/devkitpro/devkitARM` **inside the devkitPro MSYS shell**. A Git Bash
  export may not reach the recursive make.
- **`scripts/check_elf_audit.sh` says `Python 3 not found`:** the devkitPro MSYS
  shell has no Python here; run the audit from Git Bash with
  `PYTHON=/c/msys64/ucrt64/bin/python.exe` as shown in section 3.
- **`smdhtool: command not found`:** the 3DS tools are not installed; rerun the
  devkitPro installer with 3DS support.
- **`makerom not found`:** run `sh scripts/fetch_makerom.sh` first, or set
  `MAKEROM=/path/to/makerom`.
- **Windows path with spaces:** quote it, and prefer a simple folder such as
  `C:\dqix3ds`.
- **Python says no module named …:** not needed; the tool is stdlib-only, so
  this means the wrong file was run.

## What stays cloud-only

The public preview install page and the QR code are conveniences from earlier
testing. They are not required by this guide, and the app can be built,
installed and updated entirely from local files. If you want the page taken
down, ask.
