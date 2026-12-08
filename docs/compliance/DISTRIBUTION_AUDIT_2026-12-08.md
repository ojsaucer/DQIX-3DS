# Distribution compliance audit — 2026-12-08

Scope: what this repository **publishes** — working tree, git history and the
hosted install page — measured against the contract in `AGENTS.md`: never
commit or upload ROMs, extracted assets, generated game-derived code,
proprietary SDK material, saves or firmware, with the owner's dump staying
local. `origin` (`https://github.com/ojsaucer/DQIX-3DS.git`) is **public**
(OA-021), so a tracked or deployed byte is a published byte.

Method: read-only inspection at `HEAD = origin/main = 2ff0523` (355 tracked
files). No file was deleted, untracked or modified, no history was rewritten,
and nothing was deployed or unpublished. Every claim below names the command
that produced it. The one limitation is stated in its own section: this
workstation's network filters HTTP through `safebrowse.io`, so the *contents*
of the live site could not be fetched from here; its publication state came
from the hosting API instead.

## Findings

| # | Finding | Severity | Remediation owner |
| --- | --- | --- | --- |
| F1 | The public preview site is **published** and its asset directory holds the smoke (ROM-derived) package | **High** | Owner (unpublish), then coordinator (rebuild page) |
| F2 | Both smoke packages remain in the **git history** of the public repository | **High** | Owner only (history rewrite, OA-024) |
| F3 | `dist/SHA256SUMS` re-lists the withdrawn packages on every build | Medium | Coordinator |
| F4 | Tracked docs and a tracked QR still route users to the withdrawn build | Medium | Coordinator |
| F5 | `AGENT_QUEUE.md` states the smoke packages are tracked; at `HEAD` they are not | Low | Coordinator |
| F6 | `dist/dqix3ds-source.zip` is tracked although `dist/*.zip` is ignored, and is stale | Low | Coordinator |
| F7 | `docs/re/ROM_INVENTORY.md` publishes the owner dump's SHA-1 and structural counts, no contents | Info | Owner's existing decision |

### F1 — the live preview serves the smoke package (High)

The hosting API reports the environment as published:

```
site  "DQIX-3DS test install"  3f6c1d2a-9b47-4c8e-a1d5-7e2b90c4f613
env   preview   published: true
      deployed_at   2026-12-05T06:12:40.328Z
      unpublished_at null
      url           https://dqix-3ds-test-install-80nx6c-preview.freebuff.site
env   production  published: false
```

That deployment serves `site/public/` as static assets
(`site/freebuff.deploy.json`: `"assetsDirectory": "./public"`), and the local
directory that deployment was built from contains the withdrawn package:

```
$ ls -l site/public/
  dqix3ds-smoke.cia   177088      dqix3ds.cia       200128
  dqix3ds-smoke.3dsx  216912      dqix3ds.3dsx      246276
  index.html   qr-install.png   qr-smoke.png   update.json
```

The page itself is a smoke-test install page and links that file
(`site/public/index.html`, tracked):

```
<title>DQIX-3DS — M2 smoke test install</title>
<img class="qr" src="qr-smoke.png" alt="QR code for dqix3ds-smoke.cia">
<a href="dqix3ds-smoke.cia">this package</a>
```

`INSTALL.md` (tracked) states the same in plain words: "The page and QR are a
public preview: anyone with the link can download the package, and it is served
byte-identically to `dist/dqix3ds-smoke.cia`."

Per the project's own audit (CTR-167), that package "was linked through
`SMOKE_BANK`, so it embed[s] recompiled ARM9 code generated from the owner's
ROM". CTR-167 removed it from the git index on 2026-12-07, but the deployment
predates that (2026-12-05) and was never withdrawn, so withdrawing it from git
did not withdraw it from the internet. This is the material finding of the
audit: a public URL currently distributes generated game-derived code.

Remediation (owner, because it is a hosting action):

