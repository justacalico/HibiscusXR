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

## Live r4=0 crash root cause and wrapper fix

Live logcat shows 239 crashes with the same signature: `pc=0x3dcca`,
`r4=0`, fault `0xfffffd20`, inside `emSpiSensorThreadMain`. `PvrService`
logs show `Set Thread Priority` and `Set Thread Affinity` transactions
completing immediately before each crash.

Static trace of `libCVController.so` shows `emSpiSensorThreadMain`
(`0x3db80`) keeps its context pointer in `r4` (`base+0x92c98`), calls
`SetThreadPriority` at `0x3dc34` and `SetThreadAffinity` at `0x3dc4e`,
then reaches `0x3dcca` (`ldr r3,[r4,r3]`) with `r4=0`.

The two wrappers in `libPvr_UnitySDKCV.so` are tail-call wrappers into
`PvrServiceClient` slots `+0x2c`/`+0x30`, which tail into
`BpPvrService::setThreadPriority`/`setThreadAffinity` in the prebuilt
`libpvrserviceclient.so` (`0xd4c0`/`0xd558`). Those methods construct a
`Parcel` on the stack:

- `setThreadPriority` (`0xd4c0`): `sub sp,#0x70`, `Parcel` at `sp+0x38`,
  canary at `[sp,#0x6c]`, saved `r4` at `sp+0x70`.
- `setThreadAffinity` (`0xd558`): identical layout.

The prebuilt was compiled against an older `libbinder` whose `Parcel` is
`0x34` bytes and writes only offsets `0x00..0x33`. The runtime
`libbinder.so` (`eaab2d1ebc8149330923ef7a5d9ec092`) has a `Parcel` of at
least `0x3c` bytes; its constructor/`initState` writes zero to
`[this+0x38]`, which is the callee's saved `r4` slot. The stack canary
at `sp+0x6c` is untouched, so the epilogue returns normally with `r4=0`.

In the unpatched wrappers, `mov ip,r4` followed by `pop.w` and `bx ip`
(`0x78b4a`/`0x78b96`) restores the caller's `r4` and then tail-calls the
callee, so the callee's zeroed `r4` is returned directly to
`emSpiSensorThreadMain`. Replacing that tail call with `blx r4` before
`pop.w` and returning with `bx lr` makes the callee a normal call: its
result returns in `r0`, the wrapper then restores the caller's saved
`r4`, and the caller sees `r4` intact. Both `libCVController.so`
imports (`_Z17SetThreadPriorityiii`, `_Z17SetThreadAffinityiib`) go
through these two wrappers. The `0x3dcca`/`0x3dccc` run-flag rows are
not restored.

## Target binaries

Stock binaries verified independently (byte patches do not change GNU Build
ID, so SHA-256 and the per-site bytes are checked as well):

| Library | Size | Stock SHA-256 | GNU Build ID |
| --- | ---: | --- | --- |
| `libCVController.so` | 602396 | `dc16ea60c8e8c7812975dcdbe8b6c5b6c334ff5a1b9f14f139b2e3b00adcfef3` | `a85dfb5d616b80d9cbb10a711a545cb74662d2fb` |
| `libPvr_UnitySDKCV.so` | 1070372 | `261d46e39e707fc010d051b5cb6eee9f708406d6e862e660deb2fb9f70747b25` | `6ed98a9dd7147d19f17feb4c12a2212cb652eb31` |

Expected fully patched (13 rows) SHA-256:

| Library | Patched SHA-256 |
| --- | --- |
| `libCVController.so` | `958059eead0352f99e08ea5e7ce58cf6c81b1dff2c2fb3e4306f9de5affa4ad9` |
| `libPvr_UnitySDKCV.so` | `c9fce3e9706b7f1bb34de65385642bf13bc2300d2f7b6543bfc7948da52b4efc` |

`patch_cvservice_libs.sh` preflights both files before writing any bytes,
checks size, GNU Build ID, target bounds and original/replacement bytes, stages
a normalized copy and verifies that normalized whole-file SHA-256, then writes
and re-verifies the SHA-256 and Build ID. Any mismatch exits nonzero; a failed
post-write check restores the backup copy.

