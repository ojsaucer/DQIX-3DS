#!/usr/bin/env python3
"""Zero makerom's volatile signature metadata so a CIA builds reproducibly.

makerom 0.19 signs the ticket and the title metadata (TMD) with a freshly
generated RSA key on every run - its key generator is seeded from the wall
clock - and it fills the ticket identity fields and two TMD records with
fresh random values each time. Two builds from identical inputs therefore
never match, so dist/SHA256SUMS changed on every run.

None of those fields carry information an unsigned homebrew package keeps:
every ticket signature makerom makes fails verification against the Test
certs anyway (that is why Luma3DS needs signature patches to install it),
and every size, offset, title ID and hash of the content stays exactly as
makerom wrote it. Zeroing them makes the package byte-for-byte
reproducible.

scripts/build_cia.sh builds twice a second apart, normalizes both builds
and refuses to publish them unless they match. A makerom update that moves
or adds a volatile field therefore fails the build instead of silently
producing a package that changes between runs.

Layout used here (makerom 0.19, the version TOOLCHAIN.lock pins):

    header (0x2020) | cert chain (0xA00) | ticket (0x350) | TMD (0xB34)
    | meta (0x3AC0) | content | content index

The section starts come from the container's own header; the printable
issuer strings (constant across builds) prove the offsets before anything
is written. Offsets are documented in TASKS.md (CTR-056).
"""
import struct
import sys

HEADER_SIZE = 0x2020
CERT_SIZE = 0xA00
TICKET_SIZE = 0x350
TMD_SIZE = 0xB34
META_SIZE = 0x3AC0

TICKET_ISSUER = b"Root-CA00000003-XS0000000c"
TMD_ISSUER = b"Root-CA00000003-CP0000000b"

# (start, length) pairs relative to the start of each section. These are the
# bytes makerom fills with fresh random data on every build.
VOLATILE = {
    # Ticket: RSA-2048 signature, title key (unused: EnableCrypt is off)
    # and the ticket/console identity fields.
    "ticket": [(0x24, 0x100), (0x1DF, 16), (0x1F2, 4), (0x1F7, 1)],
    # TMD: RSA-2048 signature and the two 32-byte records it randomizes.
    "tmd": [(0x54, 0x100), (0x234, 32), (0x258, 32)],
    # Meta: the single random identity field.
    "meta": [(0x20, 4)],
}


def unpack_header(data):
    """Return (header, cert, ticket, tmd, meta, content) from the container.

    makerom 0.19 on Windows writes the header little-endian; accept the
    big-endian spelling too, and fail loudly for anything else.
    """
    if len(data) < 0x20:
        raise SystemExit("too small for a CIA header")
    for order, name in (("<", "little"), (">", "big")):
        fields = struct.unpack(order + "IHHIIIIQ", data[:0x20])
        if fields[0] == HEADER_SIZE and fields[3:7] == (
                CERT_SIZE, TICKET_SIZE, TMD_SIZE, META_SIZE):
            return fields
    raise SystemExit(
        "unexpected CIA header; scripts/normalize_cia.py needs updating")


def normalize(path):
    data = bytearray(open(path, "rb").read())
    hsize, ctype, cver, cert, ticket, tmd, meta, content = unpack_header(data)
    starts = {
        "ticket": hsize + cert,
        "tmd": hsize + cert + ticket,
        "meta": hsize + cert + ticket + tmd,
    }
    if (data[starts["ticket"] + 0x160:starts["ticket"] + 0x160 +
            len(TICKET_ISSUER)] != TICKET_ISSUER):
        raise SystemExit("%s: ticket issuer not where expected; "
                         "scripts/normalize_cia.py needs updating" % path)
    if (data[starts["tmd"] + 0x190:starts["tmd"] + 0x190 +
            len(TMD_ISSUER)] != TMD_ISSUER):
        raise SystemExit("%s: TMD issuer not where expected; "
                         "scripts/normalize_cia.py needs updating" % path)

    for section, fields in VOLATILE.items():
        base = starts[section]
        for offset, length in fields:
            data[base + offset:base + offset + length] = bytes(length)

    open(path, "wb").write(data)


def main():
    if len(sys.argv) != 2:
        raise SystemExit("usage: scripts/normalize_cia.py <package.cia>")
    normalize(sys.argv[1])


if __name__ == "__main__":
    main()
