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
3. Optional but useful: a photo of the top screen.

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

## About QR codes — the honest answer

A QR code on a 3DS can only do one thing: give the **FBI** app a web address to
download and install a `.cia` file. It **cannot** install homebrew on an
unmodded console, it cannot install a compiler, and it needs the file to
already be hosted online.

This test build is a `.3dsx` file that the Homebrew Launcher runs from the SD
card, so there is nothing for a QR code to point at yet. Copying the file takes
about a minute and needs no internet or account.

A QR install becomes possible later if all three of these are true:

1. your console already has FBI (part of the standard homebrew setup);
2. we build a `.cia` version of this app, which needs two extra packaging
   tools that are not in our toolchain image yet;
3. the `.cia` is hosted at a public link — normally a GitHub *release* on a
   repository you create and authorise.

If you want that, say so. I can prepare the `.cia` build and a page with the QR
code once you have created the repository; I will not publish anything under
your name without your explicit go-ahead, and no game data ever goes into it.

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