## Patch table

| Library | Offset | Original bytes | Original decode/meaning | Replacement bytes | Replacement decode/meaning |
| --- | ---: | --- | --- | --- | --- |
| `libPvr_UnitySDKCV.so` | `0x787d6` | `03 46` | `mov r3, r0` (log argument) | `02 23` | `movs r3, #2` (log argument only) |
| `libPvr_UnitySDKCV.so` | `0x78996` | `ff f7 0b ff` | `bl InitServiceClient` | `00 20 00 bf` | `movs r0, #0; nop` |
| `libPvr_UnitySDKCV.so` | `0x4ba3e` | `ff f7 d7 f8` | `bl UpdateCustomInfoFromVRService` | `00 bf 00 bf` | `nop; nop` |
| `libPvr_UnitySDKCV.so` | `0x78b4a` | `a4 46 bd e8 f0 41 60 47` | `mov ip, r4; pop.w {r4..r8, lr}; bx ip` (tail call) | `a0 47 bd e8 f0 41 70 47` | `blx r4; pop.w {r4..r8, lr}; bx lr` |
| `libPvr_UnitySDKCV.so` | `0x78b96` | `a4 46 bd e8 f0 41 60 47` | `mov ip, r4; pop.w {r4..r8, lr}; bx ip` (tail call) | `a0 47 bd e8 f0 41 70 47` | `blx r4; pop.w {r4..r8, lr}; bx lr` |
| `libCVController.so` | `0x3b800` | `98 47` | `blx r3` | `00 bf` | `nop` |
| `libCVController.so` | `0x3d1f0` | `98 47` | `blx r3` | `00 bf` | `nop` |
| `libCVController.so` | `0x3ee36` | `1f 78` | `ldrb r7, [r3]` | `00 27` | `movs r7, #0` |
| `libCVController.so` | `0x3ee54` | `98 47` | `blx r3` | `00 bf` | `nop` |
| `libCVController.so` | `0x3f200` | `97 f8 00 80` | `ldrb.w r8, [r7]` | `4f f0 01 08` | `mov.w r8, #1` |
| `libCVController.so` | `0x3f856` | `98 47` | `blx r3` | `00 bf` | `nop` |
| `libCVController.so` | `0x3f860` | `98 47` | `blx r3` | `00 bf` | `nop` |
| `libCVController.so` | `0x92aa9` | `01` | data byte (`shouldread_rx`) | `00` | data byte |

### `0x787d6` is log-only

In stock `InitServiceClient` (`0x787b0`), `0x787d6` (`mov r3, r0`) only sets
the register used as the log argument; the real `iServiceLoadOrder` stays in
`r0` and is stored unchanged at `0x787d8`. The replacement `02 23`
(`movs r3, #2`) therefore changes only what is logged. It does not force the
local stub client or the `PvrClientJava` path. Forcing selection would require
`02 20` (`movs r0, #2`), which is not what the script patches. The retained row
is documented as an inert/log-only edit and is not credited with fixing client
selection.

### `0x92aa9` (`600745`) is the verified `shouldread_rx` byte

The script argument `600745` is `0x92aa9`. The stock byte there is `01`; patch
replacement is `00`, so this is the `shouldread_rx` initializer byte. The old
comment named `0x92a69`, which differs by `-0x40`; the stock byte at `0x92a69`
is `0x54`, not `01`. The argument and target byte are correct and the comment
has been corrected to match.

## Removed run-flag patches

The former `0x3dcca` (`e3 58`, `ldr r3, [r4, r3]`) and `0x3dccc` (`1b 78`,
`ldrb r3, [r3]`) rows are not part of the audited table and must not be
re-added. Static control flow in `emSpiSensorThreadMain` (`0x3db80`, called
from the `0x3dbf0` region) is:

```text
0x3dcca  ldr r3, [r4, r3]     ; load run-flag byte address
0x3dccc  ldrb r3, [r3]        ; read run flag
0x3dcce  cmp r3, #0
0x3dcd0  beq.w 0x3e870        ; zero flag -> epilogue exit
```

