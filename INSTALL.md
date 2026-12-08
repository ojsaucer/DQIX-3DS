# Install the test app (no coding needed)

This puts a **20-second test app** on your 3DS. It is not the game yet. It
checks that the console, both screens, the clock and the SD card work with our
code, then writes a small text report that you send back.

Nothing is installed permanently. Deleting one file removes it. It does not
read the game, does not need a ROM, and does not touch your saves.

## What you need

- A 3DS or 2DS that **already runs homebrew** (see step 0).
- Its SD card, and a computer with an SD card reader.
- One file: [dqix3ds.3dsx](dist/dqix3ds.3dsx) (169 KB). If you prefer a zip:
  [dqix3ds-m1.zip](dist/dqix3ds-m1.zip).

## Step 0 — Is your console already set up for homebrew?

1. Turn the console **fully off** (hold POWER, choose Power Off).
2. Hold **SELECT** and turn it on.
3. If a black screen with white/yellow text appears (Luma3DS settings), you are
   set up. Turn it off and continue.
4. If the normal Home Menu appears, the console is **not** set up. Installing
   homebrew is a separate, riskier job that cannot be done from this chat or
   with a QR code; see <https://3ds.hacks.guide> and come back when it is done.

If you are set up but cannot find the Homebrew Launcher: on the Home Menu press
**L + Down + Select** (Rosalina menu) → **Homebrew Launcher**.

## Step 1 — Copy the file to the SD card

1. Power off, take the SD card out, put it in your computer.
2. Open the card and look for a folder named `3ds`. If it is not there, create
   it.
3. Copy `dqix3ds.3dsx` **into** that folder. The result should be:

   ```
   <SD card>/3ds/dqix3ds.3dsx
   ```

   On Windows that might be `D:\3ds\dqix3ds.3dsx`.
4. Eject the card safely and put it back in the console.

Two things that trip people up:

- Windows may hide file extensions, so the file can look like `dqix3ds` even
  though it is correct. Do **not** rename it to `.txt` or add anything.
- On a **New 3DS / New 2DS XL** the microSD card is behind the back plate and
  needs a small screwdriver. Instead, you can use **System Settings → Data
  Management → microSD Management** to copy the file over Wi-Fi from a Windows
  PC (it shows up like a shared folder).

## Step 2 — Run it

1. Turn the console on and open the **Homebrew Launcher**.
2. Find **DQIX-3DS** in the list and press **A**.
3. The app runs for about 20 seconds and then returns to the launcher.

What you should see:

- **Top screen:** a few lines of text: title, model, region, memory, measured
  clock, audio status, and then a short benchmark summary.
- **Bottom screen:** an upright 4:3 test pattern with a progress bar moving
  across it, and a crosshair that follows your stylus.

You can press **START** to stop early; a report is still written.

## Step 3 — Send me the result

1. Power off, put the SD card back in your computer.
2. Open `3ds/dqix3ds/dqix3ds-report.json` in Notepad (Windows) or TextEdit
   (Mac) and paste the text here, **or** attach the file to the chat.
3. Send `3ds/dqix3ds/dqix3ds-trace.json` too: the current build writes it,
   and the two files together are what the differential gate compares.
4. Optional but useful: a photo of the top screen.

That file is the whole point of this build. It tells us the console's real
clock rate, memory, model and whether the screen and audio paths behaved.

## If something goes wrong

- **Black screen or stuck:** hold POWER for about 10 seconds to force it off.
  Tell me what you saw and whether the bottom screen ever appeared. A first
  build failing is useful information, not a mistake on your part.
- **App not in the Homebrew Launcher list:** check the folder is exactly
  `3ds` at the top of the card, and the file is exactly `dqix3ds.3dsx`.
- **No report file:** the app could not write to the card (full, locked, or
  missing). Tell me and we will adjust.
- **Audio says "unavailable":** that is expected on some consoles; it is
  reported, not an error.

## M2 smoke build — withdrawn

The smoke build ran one recompiled Dragon Quest IX ARM9 function on the
console. It was linked with `SMOKE_BANK`, so it carries recompiled code
generated from the owner's dump; it is **withdrawn from distribution**
(CTR-167, compliance audit 2026-12-08) and is not offered here. Build it
yourself with `make SMOKE_BANK=<emitted bank dir>` if you own the image — the
steps below stay as the record of how that was done, with the binaries local
only.

### Route A — Homebrew Launcher (`.3dsx`)

1. Copy `dqix3ds-smoke.3dsx` into `<SD card>/3ds/`.
2. Launch **dqix3ds-smoke** from the Homebrew Launcher.

### Route B — FBI (`.cia`, appears on the Home Menu)

1. Copy `dist/dqix3ds-smoke.cia` to the SD card, for example into
   `<SD card>/cias/` (create the folder if it is not there).
2. Open **FBI** → **SD** → that folder → `dqix3ds-smoke.cia` → **Install** →
   confirm. It is unsigned homebrew; Luma3DS with signature patches (the
   default) installs it.
3. Launch **DQIX-3DS** from the Home Menu.
4. The smoke CIA uses the **same title ID** as the M1 test app, so it replaces
   that Home Menu entry rather than adding a second one. Installing
   `dist/dqix3ds.cia` the same way puts M1 back.

### Route C — FBI over QR (needs the install page)

A QR code only encodes a URL, so the console must be able to reach it while
FBI fetches the file.

1. Open <https://dqix-3ds-test-install-80nx6c-preview.freebuff.site> on your
   computer, or scan [dist/qr-smoke.png](dist/qr-smoke.png) from the screen.
