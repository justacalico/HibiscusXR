#!/usr/bin/env python3
import argparse
import struct
from pathlib import Path

SIZE = 1024


def put_pose(buf, offset, x, y, z, q0, qx, qy, qz, status, timestamp):
    struct.pack_into(">fff", buf, offset, x, y, z)
    struct.pack_into(">ffff", buf, offset + 12, q0, qx, qy, qz)
    struct.pack_into(">i", buf, offset + 28, status)
    struct.pack_into(">q", buf, offset + 32, timestamp)


def put_keys(buf, offset, battery=80, touch=(128, 128), pressed=0):
    values = [touch[0], touch[1], 0, 0, 0, pressed, battery, pressed, 0, 0, 0]
    for index, value in enumerate(values):
        struct.pack_into(">i", buf, offset + index * 4, value)


def complete_block(buf, which, battery):
    base = which * 512
    buf[base] = 2
    buf[base + 100] = 2
    pose = base + 4
    put_pose(buf, pose, 10.0 + which, 20.0, 30.0, 1.0, 0.0, 0.0, 0.0, 1, 1000 + which)
    put_pose(buf, pose + 40, 110.0 + which, 120.0, 130.0, 1.0, 0.0, 0.0, 0.0, 1, 2000 + which)
    struct.pack_into(">f", buf, pose + 80, 1.7)
    put_keys(buf, base + 104, battery=battery, pressed=which)


def complete():
    buf = bytearray(SIZE)
    complete_block(buf, 0, 81)
    complete_block(buf, 1, 82)
    return buf


def partial():
    buf = bytearray(SIZE)
    complete_block(buf, 0, 81)
    return buf


def midwrite():
    buf = complete()
    buf[0] = 1
    buf[512 + 100] = 1
    return buf


def empty():
    return bytearray(SIZE)


def sentinel():
    buf = bytearray(SIZE)
    for which in (0, 1):
        base = which * 512
        buf[base] = 2
        buf[base + 100] = 2
        y = 100.0 if which == 0 else -100.0
        put_pose(buf, base + 4 + 40, -300.0, y, -300.0, -1.0, 0.0, 0.0, 0.0, 0, 0)
        struct.pack_into(">i", buf, base + 104 + 24, 79 + which)
    return buf


FIXTURES = {
    "complete.bin": complete,
    "partial.bin": partial,
    "midwrite.bin": midwrite,
    "empty.bin": empty,
    "sentinel.bin": sentinel,
}


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--out", type=Path, default=Path(__file__).resolve().parents[1] / "fixtures")
    args = parser.parse_args()
    args.out.mkdir(parents=True, exist_ok=True)
    for name, build in FIXTURES.items():
        (args.out / name).write_bytes(bytes(build()))
        print(args.out / name)


if __name__ == "__main__":
    main()
