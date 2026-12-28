#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Stage the localized Raise to Wake overlay from a mounted 24A446 system."""
import argparse
import hashlib
from pathlib import Path
import plistlib
import tempfile

FRAMEWORK = "System/Library/PrivateFrameworks/Settings/DisplayAndBrightnessSettings.framework"
DIGEST = "c5f634c5f23c3723f367fbc4e0b5027ca135dc6e45c7f08afda824df4fdc1201"


def resources(system):
    source = system / FRAMEWORK
    raw = (source / "Display.plist").read_bytes()
    if hashlib.sha256(raw).hexdigest() != DIGEST:
        raise ValueError("Expected the iOS 24A446 Display.plist")
    tree = plistlib.loads(raw)
    row, = [item for item in tree["items"] if item.get("id") == "RAISE_TO_WAKE"]
    if (row["key"] != "SBSupportLiftToWake" or row["defaults"] != "com.apple.springboard"
            or row.pop("requiredCapabilities") != ["PSRaiseToWakeCapability"]
            or "PostNotification" in row):
        raise ValueError("Unexpected Raise to Wake specifier")
    row["PostNotification"] = "org.unixnu.socrates.lift-changed"
    yield "Display.plist", plistlib.dumps(tree, fmt=plistlib.FMT_BINARY, sort_keys=False)

    locales = sorted(source.glob("*.lproj"))
    tables = sorted(source.glob("*.loctable"))
    if len(locales) != 56 or len(tables) != 9 or any(p.is_symlink() or any(p.iterdir()) for p in locales):
        raise ValueError("Incomplete or unexpected 24A446 localization layout")
    # The addon stores files only. CFBundle enumerates these empty directories.
    for locale in locales:
        yield locale.name + "/locale.marker", b"1"
    for table in tables:
        yield table.name, table.read_bytes()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("system", type=Path)
    parser.add_argument("output", type=Path, help="New directory for the light/dbs addon prefix")
    args = parser.parse_args()
    if args.output.exists():
        parser.error("Use a fresh staging directory")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=args.output.parent) as tmp:
        root = Path(tmp) / "dbs"
        for name, data in resources(args.system):
            path = root / name
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_bytes(data)
        root.rename(args.output)


if __name__ == "__main__":
    main()
