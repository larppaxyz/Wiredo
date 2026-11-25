"""Pack public IEEE MAC prefix assignments for flash-only lookup."""
import argparse
import csv
from pathlib import Path
import struct
import unicodedata


def read_prefixes(directory, filename, digits):
    with (directory / filename).open(encoding="utf-8-sig", errors="replace", newline="") as stream:
        for row in csv.DictReader(stream):
            prefix = row["Assignment"]
            if len(prefix) != digits:
                continue
            vendor = unicodedata.normalize("NFKD", row["Organization Name"])
            vendor = " ".join(vendor.encode("ascii", "ignore").decode().split())
            if vendor and vendor.casefold() != "private":
                yield int(prefix, 16), vendor


def main():
    root = Path(__file__).resolve().parents[1]
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("registry_dir", type=Path, nargs="?", default=Path("/usr/share/ieee-data"))
    parser.add_argument("--output", type=Path, default=root / "data/mac_vendors.bin")
    args = parser.parse_args()
    tables = [
        dict(read_prefixes(args.registry_dir, "oui.csv", 6)),
        dict(read_prefixes(args.registry_dir, "mam.csv", 7)),
        dict(read_prefixes(args.registry_dir, "iab.csv", 9)),
    ]
    tables[2].update(read_prefixes(args.registry_dir, "oui36.csv", 9))

    offsets = {}
    names = bytearray()
    records = bytearray()
    for table in tables:
        for prefix, vendor in sorted(table.items()):
            if vendor not in offsets:
                offsets[vendor] = len(names)
                names.extend(vendor.encode("ascii") + b"\x00")
            offset = offsets[vendor]
            if offset >= 1 << 24:
                raise ValueError("Vendor strings exceed the 24-bit offset field")
            records.extend(struct.pack("<Q", (prefix << 24) | offset))
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_bytes(struct.pack("<III", *(len(table) for table in tables)) + records + names)
    print(f"{sum(map(len, tables)):,} prefixes, {len(offsets):,} vendor labels, {args.output.stat().st_size:,} bytes")


if __name__ == "__main__":
    main()
