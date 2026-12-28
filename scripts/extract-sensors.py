#!/usr/bin/env python3
# SPDX-License-Identifier: BSD-2-Clause-Patent
"""Collect socrates sensor inputs from read-only TWRP mounts, or a local sensor dump."""
import argparse
import hashlib
import io
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tarfile
import tempfile
import zipfile

ROOT = Path(__file__).resolve().parents[1]
DATA = ROOT / "scripts/data"
ROM = {key: digest for digest, key in
       (line.split() for line in (DATA / "socrates-sensors.sha256").read_text().splitlines())}
REG = "persist/registry/registry/"
VERSION = "persist/registry/sns_reg_version"
GROUPS = (DATA / "socrates-registry-files.txt").read_text().splitlines()
SOC = dict(hw_platform="MTP", platform_subtype="Unknown", platform_subtype_id="0",
           platform_version="65536", soc_id="519", revision="2.0")
KEYS = set(ROM) | {VERSION} | {REG + k for k in GROUPS} | {"soc0/" + k for k in SOC}
CACHE = ROOT / ".cache/sensors/registry.zip"
MAX_FILE = 128 * 1024


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def validate(files):
    require(files.keys() == KEYS, f"Missing or unexpected sensor files: {sorted(KEYS ^ files.keys())[:4]}")
    for key, digest in ROM.items():
        require(hashlib.sha256(files[key]).hexdigest() == digest,
                f"{key} differs from socrates OS3.0.304.0.WMKCNXM")
    for key, value in SOC.items():
        require(files["soc0/" + key].rstrip(b"\n") == value.encode(), f"Unexpected soc0/{key}")
    require(files[VERSION] == b"version=14\0", "Expected sensor registry version 14")
    for name in GROUPS:
        data = files[REG + name].rstrip(b"\0")
        if name == "sensors_registry" and not data:
            continue  # empty marker in the stock registry
        require(isinstance(json.loads(data), dict), f"Invalid registry group {name}")
    index = json.loads(files[REG + "sns_reg_config"].rstrip(b"\0"))["sns_reg_config"]
    paths = {"/odm/etc/sensors/" + k[4:] for k in ROM if k.startswith("odm/")}
    require(isinstance(index, dict) and set(index) == paths | {"owner"} and
            all(isinstance(index[p], dict) and index[p].get("data") == "1230768000" for p in paths),
            "Persist registry does not match the ODM config index")
    return files


def local(source):
    files = {}
    for key in sorted(KEYS):
        path = source / key
        require(path.resolve().is_relative_to(source.resolve()) and not path.is_symlink() and
                path.is_file() and path.stat().st_size <= MAX_FILE, f"Missing or invalid {key}")
        files[key] = path.read_bytes()
    return validate(files)


# Never remount, format or write a device partition. Resolve only existing active-slot
# block nodes. TWRP must have mapped dynamic partitions before starting the command.
MOUNT = r"""
set -eu
part=$1
slot=$(getprop ro.boot.slot_suffix)
case "$slot" in _a|_b|'') ;; *) exit 1 ;; esac
case "$part" in
    persist) roots="/mnt/vendor/persist /persist"; slot=""; sub=sensors ;;
    odm|vendor) roots="/$part"; sub=etc/sensors ;;
    *) exit 1 ;;
esac
root=""
for mp in $roots; do
    [ -d "$mp/$sub" ] || continue
    if awk -v p="$mp" '$2==p && $4 ~ /(^|,)ro(,|$)/ {seen=1} END{exit !seen}' /proc/mounts; then
        root=$mp
        break
    fi
    echo "Please unmount $mp in TWRP before collecting sensors" >&2
    exit 1
done
if [ -z "$root" ]; then
    dev=""
    for prefix in /dev/block/mapper /dev/block/by-name /dev/block/bootdevice/by-name; do
        if [ -b "$prefix/$part$slot" ]; then dev="$prefix/$part$slot"; break; fi
    done
    [ -n "$dev" ] || { echo "Missing mapped $part$slot in TWRP" >&2; exit 1; }
    root=$(mktemp -d /tmp/socrates-sns.XXXXXX)
    trap 'cd /; if grep -qs " $root " /proc/mounts; then umount "$root"; fi; rmdir "$root"' EXIT
    if [ "$part" = persist ]; then
        mount -t ext4 -o ro,noload "$dev" "$root"
    else
        mount -t erofs -o ro "$dev" "$root" 2>/dev/null || mount -t ext4 -o ro,noload "$dev" "$root"
    fi
    awk -v p="$root" '$2==p && $4 ~ /(^|,)ro(,|$)/ {seen=1} END{exit !seen}' /proc/mounts
fi
shift
cd "$root/$sub"
tar -cf - "$@"
"""