1. Unpublish the preview environment (Sites panel → Unpublish, or
   `sites_set_published` with `environment: preview`, `published: false` for
   site `3f6c1d2a-9b47-4c8e-a1d5-7e2b90c4f613`). Unpublishing stops serving
   and keeps the deployment, data and URL.
2. Delete `site/public/dqix3ds-smoke.cia`, `site/public/dqix3ds-smoke.3dsx`
   and `site/public/qr-smoke.png`; rewrite `site/public/index.html` to offer
   `dqix3ds.cia` only; regenerate `site/public/qr-install.png`.
3. Redeploy only after the page and directory no longer name the smoke build,
   then publish again if the install page is still wanted.

### F2 — the smoke packages are in the public history (High)

Current tree is clean, history is not:

```
$ git log --all --diff-filter=A --name-only --pretty=format: | sort -u | grep -i smoke
dist/dqix3ds-smoke.3dsx
dist/dqix3ds-smoke.cia
...
$ git log --all --oneline --diff-filter=A -- dist/dqix3ds-smoke.cia dist/dqix3ds-smoke.3dsx
af5962e Make a fresh clone restore to a passing host suite
$ git ls-tree -r af5962e -- dist/dqix3ds-smoke.cia dist/dqix3ds-smoke.3dsx
ed045b3a296c080d77893f6470faa8ec1b31f206  dist/dqix3ds-smoke.3dsx   (216,912 B)
09691255ed630b718338856c0fa96eae2cb2c994  dist/dqix3ds-smoke.cia    (177,088 B)
$ git merge-base --is-ancestor af5962e origin/main && echo published
published
```

`af5962e` is an ancestor of the public `origin/main`, so a clone of the public
repository can extract both blobs, and they are byte-identically the withdrawn
packages:

```
$ git cat-file blob ed045b3a… | sha256sum   → adfbb313…b5365   (= dist/dqix3ds-smoke.3dsx)
$ git cat-file blob 09691255… | sha256sum   → d509fb1c…f4572   (= dist/dqix3ds-smoke.cia)
```

Those are the same two hashes CTR-167 recorded when it withdrew them. CTR-167
already noted this and raised it as OA-024; this audit confirms it is still open
and quantifies it.

Remediation (owner only — it rewrites published history): rewrite the two
paths out and force-push, e.g.

```bash
git filter-repo --invert-paths \
  --path dist/dqix3ds-smoke.cia --path dist/dqix3ds-smoke.3dsx
git push --force-with-lease origin main
```

Caveat to state plainly: this does not reach forks, clones or caches that
already fetched those commits, and it breaks every existing clone. If the owner
prefers not to rewrite, the residual copies stay public indefinitely.

### F3 — `dist/SHA256SUMS` re-advertises the withdrawn packages (Medium)

```
$ cat dist/SHA256SUMS
adfbb313…b5365 *dqix3ds-smoke.3dsx
b3d49f6e…8e16c *dqix3ds.3dsx
d509fb1c…f4572 *dqix3ds-smoke.cia
8fd03063…87fbd *dqix3ds.cia
```

Two of the four rows are the withdrawn packages, in a **tracked** file. Cause:

```
scripts/build_cia.sh:151  refresh_sums() {
scripts/build_cia.sh:153      # Globbed, not listed: whatever package is in dist/ gets a hash.
scripts/build_cia.sh:155          sha256sum *.3dsx *.cia > SHA256SUMS
```

so any smoke package present on disk re-enters the manifest on the next build.
That contradicts CTR-167's own record ("`dist/SHA256SUMS` now lists only the two
distributed products") and puts the hashes of game-derived binaries back in the
public tree every time the package is built.

Remediation (coordinator): list the distributed products explicitly instead of
globbing, e.g. `sha256sum dqix3ds.3dsx dqix3ds.cia > SHA256SUMS`, regenerate,
and keep `records-artifacts` PASS.

