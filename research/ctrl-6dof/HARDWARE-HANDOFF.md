# Hardware handoff procedure

This is a proposed procedure, not an executed hardware result. Run it only on
a test device. Commands that start services or send broadcasts change runtime
state even though they do not write the shared-memory file.

## Safety rules

1. Do not flash firmware.
2. Do not run `w25q_write_bin`.
3. Do not write `/dev/w25q`, SPI nodes, GPIO nodes, or controller firmware
   paths.
4. Do not edit proprietary binaries on the device.
5. Do not copy proprietary libraries or firmware into the public repository.
6. Prefer `cat`, `dd` only when read-only, `getprop`, `ls`, `logcat`, and the
   read-only diagnostic CLI.
7. Record exact build fingerprints and image versions before testing.
8. Treat every broadcast or service restart as a runtime manipulation and
   write down when it was sent.

## Capture layout

Create one directory per device run:

```text
captures/
  YYYYMMDD-hhmm-device-build/
    manifest.txt
    props.txt
    logcat-boot.txt
    ctrlshare/
      empty.bin
      left-connected.bin
      right-connected.bin
      both-connected.bin
      left-untracked.bin
      right-untracked.bin
      disconnected.bin
      midwrite-candidate.bin
    diag/
      empty.json
      left-connected.json
      right-connected.json
      both-connected.json
      disconnected.json
    events/
      connect.txt
      disconnect.txt
      broadcast.txt
      service-restart.txt
    monado/
      xrtest.txt
      interaction-profiles.txt
    stock/
      README.txt
      SHA256SUMS
```

Binary captures are small enough to inspect, but do not commit captures that
contain serial numbers, calibration data, or other device-identifying values
without reviewing them first.

## Baseline identity

```sh
adb shell getprop ro.product.model
adb shell getprop ro.product.device
adb shell getprop ro.build.display.id
adb shell getprop ro.build.fingerprint
adb shell getprop persist.hibiscus.version 2>/dev/null
```

Store the output in `manifest.txt` and `props.txt`.

## Stock library evidence

Before testing a patched image, record the untouched CVService library bytes
needed by the T04a audit. Keep proprietary binaries outside the public
repository; only hashes and small byte excerpts belong in evidence notes.

```sh
adb shell ls -l /system/priv-app/CVService/lib/arm/
adb pull /system/priv-app/CVService/lib/arm/libCVController.so stock/
adb pull /system/priv-app/CVService/lib/arm/libPvr_UnitySDKCV.so stock/
sha256sum stock/libCVController.so stock/libPvr_UnitySDKCV.so \
  > stock/SHA256SUMS
```

Capture the regions around the corrected instruction and both sides of the
unresolved `0x92a69`/`0x92aa9` offset disagreement:

```sh
adb shell 'od -A x -t x1 -j 258544 -N 32 /system/priv-app/CVService/lib/arm/libCVController.so'
adb shell 'od -A x -t x1 -j 600720 -N 96 /system/priv-app/CVService/lib/arm/libCVController.so'
```

Do not change the active patch offset from these bytes alone. Resolve the
`shouldread_rx` reference with a disassembler or other stock-binary evidence
first.

## Read-only sharemem captures

Pull individual snapshots with `cat`:

```sh
adb shell cat /sdcard/CtrlShareMem > ctrlshare/both-connected.bin
```

Then decode locally:

```sh
python3 drivers/pn2/diag/tests/run_tests.py
cc -std=c99 -O2 -Wall -Wextra \
  -Iapplications/vrhome/src/input \
  drivers/pn2/diag/pn2_ctrl_diag.c \
  applications/vrhome/src/input/ctrl_state.c \
  -o /tmp/pn2_ctrl_diag -pthread -lm
/tmp/pn2_ctrl_diag --file ctrlshare/both-connected.bin --json \
  > diag/both-connected.json
```

For an on-device diagnostic binary, follow the NDK build commands in
`drivers/pn2/diag/README.md`, push the binary to `/data/local/tmp`, and run it
with `--path /sdcard/CtrlShareMem`.

## T05 capture matrix

Capture each state at least three times. Keep the controller still for parked
captures and move it for active captures.

| Capture | Setup | Questions |
| --- | --- | --- |
| `empty.bin` | No controller ever linked after boot. | Are blocks zero while flags flap? |
| `left-connected.bin` | Only left connected and reporting input. | Which fields differ from empty? |
| `right-connected.bin` | Only right connected and reporting input. | Same checks for right. |
| `both-connected.bin` | Both connected. | Are slots independent? |
| `left-untracked.bin` | Left connected but tracking lost or occluded. | Is fused pose sentinel-shaped and what is `status`? |
| `right-untracked.bin` | Right connected but tracking lost or occluded. | Same checks for right. |
| `disconnected.bin` | Controller disconnected after being connected. | Does stale data remain? Do flags keep flapping? |
| `midwrite-candidate.bin` | Repeated snapshots during active writes. | Can a reader observe `WRITING`? |

For every capture record:

- wall-clock time
- controller battery shown by settings
- whether the controller was moving
- whether the settings UI still showed it connected
- whether an OpenXR app was running
- logcat lines around connect, disconnect, or service restart

## Writer liveness check

Before restarting anything, run the on-device diagnostic against the live
file:

```sh
adb shell /data/local/tmp/pn2_ctrl_diag \
  --path /sdcard/CtrlShareMem --probe --json
```

An edge means the writer touched the file during the probe window. A quiet
result means no write edge was caught; repeat it after several seconds before
treating the writer as dead because scheduling can delay a probe. Record the
output in `diag/` and the interpretation in `events/connect.txt`.

## Writer-start experiment

Only if the writer is dead, and only after recording that state, the existing
research notes say the stock pipeline can be started with:

```sh
adb shell su -c 'am broadcast \
  -a com.picovr.picovrlib.cv.broadcast.start.thread \
  --ei HeadTrackMode 1 --ei CtrlerTrackMode 1'
```

Do not repeat this command against a live channel. Existing writer research
says every start first stops a live thread, so repeated broadcasts can cause a
full reinitialization. Record the exact time and result in
`events/broadcast.txt`.

## OpenXR binding runtime check

Build and install the test application only after the host and image builds
are verified. Capture:

```sh
adb shell logcat -v brief > monado/xrtest.txt
```

The expected evidence is listed in
`T10a-pinned-monado-openxr-audit.md`: extension visibility, profile
suggestion result, current interaction profile, successful actions, and
per-action failures for touch or haptics.

## Hardware result template

Append one file per completed run under the capture directory:

```text
result:
  ticket:
  state:
  device build:
  image commit:
  exact commands:
  capture files:
  unexpected behavior:
  next action:
```

Do not mark a ticket `VERIFIED ON HARDWARE` in `TRACKER.md` without this
record.
