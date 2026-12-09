# Graphics lab: the one photo test that settles the shader stall

State when this was written: every draw stage works with devkitPro's example
shader (build `e837ec52`, `stage=triangle`, `indexed`, `texture` and `mesh` all
`submitted` with real pixel colours), and the project shader still stalls
(`stage=triangle ... result=stalled probes=20`). Everything else is proven on
hardware: 20-byte stride, two attributes, permutation `0x210`, index buffer,
texture upload, model mesh, clear and display transfer.

## How the lab is configured

`sdmc:/3ds/dqix3ds/lab-cfg.txt`, one directive per line:

| line | effect |
|---|---|
| `shader=model` | use the project shader (`src/ctr/shaders/model.v.pica`) |
| `shader=example` | use devkitPro's example shader (position only) |
| `perm=210` / `perm=10` / `perm=0` / `perm=01` | attribute permutation; `perm=0` uses one attribute and a fixed second input |
| `matrix=single` | use the single-matrix program (`src/gpulab/shaders/single.v.pica`); modelView is folded into the projection on the CPU |

Absent file: `triangle` stage with the project shader and permutation `0x10`.

## Run 1 - config `shader=model` + `perm=0`

This tests the fixed uniform write: the lab now writes **every** uniform the
program reads on every draw, with `uvScale` defaulting to 1.0 and printed.

Look for the line starting `stage=triangle attrs=1`:

- `result=submitted` with `centre=#FF8000` -> the stall was the unwritten
  `uvScale`; the project shader is good and the model path can be re-enabled.
- `result=stalled probes=20` -> the program's uniform block is the problem, not
  the instructions and not the attributes.

## Run 2 - config `shader=model` + `perm=0` + `matrix=single`

Only needed if run 1 stalls. The single-matrix program reads one matrix and
`uvScale`, exactly like the example shader that is proven on hardware, so a
`submitted` here with `centre=#FF8000` means the two-matrix uniform block was the
fault and the model path should use the folded matrix.

## How to read a result without a photo

The lab also appends everything to `sdmc:/3ds/dqix3ds/gpu-lab.txt`. That file
survives a hard reset, so it is enough on its own:

```
stage=triangle attrs=1 stride=20 permutation=0x0 result=submitted probes=1 centre=#FF8000 corner=#101020
```

`result=submitted` means the GPU accepted and released the frame.
`centre=` is the colour actually in the middle pixel, read back from the tiled
colour buffer, so a black frame cannot pass as a success.

## What is still unverified

No console has run the new lab build (`b023abd0`, sha256
`b023abd02ce1543c23dd5158d15baf8bd007219cce4be6c4cf57c8eff7116809`). The
always-set uniform and the single-matrix path compile and are staged, nothing
more.