### F4 — tracked docs and a QR still point at the withdrawn build (Medium)

```
INSTALL.md:101  Copy `dqix3ds-smoke.3dsx` into `<SD card>/3ds/`.
INSTALL.md:106  Copy `dist/dqix3ds-smoke.cia` to the SD card
INSTALL.md:127  served byte-identically to `dist/dqix3ds-smoke.cia`
dist/qr-smoke.png        (tracked, 541 B — a QR whose payload is that URL)
site/public/index.html   (tracked, links dqix3ds-smoke.cia)
```

The instructions are the publication vector for F1 and the reason a user can
reproduce it. Remediation: reduce `INSTALL.md` to the clean package
(`dqix3ds.cia` / `dqix3ds.3dsx`), mark the smoke routes as withdrawn history,
stop tracking `dist/qr-smoke.png` (`git rm --cached`), and fix the page as in F1.

### F5 — a record claims the smoke packages are tracked (Low)

`AGENT_QUEUE.md:43` (M2-209) states "The smoke packages and the linked
`dqix3ds.elf` are tracked". At `HEAD` only the ELF and the clean packages are:

```
$ git ls-files dist/ | grep -i smoke     # no output
```

The record is stale and, if left, contradicts CTR-167. Remediation: correct the
sentence to say the smoke packages are local-only and present in history.

### F6 — the source zip is tracked and stale (Low)

```
$ git ls-files --error-unmatch dist/dqix3ds-source.zip   → tracked
$ git cat-file -s <blob>                                  → 162,383 B
```

Its 93 entries are source, docs and scripts only — no game data, so it is not a
contract violation. It is stale (an M1-era snapshot), missing files that exist
today: `src/core/game_runtime.c`, `src/ctr/spr_view.c`, `src/core/tex_upload.c`,
`include/dqix3ds/tex_upload.h`, `src/core/guest_interp.c`. `.gitignore:54` says
`dist/*.zip`, and the rule does cover this file — `git check-ignore -v
--no-index dist/dqix3ds-source.zip` → `.gitignore:54:dist/*.zip` — so it was
tracked before that rule existed (ignore rules never untrack). Remediation:
either regenerate it with `scripts/make_source_zip.sh` when it is meant to be
shipped, or `git rm --cached dist/dqix3ds-source.zip` and let the ignore rule
hold.

### F7 — ROM inventory is metadata only (Info)

`docs/re/ROM_INVENTORY.md` publishes the USA dump's SHA-1, a structural
fingerprint, file counts, directory sizes and overlay bounds — no file
contents, no path listing beyond directory names. This does not breach the
contract as written (no ROM bytes, no extracted assets) and the document says
the owner chose to share exactly that text. Listed only so the decision is
visible; no action recommended.

## Checks that came back clean

- **No ROM, save, firmware or extracted asset is tracked, and none ever was.**
  `git log --all --diff-filter=A --name-only | sort -u | grep -Ei
  '\.(nds|sav|firm|dsv|spr|dqx3|smdh|t3x)$'` returns nothing;
  `git log --all --diff-filter=A --name-only | grep -Ec
  '^(build|references|roms|savs|\.tools|testdata)/'` returns `0`. Those five
  directories exist locally and are untracked, which is the intended state.
- **The three tracked binaries are clean builds.** `git ls-files` shows
  `dqix3ds.elf`, `dist/dqix3ds.3dsx`, `dist/dqix3ds.cia` only. The Makefile adds
  the generated bank only when `SMOKE_BANK`/`BANK` is set (`Makefile:42-76`,
  `SOURCES += src/m2`, `EXTRA_SOURCES = $(SMOKE_BANK)`), and the tracked ELF
  contains no bank marker: `grep -ac 'dq_smoke_bank_run' dqix3ds.elf` → `0`,
  `grep -ac 'arm9_block' dqix3ds.elf` → `0`. Their hashes match
  `dist/SHA256SUMS` rows `b3d49f6e…` (3dsx) and `8fd03063…` (cia), i.e. the
  default build.
