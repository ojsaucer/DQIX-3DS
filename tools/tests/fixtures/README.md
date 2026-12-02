# VFP operand fixture

`vfp_operand_fixture.bin` is a synthetic 624-byte ARM32 relocatable object
(`ELF32`, little-endian, `ET_REL`, `EM_ARM`). It is not a 3DS executable and
contains no game data. It deliberately exercises real objdump `q0` and `d16`
operands, which the operand gate must reject.

Regenerate from the repository root:

```sh
arm-none-eabi-as -march=armv7-a -mfpu=neon \
  -o /tmp/vfp_operand_fixture.o tools/tests/fixtures/vfp_operand_fixture.s
cp /tmp/vfp_operand_fixture.o tools/tests/fixtures/vfp_operand_fixture.bin
arm-none-eabi-objdump -d /tmp/vfp_operand_fixture.o \
  > tools/tests/fixtures/vfp_operand_fixture.objdump.txt
```

The dump is real `arm-none-eabi-objdump -d` output; only the input path on its
first line may differ. Do not replace it with hand-written pseudo-output. After
regenerating, run:

```sh
./scripts/check_elf_audit.sh
```

It must exit 0 after confirming the fixture was rejected with exactly two
instruction findings (`q0` and `d16`).
