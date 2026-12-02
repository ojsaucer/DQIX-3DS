# libctru license provenance (CTR-026)

Updated: 2026-12-02. Scope: the libctru runtime linked by this project and the
libctru shipped in the M1 devkitARM image. No game data or third-party code is
included here.

## Result

| Item | Finding |
|---|---|
| Pinned source | `devkitPro/libctru` commit `0347d0da689131a650edee476022ebc64c6cebba` (`0347d0da6891`), dated 2026-11-14 |
| License | Zlib license terms (SPDX identifier `Zlib`); the text is the License section of `README.md` |
| Standalone license file | **None** at the pinned commit. The top-level tree contains `.github/workflows/`, `libctru/`, `.gitignore`, `Changelog.md`, and `README.md`; `/LICENSE` returns HTTP 404. |
| Evidence | `README.md` blob `566686816f457ff3ceafa8c908564753ef5fa20c` (2,727 bytes) at the pinned commit: <https://raw.githubusercontent.com/devkitPro/libctru/0347d0da689131a650edee476022ebc64c6cebba/README.md> |
| Tree confirmation | <https://github.com/devkitPro/libctru/tree/0347d0da689131a650edee476022ebc64c6cebba> |
| Project status | **Accepted for the pinned source.** The image-provided copy has an unresolved version provenance, but no evidence of different license terms. |

The upstream repository has no `LICENSE` file at this commit, so the README is
the license carrier. The zlib terms are not a file-name convention here; the
exact text below is the governing notice.

## Exact upstream notice

Wording is verbatim from the pinned `README.md` License section; whitespace was
normalized for Markdown.

> This software is provided 'as-is', without any express or implied warranty.
> In no event will the authors be held liable for any damages arising from the
> use of this software.
>
> Permission is granted to anyone to use this software for any purpose,
> including commercial applications, and to alter it and redistribute it
> freely, subject to the following restrictions:
>
> 1. The origin of this software must not be misrepresented; you must not claim
>    that you wrote the original software. If you use this software in a
>    product, an acknowledgment in the product documentation would be
>    appreciated but is not required.
> 2. Altered source versions must be plainly marked as such, and must not be
>    misrepresented as being the original software.
> 3. This notice may not be removed or altered from any source distribution.

There is no separate copyright holder line in this README. Do not invent one;
identify the component as libctru from devkitPro and preserve the notice.

## Distribution obligation

Ship the full notice in the distribution's third-party notices or credits. The
strict source-distribution clause is condition 3, but the safe binary-release
practice is to include the entire text and identify libctru as a dependency.
If libctru is ever modified, mark the modified source plainly under condition 2;
this project does not modify it.

The project license is still undecided. This notice is a dependency
attribution, not a choice of license for the repository.

Suggested placement in a future release package:

- `THIRD_PARTY_NOTICES.md` or `LICENSES/libctru.txt` with the exact text above;
- a line in the release/credits documentation naming `libctru` and devkitPro;
- keep the notice with any source archive that contains libctru.

## Image-provided libctru

The M1 build uses libctru from the exported `devkitpro/devkitarm:latest` image,
not the pinned source commit (`TOOLCHAIN.lock`). The local image tree at
`C:/devkitPro/libctru` contains only `include/` and `lib/`; it has no `README.md`,
`LICENSE`, package metadata, or Git history. Observed hashes:

```text
sha256 5e72cd24512b57908545e928cf0a1c1affbb8535f97773d7007be8f10f0e02bc  libctru.a
sha256 8216ad8f6ac2919b99696a1ba420d404efdd6eedb3f03410df080a2603610477  3ds.h
```

No evidence was found that the image copy uses different terms. However, its
exact upstream revision is not established, so the M1 artifact cannot yet claim
license provenance from the pinned commit alone. The practical release step is
to ship the same upstream zlib notice and keep the image digest recorded; a
fully source-pinned build would close the version gap.

## Remaining uncertainty

- The image-provided libctru version/commit is unknown; `TOOLCHAIN.lock` records
  the image digest, not a libctru revision.
- There is no standalone `LICENSE` file upstream; tooling that expects one must
  read the README notice or carry a copied notice explicitly.
- The upstream README carries no copyright line, so attribution should name the
  project rather than assert an unverified copyright holder.

Acceptance for CTR-026: license text, evidence path, shipping obligation and
distribution placement are recorded. The image revision remains a traceability
gap, not a known license conflict.