- **Fixtures are synthetic.** `tests/fixtures/` tracks only
  `gen_fixtures.py`, whose fixtures are built in code from synthetic words and
  a fake ROM header; the only binary fixture,
  `tools/tests/fixtures/vfp_operand_fixture.bin`, is 624 B with its own `.s`
  source and `objdump` beside it. Generated fixtures live in
  `build/host/fixtures/` (ignored).
- **CI takes no game input.** `.github/workflows/ci.yml` has no ROM, save or
  asset reference and states that game-derived builds are intentionally absent.
  (Its jobs are separately blocked by an account billing lock, OA-003.)
- **The site's mutable files are untracked by design.** `git ls-files site`
  lists `freebuff.deploy.json`, `index.js`, `public/index.html` and nothing
  else; `dist/update.json` and `site/public/update.json` are untracked, and the
  site's `.cia`/`.3dsx` copies are ignored by `.gitignore`.
- **The 20 largest blobs in the entire history are build outputs and records**:
  six `dqix3ds.elf` copies (largest 2,187,868 B) and fourteen `TASKS.md`
  revisions (largest 346,333 B, smallest of the twenty 308,111 B). No ROM, save,
  firmware or extracted asset appears among them at any size.

## Order of remediation

1. **F1 today** — unpublish the preview. It is live, public, and the only
   finding that is actively serving game-derived code right now.
2. **F4 next** — stop the docs, page and QR pointing at the withdrawn build, so
   a republish cannot recreate F1.
3. **F3 with the next build** — one-line change in `scripts/build_cia.sh`.
4. **F5, F6** — records and a tracked stale zip; cheap, do them with F3.
5. **F2 — owner decision.** History rewrite is disruptive and partial
   (forks and clones keep copies); schedule it deliberately or accept the
   residual exposure and say so in the record.

## Limits of this audit

- The live site's **contents** were not verified: this host's network redirects
  its requests to `safebrowse.io/warn.html` (observed for both `/` and
  `/dqix3ds-smoke.cia`), so publication was established from the hosting API
  (`published: true`, no `unpublished_at`) plus the deploy manifest and the
  local asset directory, not from a successful download of the file.
- Reachability of the history blobs was proven from the object database and the
  ancestor check, not by cloning the public repo fresh from this host.
- Nothing here is legal advice; it measures the repository and deployment
  against the project's own written contract.

## Action taken (2026-12-08, after this audit)

| Finding | Action | Result |
| --- | --- | --- |
| F1 | Preview unpublished through the hosting API (`unpublish`, `published: false`) | `unpublished_at 2026-12-08T04:03:44.901Z`; code, data and URL retained, republish is one call |
| F1 | The three ROM-derived assets deleted from `site/public/` (`dqix3ds-smoke.cia`, `dqix3ds-smoke.3dsx`, `qr-smoke.png`) | a future deploy of that directory can no longer upload them |
| F3 | `scripts/build_cia.sh` `refresh_sums` skips `*-smoke.*`; `dist/SHA256SUMS` regenerated to the two shipping rows | the withdrawn packages are no longer advertised |
| F4 | `site/public/index.html` retargeted to `dqix3ds.cia`/`qr-install.png`; `INSTALL.md` smoke section marked withdrawn | no tracked instruction points at a withdrawn package |
| F2 | Not actionable by the coordinator: rewriting published history needs the owner (OA-024) | the smoke blobs remain in `origin` history |
| F5, F6 | Deferred | `AGENT_QUEUE.md` wording and the stale `dist/dqix3ds-source.zip` |

The preview was unpublished rather than left up: the standing contract forbids
distributing game-derived bytes, and this environment served them to anyone
with the link. Nothing was deleted on the host; the deployment is intact.
