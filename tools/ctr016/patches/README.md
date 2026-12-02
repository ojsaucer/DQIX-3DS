# ndsrecomp patches

These patches are applied only to a disposable archive of the ignored
`references/ndsrecomp` checkout. The reference tree stays read-only.

| Patch | Base | SHA-256 | Purpose |
|---|---|---|---|
| `ndsrecomp-60f6652-exact-size-boundaries.patch` | `60f6652e815a5b07e5ba63457ec951e65ffcb75d` | `5d5d46a3ccb8e801bf7167b56f78da592ece000f82865cf81e565d0374a04302` | Honor an authoritative `[[entry_point]].size` through conditional returns and in-body branches. |

The patch is exercised by
[`../check_exact_size_boundary.sh`](../check_exact_size_boundary.sh), which
pins the recompiler and `arm-recomp-core` commits, verifies the patch SHA-256,
and builds in a temp directory. Do not apply it to `references/` in place.

The base checkout's `external/arm-recomp-core` must be at
`90b6c510a7471c9c7146c0e8c8f5d9e6d7b13e57`. The script extracts committed
sources with `git archive`, so ignored build products and local edits cannot
affect the result. If the ignored `recompiler/third_party/toml.hpp` is absent
in a fresh checkout, the gate fetches the pinned toml++ v3.4.0 header and
verifies its SHA-256 before building.
