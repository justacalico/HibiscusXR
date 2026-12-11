# T04b controller firmware and protocol audit

## Scope

Static audit of the controller firmware and transport evidence available to
the ctrl-6dof work. This report is documentation only. It does not include
firmware, proprietary binaries, SPI or GPIO changes, kernel changes,
device-tree changes, or a replacement wire protocol.

## Hardware architecture recorded

The CV2 controller evidence describes three separate processing units in each
controller:

1. Nordic BK3431Q, responsible for BLE transport and firmware update access.
2. STM32, responsible for local sensor reading and sensor fusion work.
3. NDI electromagnetic tracking module, responsible for the EM side of the
   6DoF pipeline.

The exact split of fusion work between the STM32, NDI module, headset-side
`libNDIExec`, and `lib6DofFusion` is not established by the evidence currently
in the public tree.

## Finch2 BLE transport

The Finch2 transport uses a Nordic UART style service:

- service `fff0`
- TX/RX characteristics in the `fff1`/`fff2` area
- fixed 20 byte frames
- CRC8 calculated over bytes `[0..18]`, leaving byte 19 for the checksum
- `0xA8` command replies for the command path

Only the key-byte extraction side is documented by the available evidence.
The following are not established:

- IMU/EM payload layout
- complete `fff2` command opcode table
- fragmentation or reassembly rules beyond the fixed 20 byte frame shape
- Nordic-to-STM32/NDI SPI tunnel framing
- flow control and retransmit behavior

Do not implement a guessed replacement protocol from this partial shape.

## Firmware update path

The Nordic OAD flow and its version gates are documented in the decompiled
application evidence. STM32 and NDI updates are proxied through the Nordic
side using its SPI tunnel. That means a controller firmware update is not a
single homogeneous image flash; each target has its own version and delivery
constraints.

The exact image format, rollback behavior, and failure recovery of the STM32
and NDI payloads remain blocked on firmware images or captures that are not
in this repository.

## FPGA image writer

The stock `w25q_write_bin` executable writes `/data/media/0/top_level_bitmap.bin`
to `/dev/w25q`. Strings and imported calls in the recovered binary show a
write followed by a check phase, but the check reads and compares only five
BCD date bytes:

```text
dest:month:[0x%x,0x%x,0x%x] date:[0x%x,0x%x]
res :month:[0x%x,0x%x,0x%x] date:[0x%x,0x%x]
```

No full-image CRC, byte compare, or bitstream hash verification is visible in
that evidence. Treat the stock success string as a narrow verification result,
not proof that the whole FPGA image was written correctly.

Related local evidence:

- `research/notes/09a_ndi_files.log`
- `research/notes/09b_ndi_scripts.log`
- `research/notes/10_ndi_firmware.log`
- `research/notes/12_w25q.log`

## Non-goals misidentified during the audit

`hid_command.cpp` and `bt_hidl.cpp` are not controller protocol
implementations for this path. They must not be used as evidence for the CV2
controller frame format.

## Proprietary blocker

The decoding and fusion libraries are proprietary and absent from the public
archive:

- `libHummingBird`
- `libdecode-jni`
- `libNDIExec`
- `lib6DofFusion`

Firmware payloads for the controller MCUs are also absent. The exact sensor
frame and command table therefore remain blocked on at least one of:

1. a stock binary dump with enough symbols or string context to reconstruct
   the frame parser,
2. a BLE capture of controller traffic during key, IMU, connect, disconnect,
   and update events,
3. an SPI capture between the Nordic, STM32, and NDI components,
4. manufacturer documentation.

## Verification status

- Static source and decompiled-application review: performed.
- Firmware extraction, flashing, or modification: not performed.
- BLE or SPI capture: not performed.
- Hardware operation: not performed.

## Risk and rollback

This report adds no runtime code. Revert by deleting
`research/ctrl-6dof/T04b-controller-fw-protocol-audit.md`.

The primary risk is accidental implementation from incomplete evidence. Any
future protocol work must be traceable to a capture or binary parser, not to
the partial summary in this report.