2. FBI → **Remote Install** → **Scan QR Code** → scan the code on that page.
3. Confirm the install, then launch **DQIX-3DS** from the Home Menu.

The page and QR are a public preview: anyone with the link can download the
package, and it is served byte-identically to `dist/dqix3ds-smoke.cia`.
Nothing there is game data — it is this test app.

**Network note (2026-12-03):** the page is deployed and published, but a
Comcast/xFi SafeBrowse filter on this network redirects `*.freebuff.site` to
`www.safebrowse.io/warn.html`, so HTTPS fails here. Open the page on a phone
using cellular data, allow the domain in the router's filtering, or use Route
A/B above, which need no network.

### What to look for

On the top screen, one line starts with `smoke`:

- `smoke returned entry=0x0208D9E8 ...` is the expected result.
- `smoke fault-bus`, `smoke fault-dispatch` or `smoke not-built` is also useful
  information — send it anyway, do not retry.

Then send back `dqix3ds-report.json` as usual. It now has a `smoke` object with
the registers and a memory hash: that object is the evidence, and I compare it
with the value the same code produced on this PC.

## Install by QR (CIA) — ready

FBI can install an app from a QR code. That package now exists:

- M1 QR image: [dist/qr-install.png](dist/qr-install.png)
- Install page: <https://dqix-3ds-test-install-80nx6c-preview.freebuff.site>
  — its QR now installs the **M2 smoke** build; the M1 package is the
  `dqix3ds.cia` link on that page
- Direct M1 file: <https://dqix-3ds-test-install-80nx6c-preview.freebuff.site/dqix3ds.cia>

### Current packages (2026-12-05)

Both files were linked and packaged on this PC from the current source, which
now maps the stylus through the measured panel inset (raw 005..314 x
005..234 onto the DS grid) and writes a trace document beside the report.
The CIA is the exact package the console installed on 2026-12-05.

| File | Size | SHA-256 |
|---|---|---|
| `dist/dqix3ds.cia` | 161,216 B | `5e95f7f2617fcdc510a6721330e8b243dc529c89e9c0a06724ed36d460b615fa` |
| `dist/dqix3ds.3dsx` | 189,400 B | `f5e9dd4f5be6b4620d864362a7fde921aff58a2f8d9f6f15e23cf97c00cb6334` |

`dist/qr-install.png` is a QR v5/ECC-M image of
`https://dqix-3ds-test-install-80nx6c-preview.freebuff.site/dqix3ds.cia`
(70 characters). Scan it in FBI → **Remote Install** → **Scan QR Code**.

To rebuild it yourself (devkitARM 16.1.0 + libctru in `C:\devkitPro`, makerom
from `scripts/fetch_makerom.sh` under `~/tools/makerom`):

```sh
scripts/build_cia.sh
```

That one script builds `dqix3ds.elf`/`dqix3ds.3dsx` if they are missing,
writes `dist/dqix3ds.cia`, refreshes `dist/SHA256SUMS`, regenerates
`dist/qr-install.png` and copies the packages and the QR into `site/public/`.
`INSTALL_URL=https://…` overrides the base URL if the install page moves.

Both plain `make` and the script work from a plain Git Bash window: when
`DEVKITARM` is not exported they find devkitPro the same way (its own
`3ds_rules`, then `C:/devkitPro`), and the tools' temporaries stay inside
`build/ctr/tmp`. Both packages are byte-identical from run to run: makerom picks a random
content ID and title key unless told otherwise, so the script builds an NCCH
then a CIA with a fixed content ID (`0`) and a fixed **test** title key,
zeroes only the volatile signature/identity fields with
`scripts/normalize_cia.py`, and refuses to publish unless two builds a second
apart normalize to the same bytes. A rebuild therefore reproduces the CIA
SHA-256 above; the test key means the contents are unencrypted, which the
console installs.

Steps (reinstalling over an older build is fine; the title ID is unchanged):

1. Open **FBI** → **Remote Install** → **Scan QR Code**.
2. Scan the QR code shown in the chat (or open the install page on your
   computer and scan the code there).
3. Confirm the install, then launch **DQIX-3DS** from the Home Menu.

Requirements and caveats:

- FBI must already be installed; this does not mod the console and cannot
  install anything on a stock 3DS.
- The CIA is unsigned homebrew. It installs on Luma3DS with signature patches
  (the default). If FBI reports an invalid signature, use the `.3dsx` route
  above instead — it is the same app.
- This is a public preview server, reachable by anyone with the link. Ask and
  it will be taken down.
- No banner is embedded, so the Home Menu entry is plainer than a retail
  title. The app, icon and name are unaffected.
- It installs the same M1 test, not the game. The report still lands in
  `sd:/3ds/dqix3ds/`.
- Nothing needs to stay installed: uninstalling removes it completely, and the
  `.3dsx` route leaves no trace at all.

## For the curious: what the test app does

- Reads the console model, region, memory layout and measures the real system
  tick rate (the clock is not hard-coded, because Old and New models differ).
- Draws an RGB565 test pattern on the bottom screen through the native 3DS
  display path and presents 600 frames paced by VBlank.
- Tracks frame times, missed deadlines, simulation steps and audio underruns.
- Writes `/3ds/dqix3ds/dqix3ds-report.json`, keeping the previous run as
  `dqix3ds-report.prev.json`.

It does **not** contain or read any Dragon Quest data. That starts at M2, which
needs a dump of your own cartridge.
