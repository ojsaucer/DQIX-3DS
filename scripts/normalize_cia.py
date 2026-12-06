#!/usr/bin/env python3
"""Zero makerom's volatile signature metadata, in selectable groups.

makerom 0.19 signs the ticket and the TMD with a freshly generated RSA key on
every run - its key generator is seeded from the wall clock - and it fills the
ticket identity fields and two TMD records with fresh random values each time.
Two builds from identical inputs therefore never match.

Zeroing only the volatile signature and identity fields is enough when
makerom's inputs are fixed: the package that ships is built two-step (an NCCH,
then a CIA with a fixed content ID and a fixed test title key), and the
console installed the normalized result. Reproducibility and installability
now hold together (TASKS.md CTR-098); scripts/build_cia.sh uses the safe
groups and gates the publish on two builds matching.

Groups (relative to each section):

    ticket-sig     +0x24, 256 B   ticket RSA-2048 signature
    ticket-id      16 B at +0x1DF, 5 B at +0x1F2, 1 B at +0x1F7
    tmd-sig        +0x54, 256 B   TMD RSA-2048 signature
    tmd-records    two 32-byte records at +0x234 and +0x258
    meta           the 4-byte identity field at +0x20

2026-12-05 bisect result (TASKS.md CTR-096): `ticket-sig` + `ticket-id`
zeroed installs; zeroing the two `tmd-records` is refused by AM. The records
change because makerom picks a random content ID unless `-content` names one
(CTR-097), not because the records are random: with a fixed content ID and
title key the records are deterministic, and the safe-normalized pair is
byte-identical (CTR-098). The default here stays `all` on purpose: only a
diagnostic copy, never the shipped package.

`--groups all` (the default) zeroes every group; `--groups ticket-sig,tmd-sig`
zeroes only those. scripts/build_cia.sh uses the default on a copy, as a
diagnostic; scripts/make_install_variants.sh uses single groups to find which
one AM checks, one install at a time.

Layout used here (makerom 0.19, pinned in TOOLCHAIN.lock):

    header (0x2020) | cert chain (0xA00) | ticket (0x350) | TMD (0xB34)
    | meta (0x3AC0) | content | content index

The section starts come from the container's own header; the printable issuer
strings (constant across builds) prove the offsets before anything is written.
"""
import argparse
import struct
import sys

HEADER_SIZE = 0x2020
CERT_SIZE = 0xA00
TICKET_SIZE = 0x350
TMD_SIZE = 0xB34
META_SIZE = 0x3AC0

TICKET_ISSUER = b"Root-CA00000003-XS0000000c"
TMD_ISSUER = b"Root-CA00000003-CP0000000b"

# group -> [(section, start, length), ...]
GROUPS = {
    "ticket-sig": [("ticket", 0x24, 0x100)],
    "ticket-id": [("ticket", 0x1DF, 16), ("ticket", 0x1F2, 5),
                  ("ticket", 0x1F7, 1)],
    "tmd-sig": [("tmd", 0x54, 0x100)],
    "tmd-records": [("tmd", 0x234, 32), ("tmd", 0x258, 32)],
    "meta": [("meta", 0x20, 4)],
}


def unpack_header(data):
    """Return (header, cert, ticket, tmd, meta, content) from the container."""
    if len(data) < 0x20:
        raise SystemExit("too small for a CIA header")
    for order in ("<", ">"):
        fields = struct.unpack(order + "IHHIIIIQ", data[:0x20])
        if fields[0] == HEADER_SIZE and fields[3:7] == (
                CERT_SIZE, TICKET_SIZE, TMD_SIZE, META_SIZE):
            return fields
    raise SystemExit(
        "unexpected CIA header; scripts/normalize_cia.py needs updating")


def parse_groups(text):
    names = [name.strip() for name in text.split(",") if name.strip()]
    if not names:
        raise SystemExit("--groups needs at least one group")
    if "all" in names:
        return list(GROUPS)
    for name in names:
        if name not in GROUPS:
            raise SystemExit("unknown group %r; choose from %s or all"
                             % (name, ", ".join(GROUPS)))
    return names


PIN_BYTE = 0x42


def normalize(path, groups, pin_records=False):
    data = bytearray(open(path, "rb").read())
    hsize, _ctype, _cver, cert, ticket, tmd, meta, _content = unpack_header(data)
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

    for group in groups:
        fill = PIN_BYTE if (pin_records and group == "tmd-records") else 0
        for section, offset, length in GROUPS[group]:
            base = starts[section] + offset
            data[base:base + length] = bytes([fill]) * length

    open(path, "wb").write(data)


def main(argv):
    parser = argparse.ArgumentParser(
        description="Zero makerom's volatile signature metadata, in groups.")
    parser.add_argument("package", help="the .cia to normalize in place")
    parser.add_argument("--groups", default="all",
                        help="comma-separated group names, or all (default)")
    parser.add_argument("--list", action="store_true",
                        help="print the group names and exit")
    parser.add_argument("--pin-records", action="store_true",
                        help="write the tmd-records group as a fixed "
                             "nonzero pattern (0x42 bytes) instead of "
                             "zeros; only zero was refused by AM")
    args = parser.parse_args(argv)
    if args.list:
        print("\n".join(GROUPS))
        return 0
    normalize(args.package, parse_groups(args.groups),
              pin_records=args.pin_records)
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