def collect(serial):
    serial = serial or subprocess.check_output(["adb", "get-serialno"], text=True, timeout=8).strip()
    require(serial and serial != "unknown", "Select a connected TWRP device")
    adb = ["adb", "-s", serial]

    def read(cmd):
        return subprocess.check_output(adb + ["shell", "-T", cmd], timeout=30)

    require(read("getprop ro.product.device").strip() == b"socrates", "Expected socrates")
    require(read("getprop ro.twrp.version").strip(), "Boot TWRP before extraction")
    files = {}
    for part in ("odm", "vendor", "persist"):
        names = sorted(k.split("/", 1)[1] for k in KEYS if k.startswith(part + "/"))
        require(all(re.fullmatch(r"[A-Za-z0-9_][A-Za-z0-9_./-]*", n) and ".." not in n
                    for n in names), "Invalid filename in sensor list")
        raw = subprocess.check_output(adb + ["shell", "-T", "sh -s -- " + part + " " + " ".join(names)],
                                      input=MOUNT.encode(), timeout=45)
        require(len(raw) <= 4 * 1024**2, "Sensor archive too large")
        with tarfile.open(fileobj=io.BytesIO(raw), mode="r:") as archive:
            for entry in archive:
                key = part + "/" + entry.name
                require(key in KEYS and key not in files and entry.isfile() and
                        0 <= entry.size <= MAX_FILE, f"Unexpected archive entry {entry.name}")
                files[key] = archive.extractfile(entry).read()
    for name in SOC:
        files["soc0/" + name] = read("cat /sys/devices/soc0/" + name)
    return validate(files)


def cached(path):
    require(path.is_file(), f"No sensor cache. Run python3 scripts/extract-sensors.py --adb in TWRP ({path})")
    with zipfile.ZipFile(path) as archive:
        entries = archive.infolist()
        require(len(entries) == len(KEYS) and all(e.filename in KEYS and e.file_size <= MAX_FILE
                                                for e in entries), "Invalid sensor archive")
        return validate({e.filename: archive.read(e) for e in entries})


def save(files, path):
    path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=path.parent) as tmp:
        tmpfile = Path(tmp) / "registry.zip"
        with zipfile.ZipFile(tmpfile, "w") as archive:
            for key in sorted(files):
                archive.writestr(key, files[key])
        require(cached(tmpfile) == files, "Sensor cache readback mismatch")
        os.replace(tmpfile, path)


def generate(files, output):
    names, data, rows = bytearray(), bytearray(), []
    seen = set()
    for key, value in sorted(files.items()):
        if key.startswith(("odm/config/", "vendor/config/")):
            name = key.split("/", 1)[1]
        elif key.startswith(REG) or key == VERSION:
            name = key.removeprefix("persist/registry/")
        else:
            continue
        require(name.lower() not in seen and len(name) < 160, "Duplicate or oversized sensor path")
        seen.add(name.lower())
        rows.append(f"  {{kShengSensorRegPaths+{len(names)}u,kShengSensorRegBlob+{len(data)}u,{len(value)}u}},\n")
        names.extend(name.encode() + b"\0")
        data.extend(value)
    require(len(rows) == 266 and len(names) < 32768 and len(data) < 256 * 1024, "Unexpected sensor payload")

    def array(kind, name, buf):
        lines = (",".join(map(str, buf[i:i + 32])) + ",\n" for i in range(0, len(buf), 32))
        return f"static const {kind} {name}[] SHENG_SNS_DC = {{\n" + "".join(lines) + "};\n"

    header = """// Generated for this handset. Contains private calibration data.
#pragma once
#if defined(__APPLE__) && defined(XNU_TARGET_OS_OSX)
#define SHENG_SNS_DC __attribute__((section("__DATA,__firmware")))
#elif defined(__APPLE__)
#define SHENG_SNS_DC __attribute__((section("__TEXT,__const")))
#else
#define SHENG_SNS_DC
#endif
"""
    header += array("uint8_t", "kShengSensorRegBlob", data)
    header += array("char", "kShengSensorRegPaths", names)
    header += "static const ShengSensorRegFile kShengSensorRegFiles[] = {\n" + "".join(rows) + "};\n"
    header += f"static const uint32_t kShengSensorRegFileCount = {len(rows)}u;\n#undef SHENG_SNS_DC\n"
    require(output.name == "SocratesSensors.generated.h", "Use the ignored SocratesSensors.generated.h name")
    output.parent.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory(dir=output.parent) as tmp:
        path = Path(tmp) / output.name
        path.write_text(header)
        os.replace(path, output)
    print(f"Generated {len(rows)} sensor entries, {len(data)} bytes")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    action = parser.add_mutually_exclusive_group(required=True)
    action.add_argument("--adb", action="store_true", help="Read selected files from socrates in TWRP")
    action.add_argument("--source", type=Path, help="Import an existing normalized sensor dump")
    action.add_argument("--check", action="store_true", help="Validate local cache without contacting a phone")
    action.add_argument("--generate", type=Path, metavar="HEADER", help="Generate private kernel input")
    parser.add_argument("--serial", help="ADB target if multiple devices are connected")
    args = parser.parse_args()
    if args.serial and not args.adb:
        parser.error("--serial requires --adb")
    os.umask(0o077)
    if args.adb or args.source:
        files = collect(args.serial) if args.adb else local(args.source)
        save(files, CACHE)
        print(f"Validated {len(files)} local inputs in {CACHE}")
    else:
        files = cached(CACHE)
        if args.generate:
            generate(files, args.generate)
        else:
            print(f"Validated {len(files)} local inputs")


if __name__ == "__main__":
    try:
        main()
    except (OSError, ValueError, KeyError, TypeError, subprocess.CalledProcessError,
            subprocess.TimeoutExpired, zipfile.BadZipFile, tarfile.TarError) as error:
        sys.exit(f"Sensor preparation failed: {error}")
