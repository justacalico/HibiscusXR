# pn2 controller diagnostic

`pn2_ctrl_diag` is a read-only decoder for the 1024 byte `CtrlShareMem`
channel used by the stock CV controller service. It is a diagnostic tool, not
a writer, service client, or protocol replacement.

The tool never opens the share file writable, never mmaps it writable, and
never talks to CVService.

## Build and test on a host

From the repository root:

```sh
python3 drivers/pn2/diag/tests/run_tests.py
```

The runner selects `$CC`, then `cc`, `gcc`, or `clang`. It builds the pure
decoder with `CTRL_STATE_HOST_TEST`, builds the CLI with the normal POSIX
reader, generates fixtures, runs 95 decoder checks, and runs 20 CLI contract
checks.

Generated files stay out of git:

- `drivers/pn2/diag/fixtures/*.bin`
- `drivers/pn2/diag/tests/build/`

## Manual host build

```sh
cc -std=c99 -O2 -Wall -Wextra \
  -Iapplications/vrhome/src/input \
  drivers/pn2/diag/pn2_ctrl_diag.c \
  applications/vrhome/src/input/ctrl_state.c \
  -o /tmp/pn2_ctrl_diag -pthread -lm
```

## Android NDK build

Set `NDK` to an NDK 26 or 27 install, then build for the device ABI needed by
the diagnostic environment:

```sh
"$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android26-clang" \
  -O2 -Iapplications/vrhome/src/input \
  drivers/pn2/diag/pn2_ctrl_diag.c \
  applications/vrhome/src/input/ctrl_state.c \
  -o /tmp/pn2_ctrl_diag -pthread -lm
```

Copy the binary with adb and run it without changing the share file:

```sh
adb push /tmp/pn2_ctrl_diag /data/local/tmp/
adb shell chmod 755 /data/local/tmp/pn2_ctrl_diag
adb shell /data/local/tmp/pn2_ctrl_diag --path /sdcard/CtrlShareMem
```

## Use

```text
pn2_ctrl_diag [--path PATH | --file CAPTURE] [--slot left|right|both]
              [--json] [--observe] [--probe] [--raw]
              [--version] [--help]
```

- `--path PATH`: live share file, default `/sdcard/CtrlShareMem`.
- `--file CAPTURE`: captured 1024 byte file. Short, oversized, or unreadable
  captures are usage/IO failures.
- `--slot`: select `left`, `right`, or `both`. Numeric `0` and `1` are also
  accepted. Default is `both`.
- `--json`: emit schema `pn2-ctrl-diag/1`. In observe mode this is newline
  delimited JSON. Pose orientation arrays use the stock wire order `w, x, y, z`.
- `--observe`: keep sampling until interrupted. Exit status is only defined
  for the single-shot mode.
- `--probe`: spin briefly for write-flag edges with the same probe primitive
  used by the driver. This is only valid for a live file and is rejected with
  `--file`.
- `--raw`: include the selected 512 byte block as hex.

Capture a snapshot for offline analysis without writing through the tool:

```sh
adb shell cat /sdcard/CtrlShareMem > ctrlshare.bin
./pn2_ctrl_diag --file ctrlshare.bin --json
```

## Exit status in single-shot mode

| Status | Meaning |
| --- | --- |
| 0 | Every selected slot with data has complete pose/key flags, and at least one selected slot has data. |
| 2 | No selected slot carries controller data. |
| 3 | At least one selected slot is mid-write, has an invalid flag, or has data without complete flags. |
| 1 | Bad arguments, unreadable file, wrong-size capture, or snapshot failure. |

A complete left controller next to an empty right slot is not an error in
`both` mode. The empty slot is reported as `no-data`; the live slot decides
the exit status.

## Interpretation limits

`complete` means the shared-memory frame is structurally complete. It does
not prove that the controller is tracked. The fused pose `status` field is
the tracking-state word exposed by the stock writer. A sentinel-shaped frame
can therefore decode cleanly while still representing an untracked pose.

This tool deliberately does not classify sentinel coordinates. Sentinel
classification waits for the capture matrix described in
`research/ctrl-6dof/HARDWARE-HANDOFF.md`.