Replacing `0x3dcca` with `00 23` (`movs r3, #0`) makes `r3` zero regardless of
`r4`, and a following `0x3dccc` replacement `00 23` changes the load to another
`movs r3, #0`. The `cmp`/`beq` then always branches to the epilogue at
`0x3e870` before the worker's main loop runs, so the patched library never
enters the controller radio/pairing/connect/input loop. The two rows were not
in the R13 baseline (`011287c`); `c3c146f` (!276, "恢复控制器配对线程") removed
them and matching audit rows, and `29ca335` (!278) re-added them with stale
comments claiming R13 provenance. The script keeps the 13-row table above.

Removing them restores the r33/!276 behavior. The live `SIGSEGV` at
`0x3dcca` (`r4=0`, fault `0xfffffd20`) is addressed by the two wrapper rows
above (source of the `r4` clobber), not by masking `0x3dcca`/`0x3dccc`.
Static analysis proves the clobber path; hardware validation must still
confirm the worker survives and `RemoteService` stays up after staging.

## Reproduction

Run the static audit from the repository root:

```sh
python3 research/ctrl-6dof/tools/t04a_disasm.py
```

Expected tail:

```text
libPvr_UnitySDKCV.so 0x78b4a: mov ip, r4; pop.w {r4, r5, r6, r7, r8, lr}; bx ip -> blx r4; pop.w {r4, r5, r6, r7, r8, lr}; bx lr
libPvr_UnitySDKCV.so 0x78b96: mov ip, r4; pop.w {r4, r5, r6, r7, r8, lr}; bx ip -> blx r4; pop.w {r4, r5, r6, r7, r8, lr}; bx lr
0x3f200 rejected encoding: ldr r7, [pc, #0x3c0]; lsls r0, r1, #4
0x3f200 corrected encoding: mov.w r8, #1
OK 13 patch entries audited
```

The script also compares its audited offset/byte table against
`patch_cvservice_libs.sh`, so a future edit that desynchronizes the two fails
the audit.

## Verification status

- Static/disassembly: performed with capstone 5.0.7; all 13 target byte
  sequences verified against the stock libraries, and both new replacement
  sequences decode as `blx r4; pop.w {r4, r5, r6, r7, r8, lr}; bx lr`.
- Shell syntax: `bash -n system/tools/build/patch_cvservice_libs.sh` passes.
- Patch application: run against isolated copies of the stock libraries and
  verified with SHA-256/Build ID and re-run idempotency:
  `libCVController.so` -> `958059eead0352f99e08ea5e7ce58cf6c81b1dff2c2fb3e4306f9de5affa4ad9`,
  `libPvr_UnitySDKCV.so` -> `c9fce3e9706b7f1bb34de65385642bf13bc2300d2f7b6543bfc7948da52b4efc`;
  the second run reports both libraries already patched.
- Device boot and controller regression: not run in this environment (device
  offline at last check); hardware validation is still required.

## Hardware gates

The corrected `0x3f200` patch is intended to skip `emSLPIThreadMain`, which
calls `g_setEnable` without a null guard on this stack. Hardware validation
still has to prove that skipping that thread does not remove a needed sensor
path on a fully populated stock service environment. The `0x3f200` guard is
the first of three lazy-init sites (`0x3f246` and `0x3f28c` have the same guard
pattern), so the corrected patch only changes the first path.

For the `r4` crash fix, hardware validation must prove that after staging:

- `emSpiSensorThreadMain` stays alive for more than 30 s without a `0x3dcca`
  tombstone (`r4=0`, `0xfffffd20`).
- UI pairing and physical `Trigger` + Pico `Home` pairing complete.
- Slot connection and controller input evidence persist.

Other tail-call wrappers in `libPvr_UnitySDKCV.so` share the same shape and
could clobber `r4` for other callers, but `libCVController.so` only imports
`SetThreadPriority` and `SetThreadAffinity`; no other wrapper rows were added
without a confirmed call path.

## Rollback

The staging script is idempotent and validates the original bytes before
writing. Roll back source changes by reverting the script, audit and disasm
tool together. For an already staged image, restore pristine stock libraries
from the upstream archive and run the staging step again.
