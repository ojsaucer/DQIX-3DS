# Graphics lab: the one photo test for the shader stall

State when this was written (CTR-369): the compiled output tables are now
checked at build time, and the project shaders are fixed.

- `model.v.pica` configured `texcoord0` with mask `0x0F` but wrote only `.xy`.
  That is the fault the data shows for every stalled project-shader draw. It now
  writes the full register (`mov r3, intex` / `mul r3.xy, r3, r2` /
  `mov outtc0, r3`). `single.v.pica` got the same fix.
- Matrices, uniforms and the attribute layout are unchanged: `model` still reads
  `projection`, `modelView`, `uvScale`; `single` still reads `projection` and
  `uvScale`.
- `bash scripts/check_shaders.sh` runs inside `make -f Makefile.gpulab` and
  fails the build on any table/source mismatch. All four shaders pass.

## What to install

Card path: **`sdmc:/3ds/dqix3ds/gpulab.3dsx`**
(FTP: `ftp://10.0.0.194:5021/3ds/dqix3ds/gpulab.3dsx`)

| file | bytes | sha256 |
|---|---|---|
| `dist/dqix3ds-gpulab.3dsx` | 152,888 | `e60b384055e32fc3e87b309c266b6ac69b7e8410bd7215c84304f7f52fad5a95` |

The upload from this host failed on 2026-12-09 (the console did not answer on
port 5021), so the card still holds the older build. Copy the file, then check
the first log line: it must read `lab: start build=` with the build id of this
commit. If the whole file matters, compare the sha256 above after copying.

## CTR-378: the stage that cannot miss the centre

- New stage `cover`: three vertices at NDC `(-1,-1,0)`, `(3,-1,0)`, `(-1,3,0)`
  with the **identity** projection. Those corners cover the whole screen, so if
  the pipeline draws at all, the centre pixel is the shader's colour. A centre
  pixel equal to the clear colour means the draw did not cover it. A small
  triangle can be missed by eye; this one cannot be missed by a pixel.
- Every stage now logs the program it bound and the 16 floats it wrote to the
  projection uniform, so the log says what was drawn with what.

### The one test: cover on top of the control

Config file `sdmc:/3ds/dqix3ds/lab-cfg.txt`, exactly this line:

```
stage=cover,textured
```

`textured` is the control: the stage hardware already verified. `cover` is the
new one. Look for these lines in `sdmc:/3ds/dqix3ds/gpu-lab.txt`:

```
stage=cover bound=program:model ptr=0x0NNNNNNN proj=0x0NNNNNNN
stage=cover matrix=1.000000,0.000000,0.000000,0.000000,0.000000,1.000000,0.000000,0.000000,0.000000,0.000000,1.000000,0.000000,0.000000,0.000000,0.000000,1.000000
stage=cover attrs=1 stride=20 permutation=0x0
stage=cover result=submitted queue=accepted probes=N centre=#RRGGBB corner=#RRGGBB
stage=textured result=submitted queue=accepted probes=N centre=#RRGGBB corner=#RRGGBB
```

How to read them:

- `matrix=` must be the 16 identity floats above. Any other value means the
  projection path wrote a different matrix, and the cover test then proves
  something else; send the line as it is.
- `centre` different from `corner` means the draw covered the centre pixel:
  the shader and the pipeline work on that geometry.
- `centre` equal to the clear colour means the same fault as before, now on
  geometry that cannot be missed. That narrows it to the pipeline state, not
  the triangle.
- `result=stalled probes=20` means the draw did not complete; send the log.

The upload from this host timed out twice (the console did not answer on port
5021), so the card may still hold the older build. Check the first log line:
it must read `lab: start build=` and the build id changes with each commit. If
the whole file matters, compare the sha256 above after copying.

## Run 1 - the textured stage

Config file `sdmc:/3ds/dqix3ds/lab-cfg.txt`, exactly these lines:

```
stage=clear,textured
```

Look for these lines in `sdmc:/3ds/dqix3ds/gpu-lab.txt`:

```
lab: start build=...
lab: morton8 selftest=PASS
lab: program textured output-map position=reg0/mask0x0F,color=reg1/mask0x0F,texcoord0=reg2/mask0x0F
stage=textured begin program=textured outs=position=reg0/mask0x0F,color=reg1/mask0x0F,texcoord0=reg2/mask0x0F
stage=textured uniforms=projection
stage=textured attrs=2 stride=20 permutation=0x10
stage=textured result=submitted queue=accepted probes=N centre=#808028 corner=#101020
tex: sample (132,220) texel=(4,4) got=#808028 want=#808028 match
tex: sample (60,300) texel=(1,6) got=#20C0C8 want=#20C0C8 match
tex: sample (180,140) texel=(6,2) got=#C04028 want=#C04028 match
tex: result=PASS matches=3/3
```

What the outcomes mean:

- `result=submitted` and `tex: result=PASS matches=3/3` - the textured shader
  runs, the texture coordinates reach the sampler, the Morton readback is right
  and the checker pattern is where the UVs say it is. The stall is gone for this
  shader.
- `result=stalled` or `result=refused` - still no draw. Send the log. Nothing
  after that line was read from the framebuffer (`pixel=not-read`).
- `result=submitted` but a sample `MISMATCH` - the draw ran but the sampled
  texel is not where the UVs predict. A consistent vertical flip (for example
  `(4,4)` reading as `(4,3)`) is a readback or texture-V finding, not a pass.

## Run 2 - the project shader with one attribute

Replace the config file with exactly these lines:

```
stage=clear,triangle,indexed
perm=0
```

Look for:

```
lab: cfg shader=model perm=0x0 split=0 matrix=two stages=filtered
lab: program model output-map position=reg0/mask0x0F,texcoord0=reg1/mask0x0F
stage=triangle begin program=model outs=position=reg0/mask0x0F,texcoord0=reg1/mask0x0F
stage=triangle uniforms=projection,modelView
stage=triangle uniform uvScale=1.0000
stage=triangle attrs=1 stride=20 permutation=0x0
stage=triangle result=submitted queue=accepted probes=N centre=#FF8000 corner=#101020
stage=indexed result=submitted queue=accepted probes=N centre=#FF8000 corner=#101020
```

What the outcomes mean:

- `result=submitted` on `triangle` with `centre=#FF8000` - the project shader
  now runs with one attribute. The full texcoord0 write was the fault.
- `result=stalled probes=20` - the texcoord write was not the cause. Send the
  log; the next difference to test is the two-matrix uniform block
  (`matrix=single`).
- `attrs=1` must be in the log. If it is `attrs=2`, the config file was not
  read and the test did not run as asked.

## How to read it without a photo

Everything is appended to `sdmc:/3ds/dqix3ds/gpu-lab.txt`, which survives a
stall. Collecting that file is enough; a photo of the top screen is a bonus,
not a requirement. Please send the log file, and say which run it came from.

The top screen is never swapped by the lab: the console text on the bottom
screen stops updating after the first frame, so the log file is the record.

## What is still unverified

No console has run this build. The tables, the build gate and the log lines
above come from this host. Nothing here claims the stall is fixed until a
console writes `tex: result=PASS` or `stage=triangle result=submitted` into the
log. The NSBMD decoder was not touched, and the main app was not changed.
