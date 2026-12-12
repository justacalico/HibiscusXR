# T04b controller firmware and protocol audit

## Scope

Static audit of the controller firmware and transport evidence available to
the ctrl-6dof work. This report is documentation only. It does not include
firmware, proprietary binaries, SPI or GPIO changes, kernel changes,
device-tree changes, or a replacement wire protocol.

## Hardware architecture recorded

The CV2 controller evidence describes three separate processing units in each
controller:

1. Beken BK3431Q, responsible for BLE transport and firmware update access.
2. STM32, responsible for local sensor reading and controller-side processing.
3. NDI electromagnetic tracking module, responsible for the EM side of the
   6DoF pipeline.

The exact split of fusion work between the STM32, NDI module, headset-side
`libNDIExec`, and `lib6DofFusion` is not established by the evidence currently
in the public tree.

## Finch2 BLE transport

The Finch2 transport uses service `fff0`. The host writes commands to `fff2`
and the controller sends notifications on `fff1`. Notifications are fixed 20
byte frames with CRC8 calculated over bytes `[0..18]`, leaving byte 19 for the
checksum. A frame starting with `0xA8` is a command reply; the subcommand is
byte 2.

Documented reply subcommands include:

- `0x02` to `0x05`: four 16 byte magnetometer calibration chunks
- `0x06`: acknowledgement
- `0x07` to `0x09`: three gyroscope calibration chunks
- `0x0d`: BLE MAC, reversed
- `0x0e` and `0x0f`: serial-number chunks
- `0x10`: factory-calibration data
- `0x11`: temperature as `(u16be / 326.8) + 25.0`
- `0x12` and `0x13`: version strings and stack/application versions
- `0x14`: degrees-of-freedom state
- `0x15` and `0x16`: temperature and gyroscope Y offset data
- `0x17`: hardware version and product string
- `0xf0` to `0xf3`: calibration control and multi-frame blobs

Any frame not starting with `0xA8` is treated as a sensor frame by the stock
application path. The documented key-byte extraction is:

```text
X = (b[16] << 1) | (b[15] >> 7)         9-bit touchpad X
Y =  b[17] | ((b[18] & 1) ? 256 : 0)    9-bit touchpad Y
b[18] bit1 -> R, bit2 -> S, bit3 -> T,
      bit4 -> U, bit5 -> V, bits6-7 -> W
```

The semantic mapping of `R` through `W` to physical buttons is not proven by
the available evidence. The IMU/EM payload layout in the same frame is also
unknown.

The following are not established:

- IMU/EM payload offsets, scaling, endianness, or sample semantics
- complete `fff2` command opcode table
- fragmentation or reassembly rules beyond the fixed 20 byte frame shape
- BK3431Q-to-STM32/NDI SPI tunnel framing
- flow control and retransmit behavior

Do not implement a guessed replacement protocol from this partial shape.

## Headset EM and fusion path

The controllers are not self-contained 6DoF devices. The headset-side path
recorded in the existing evidence is:

1. the headset NDI FPGA exposes samples through the Qualcomm SSC/QMI path as
   sensor type `ndi_fpga`,
2. `libNDIExec` consumes the EM samples,
3. `lib6DofFusion` combines EM pose, controller IMU data, and head pose,
4. `libCVController` writes the resulting fixed and fused poses into
   `CtrlShareMem`.

Prior device notes report that the EM reader expects `/dev/spidev2.0` and a
GPIO sysfs node that are absent in the kernel/device-tree state being
investigated. Raw controller IMU traffic was still observed on another SPI
node, but the EM/fusion threads did not run. That evidence explains sentinel
pose publication; it does not prove that adding the missing nodes alone is
sufficient, because FPGA firmware, coil calibration, and the rest of the EM
chain may still be absent.

## Firmware update path

BK3431Q firmware uses the TI OAD-style service `f000ffc0`, identify
characteristic `f000ffc1`, and block characteristic `f000ffc2`. The host
writes a 16 byte image header first, then writes 18 byte packets containing a
little-endian block number and 16 payload bytes. Application and stack images
have separate magic values and version gates.

STM32 and NDI updates are proxied through the BK3431Q using its SPI tunnel.
That means a controller firmware update is not a single homogeneous image
flash; each target has its own version and delivery constraints. The
exact SPI tunnel framing, image formats, rollback behavior, and failure
recovery of the STM32 and NDI payloads remain blocked on firmware images or
captures that are not in this repository.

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
3. an SPI capture between the BK3431Q, STM32, and NDI components,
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
