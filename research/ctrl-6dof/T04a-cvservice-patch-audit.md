# T04a CVService byte patch audit

## Scope

Audit of `system/tools/build/patch_cvservice_libs.sh` and the byte edits it
applies to staged copies of the stock CVService native libraries. The script
runs only while staging an image. No proprietary library is committed and no
device runtime behavior changes until a newly staged image is flashed.

## Finding

The `0x3f200` replacement was the only encoding that contradicted its own
comment and intended control-flow change.

Intended replacement: `mov.w r8, #1`, so the branch that spawns
`emSLPIThreadMain` is skipped. The old replacement bytes were:

```text
f0 4f 08 01
```

Decoded as little-endian Thumb-2, those bytes are not `mov.w r8, #1`:

```text
ldr r7, [pc, #0x3c0]
lsls r0, r1, #4
```

The corrected bytes are:

```text
4f f0 01 08
```

Capstone decodes them as:

```text
mov.w r8, #1
```

Two comments were also stale:

- `0x3b800`: bytes `98 47` decode as `blx r3`, not `blx r0`.
- `0x3ee36`: bytes `1f 78` decode as `ldrb r7, [r3]`, not `ldrb r7, [r7]`.

## Patch table

| Library | Offset | Original bytes | Original decode/meaning | Replacement bytes | Replacement decode/meaning |
| --- | ---: | --- | --- | --- | --- |
| `libPvr_UnitySDKCV.so` | `0x787d6` | `03 46` | `mov r3, r0` | `02 23` | `movs r3, #2` |
| `libPvr_UnitySDKCV.so` | `0x78996` | `ff f7 0b ff` | `bl InitServiceClient` | `00 20 00 bf` | `movs r0, #0; nop` |
| `libCVController.so` | `0x3b800` | `98 47` | `blx r3` | `00 bf` | `nop` |
| `libCVController.so` | `0x3d1f0` | `98 47` | `blx r3` | `00 bf` | `nop` |
| `libCVController.so` | `0x3ee36` | `1f 78` | `ldrb r7, [r3]` | `00 27` | `movs r7, #0` |
| `libCVController.so` | `0x3ee54` | `98 47` | `blx r3` | `00 bf` | `nop` |
| `libCVController.so` | `0x3f200` | `97 f8 00 80` | `ldrb.w r8, [r7]` | `4f f0 01 08` | `mov.w r8, #1` |
| `libCVController.so` | `0x3f856` | `98 47` | `blx r3` | `00 bf` | `nop` |
| `libCVController.so` | `0x3f860` | `98 47` | `blx r3` | `00 bf` | `nop` |
| `libCVController.so` | `0x92aa9` in use, `0x92a69` in the old comment | `01` | data byte | `00` | data byte |
| `libPvr_UnitySDKCV.so` | `0x4ba3e` | `ff f7 d7 f8` | service config call | `00 bf 00 bf` | `nop; nop` |

## Removed run-flag patches

The former `0x3dcca` and `0x3dccc` edits forced the `emSpiSensorThreadMain`
run flag to zero. The thread checks that flag at the top of its main loop and
branches directly to its epilogue when it is zero, so the patched library
never entered the loop that handles controller radio traffic, pairing,
connect state, EEPROM access, and NDI setup. The old justification that `r4`
was zeroed is also inconsistent with the function prologue, which initializes
`r4` as the PIC/GOT base before the read. Those two edits are removed rather
than preserved as inert audit rows.

## Unresolved offset disagreement

The old comment names `0x92a69`, while the patch script passes decimal
`600745`, which is `0x92aa9`. These differ by `+0x40`:

```text
0x92aa9 - 0x92a69 = 0x40
```

This audit does not move the patch. The active `0x92aa9` argument is kept
unchanged until a pristine stock library dump can establish which byte is the
`shouldread_rx` initializer. The script now carries an explicit warning beside
that patch.

## Reproduction

Run the static audit from the repository root:

```sh
python3 research/ctrl-6dof/tools/t04a_disasm.py
```

Expected tail:

```text
0x3f200 rejected encoding: ldr r7, [pc, #0x3c0]; lsls r0, r1, #4
0x3f200 corrected encoding: mov.w r8, #1
OK 11 patch entries audited
```

The script also compares its audited offset/byte table against
`patch_cvservice_libs.sh`, so a future edit that desynchronizes the two fails
the audit.

## Verification status

- Static/disassembly: performed with capstone 5.0.7.
- Shell syntax: `bash -n system/tools/build/patch_cvservice_libs.sh` passes.
- Patch application against proprietary libraries: not run in this tree because
  those libraries are absent.
- Device boot and controller regression: not run.

## Hardware gates

The corrected `0x3f200` patch is intended to skip `emSLPIThreadMain`, which
calls `g_setEnable` without a null guard on this stack. Hardware validation
still has to prove that skipping that thread does not remove a needed sensor
path on a fully populated stock service environment.

The `0x92a69` versus `0x92aa9` question remains a hard gate before treating
the `shouldread_rx` byte edit as fully audited.

## Rollback

The staging script is idempotent and validates the original bytes before
writing. Roll back source changes by reverting the script. For an already
staged image, restore pristine stock libraries from the upstream archive and
run the staging step again.
