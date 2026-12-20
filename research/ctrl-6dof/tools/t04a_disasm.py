#!/usr/bin/env python3
import re
import sys
from pathlib import Path

try:
    from capstone import CS_ARCH_ARM, CS_MODE_THUMB, Cs
except ImportError:
    print("capstone is required: python3 -m pip install capstone", file=sys.stderr)
    raise SystemExit(2)

ROOT = Path(__file__).resolve().parents[3]
SCRIPT = ROOT / "system" / "tools" / "build" / "patch_cvservice_libs.sh"

PATCHES = [
    ("libPvr_UnitySDKCV.so", 493526, "03 46", "02 23", "code"),
    ("libPvr_UnitySDKCV.so", 493974, "ff f7 0b ff", "00 20 00 bf", "code"),
    ("libCVController.so", 243712, "98 47", "00 bf", "code"),
    ("libCVController.so", 250352, "98 47", "00 bf", "code"),
    ("libCVController.so", 257590, "1f 78", "00 27", "code"),
    ("libCVController.so", 257620, "98 47", "00 bf", "code"),
    ("libCVController.so", 258560, "97 f8 00 80", "4f f0 01 08", "code"),
    ("libCVController.so", 260182, "98 47", "00 bf", "code"),
    ("libCVController.so", 260192, "98 47", "00 bf", "code"),
    ("libCVController.so", 600745, "01", "00", "data"),
    ("libPvr_UnitySDKCV.so", 309822, "ff f7 d7 f8", "00 bf 00 bf", "code"),
    ("libPvr_UnitySDKCV.so", 494410, "a4 46 bd e8 f0 41 60 47", "a0 47 bd e8 f0 41 70 47", "code"),
    ("libPvr_UnitySDKCV.so", 494486, "a4 46 bd e8 f0 41 60 47", "a0 47 bd e8 f0 41 70 47", "code"),
]

# These rows disabled emSpiSensorThreadMain's loop and are intentionally absent.
REMOVED = [
    ("libCVController.so", 253130, "e3 58", "00 23"),
    ("libCVController.so", 253132, "1b 78", "00 23"),
]


def unhex(text):
    return bytes.fromhex(text)


def disasm(md, text, address):
    data = unhex(text)
    out = []
    for insn in md.disasm(data, address):
        out.append(f"{insn.mnemonic} {insn.op_str}".strip())
    return "; ".join(out) if out else "no instruction"


def script_entries():
    entries = []
    pattern = re.compile(r'^patch\s+(\S+)\s+(\d+)\s+"([0-9a-f ]+)"\s+"([0-9a-f ]+)"', re.M)
    # Accept the current table format: "name|offset|old|new"
    table = re.compile(r'^\s*"([^"|]+)\|(\d+)\|([0-9a-f ]+)\|([0-9a-f ]+)"\s*,?\s*$', re.M)
    for match in pattern.finditer(SCRIPT.read_text()):
        entries.append((match.group(1), int(match.group(2)), match.group(3), match.group(4)))
    if entries:
        return entries
    for match in table.finditer(SCRIPT.read_text()):
        entries.append((match.group(1), int(match.group(2)), match.group(3), match.group(4)))
    return entries


def main():
    md = Cs(CS_ARCH_ARM, CS_MODE_THUMB)
    failures = []
    entries = script_entries()
    expected_entries = [(name, offset, old, new) for name, offset, old, new, _ in PATCHES]
    if entries != expected_entries:
        failures.append("patch script entries differ from the audited table")

    script_text = SCRIPT.read_text()
    for name, offset, old, new in REMOVED:
        row = f"{name}|{offset}|{old}|{new}"
        if row in script_text:
            failures.append(f"removed run-flag patch is present in script: {row}")

    for name, offset, old, new, kind in PATCHES:
        if len(unhex(old)) != len(unhex(new)):
            failures.append(f"{name} 0x{offset:x}: replacement width differs")
        if kind == "data":
            print(f"{name} 0x{offset:x}: data {old} -> {new}")
            continue
        old_text = disasm(md, old, offset)
        new_text = disasm(md, new, offset)
        print(f"{name} 0x{offset:x}: {old_text} -> {new_text}")

    bad = disasm(md, "f0 4f 08 01", 0x3F200)
    fixed = disasm(md, "4f f0 01 08", 0x3F200)
    print(f"0x3f200 rejected encoding: {bad}")
    print(f"0x3f200 corrected encoding: {fixed}")
    if fixed != "mov.w r8, #1":
        failures.append("corrected 0x3f200 bytes do not decode as mov.w r8, #1")
    if bad == fixed:
        failures.append("rejected and corrected 0x3f200 encodings decode identically")

    if failures:
        for failure in failures:
            print(f"FAIL {failure}", file=sys.stderr)
        return 1
    print(f"OK {len(PATCHES)} patch entries audited")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
