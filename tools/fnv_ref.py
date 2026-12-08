"""Independent FNV-1a reference for the melonDS MainRAM fixture.

Writes the expected digest of the synthetic 16 MiB pattern the host test uses
(ram[i] = (i * 31 + 7) & 0xFF) so the C test can state a constant that a second
implementation produced.
"""

size = 0x1000000
hash = 2166136261
for i in range(size):
    hash ^= (i * 31 + 7) & 0xFF
    hash = (hash * 16777619) & 0xFFFFFFFF
print("0x%08X" % hash)
