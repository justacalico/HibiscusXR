# Controller Native Fix — Final Review

Date: 2026-12-20

Branch: `fix/controller-pairing-regression`

Commit subject: `fix: correct CVService thread-priority and affinity wrappers`

This is the final focused review before publishing the merge request. The
implementation is frozen: no additional native patches, rebases, or history
rewrites were performed during the review. The changes are limited to the two
CVService thread-wrapper rows, the matching audit tool/table, the audit
documentation, and this review file.

## Follow-up publication provenance (2026-12-20)

This section records the follow-up publication branch. The original review
metadata above (`Branch: fix/controller-pairing-regression`, base
`30703439978d5062f1a7b2ced11cc45ab8a26623`, pre-commit HEAD
`de2bf2b3225cf71023f84c2a1a4a6a14fdc8697c`) and the ancestry table in
section 5 are historical details of the original implementation commit
`7c02814`; they are preserved unchanged below.

| Item | Value |
| --- | --- |
| Follow-up branch | `fix/cvservice-wrapper-r4` |
| Follow-up base (`origin/main`) | `ae63b413d8d8c09e7855ba39d40fa05e8887a057` (`prealpha-v2026.12.17-r35`) |
| Original implementation commit | `7c02814b320712d6744234844519fcd8971d27ac` (parent `de2bf2b3225cf71023f84c2a1a4a6a14fdc8697c`, branch `fix/controller-pairing-regression`) |
| Cherry-picked commit | `5488f8efad8c4d47bbeff5fdb13a5240191f1d5a` (`git cherry-pick -x 7c02814...`, parent `ae63b413d8d8c09e7855ba39d40fa05e8887a057`) |
| Merge base with `origin/main` | `ae63b413d8d8c09e7855ba39d40fa05e8887a057` |
| !279 commits already upstream | `ab48a15`, `50daca1`, `de2bf2b` are ancestors of `origin/main` via merge `0731260fbde34707382d2757e9efca903664ea65`; this branch does not re-apply them |
| Publication state | Local only; not pushed, no MR created, existing fork untouched |

The cherry-pick applied cleanly with no conflicts and no rebase. This
provenance section was added by a subsequent documentation commit on
`fix/cvservice-wrapper-r4`; the cherry-picked commit and the original
implementation commit remain unchanged.

## 1. Patch-length discrepancy resolution

The earlier description of the new rows as "7-byte rows" was a counting error
in the narrative. The actual Thumb instruction sequences and the implemented
patch table are **8 bytes** on both the original and replacement sides:

- `mov ip, r4` = 2 bytes (`a4 46`)
- `pop.w {r4..r8, lr}` = 4 bytes (`bd e8 f0 41`)
- `bx ip` = 2 bytes (`60 47`)
- Total original = 2 + 4 + 2 = 8 bytes
- Replacement: `blx r4` = 2 bytes (`a0 47`), `pop.w {r4..r8, lr}` = 4 bytes
  (`bd e8 f0 41`), `bx lr` = 2 bytes (`70 47`)
- Total replacement = 8 bytes

No implementation change was needed or made for this discrepancy. The
script's `hex_width` check and the audit tool both enforce equal old/new
widths and already accepted the 8-byte sequences.

### `libPvr_UnitySDKCV.so @ 0x78b4a` (`SetThreadPriority`)

| Property | Value |
| --- | --- |
| Function | `_Z17SetThreadPriorityiii` (`0x78b28`) |
| File offset | `0x00078b4a` (decimal `494410`) |
| Virtual address | `0x00078b4a` (`.text`: `sh_addr=0x36010`, `sh_offset=0x36010`) |
| Original bytes | `a4 46 bd e8 f0 41 60 47` |
| Original length | 8 bytes |
| Replacement bytes | `a0 47 bd e8 f0 41 70 47` |
| Replacement length | 8 bytes |
| Original decode | `mov ip, r4; pop.w {r4, r5, r6, r7, r8, lr}; bx ip` |
| Replacement decode | `blx r4; pop.w {r4, r5, r6, r7, r8, lr}; bx lr` |

Surrounding stock disassembly:

```text
00078b44: 0368         ldr      r3, [r0]
00078b46: dc6a         ldr      r4, [r3, #0x2c]
00078b48: 2b46         mov      r3, r5
00078b4a: a446         mov      ip, r4
00078b4c: bde8f041     pop.w    {r4, r5, r6, r7, r8, lr}
00078b50: 6047         bx       ip
```

Surrounding patched disassembly:

```text
00078b44: 0368         ldr      r3, [r0]
00078b46: dc6a         ldr      r4, [r3, #0x2c]
00078b48: 2b46         mov      r3, r5
00078b4a: a047         blx      r4
00078b4c: bde8f041     pop.w    {r4, r5, r6, r7, r8, lr}
00078b50: 7047         bx       lr
```

### `libPvr_UnitySDKCV.so @ 0x78b96` (`SetThreadAffinity`)

| Property | Value |
| --- | --- |
| Function | `_Z17SetThreadAffinityiib` (`0x78b74`) |
| File offset | `0x00078b96` (decimal `494486`) |
| Virtual address | `0x00078b96` (`.text`: `sh_addr=0x36010`, `sh_offset=0x36010`) |
| Original bytes | `a4 46 bd e8 f0 41 60 47` |
| Original length | 8 bytes |
| Replacement bytes | `a0 47 bd e8 f0 41 70 47` |
| Replacement length | 8 bytes |
| Original decode | `mov ip, r4; pop.w {r4, r5, r6, r7, r8, lr}; bx ip` |
| Replacement decode | `blx r4; pop.w {r4, r5, r6, r7, r8, lr}; bx lr` |

Surrounding stock disassembly:

```text
00078b90: 0368         ldr      r3, [r0]
00078b92: 1c6b         ldr      r4, [r3, #0x30]
00078b94: 2b46         mov      r3, r5
00078b96: a446         mov      ip, r4
00078b98: bde8f041     pop.w    {r4, r5, r6, r7, r8, lr}
00078b9c: 6047         bx       ip
```

Surrounding patched disassembly:

```text
00078b90: 0368         ldr      r3, [r0]
00078b92: 1c6b         ldr      r4, [r3, #0x30]
00078b94: 2b46         mov      r3, r5
00078b96: a047         blx      r4
00078b98: bde8f041     pop.w    {r4, r5, r6, r7, r8, lr}
00078b9c: 7047         bx       lr
```

### Semantics preserved

Both wrappers now restore the stack frame after the callee returns instead of
tail-calling through `ip`:

- `blx r4` calls the `PvrServiceClient` vtable target in `r4` with the
  prepared argument registers and sets `lr` to the instruction after the call
  (`0x78b4c` / `0x78b98`, Thumb bit set).
- The callee returns normally to the wrapper. Its return value in `r0` is
  preserved; its `r4` clobber no longer reaches the caller.
- `pop.w {r4, r5, r6, r7, r8, lr}` restores all callee-saved registers and
  the caller's `lr`, and restores `sp` to its entry value.
- `bx lr` returns to the original caller with the callee's `r0`.
- The stack remains 8-byte aligned at the `blx r4` call: the wrapper pushes
  six registers (24 bytes, a multiple of 8) before calling.
- The `InitServiceClient` failure paths (`cbz` -> `LogWithFileTag` -> `r0=-1`
  -> `pop.w {r4..r8, pc}`) are unchanged.

## 2. Changed files and purpose

| File | Status | Purpose |
| --- | --- | --- |
| `system/tools/build/patch_cvservice_libs.sh` | modified | Adds the two 8-byte wrapper rows, updates `libPvr_UnitySDKCV.so` expected patched SHA-256, documents the r4 clobber root cause and confirms no `0x3dcca`/`0x3dccc` rows. |
| `research/ctrl-6dof/tools/t04a_disasm.py` | modified | Adds the same two rows to the audited table so it must exactly match the shell script's `PATCHES` table. |
| `research/ctrl-6dof/T04a-cvservice-patch-audit.md` | modified | Documents the wrapper fix, root cause, 13-row table/hash, verification status, and hardware gates. |
| `CONTROLLER_NATIVE_FIX_FINAL_REVIEW.md` | new | This final review record. |

No other files are changed or untracked. `research/ctrl-6dof/BUILD-AND-TEST.md`
already expected `OK 13 patch entries audited` and did not require modification.

## 3. Native-fix verification checklist

- Both wrapper changes are present in the script at rows
  `libPvr_UnitySDKCV.so|494410|...` and `libPvr_UnitySDKCV.so|494486|...`,
  and in the audit tool at the same offsets.
- The script verifies the exact original 8-byte sequence at each site before
  staging (`original bytes verified` for both `494410` and `494486`).
- Expected patched SHA-256 in `stock_meta` is
  `c9fce3e9706b7f1bb34de65385642bf13bc2300d2f7b6543bfc7948da52b4efc`; the
  actual patched image matches it.
- Repeated application is safe: the second run reports every site
  `already patched`, verifies size/Build ID/SHA-256, prints
  `done (already patched)`, and exits 0.
- Both obsolete run-flag rows (`0x3dcca` at decimal 253130, `0x3dccc` at
  decimal 253132) remain absent from the script; `t04a_disasm.py` keeps them
  in its `REMOVED` list and fails if they reappear.
- The valid `0x3f200` correction remains intact:
  `97 f8 00 80` -> `4f f0 01 08` (`ldrb.w r8, [r7]` -> `mov.w r8, #1`).
- Patch failures propagate: `set -euo pipefail`, `fatal` exits 1, `write_hex`
  is checked with `|| fatal`, preflight checks size/Build ID/bytes/normalized
  SHA-256, post-write checks SHA-256 and Build ID, and the EXIT trap restores
  an active backup on a non-zero exit. A negative test with a corrupted
  original byte at `0x78b4a` exited 1 with the expected `FAIL` message and
  left the target file unchanged.
- `t04a_disasm.py` parses the actual script table and requires exact equality
  with its own audited table; it exits 0 with `OK 13 patch entries audited`.

## 4. Static verification output

### Stock and patched library hashes / Build IDs

| Library | Size | Stock SHA-256 | Patched SHA-256 | GNU Build ID (unchanged) |
| --- | ---: | --- | --- | --- |
| `libCVController.so` | 602396 | `dc16ea60c8e8c7812975dcdbe8b6c5b6c334ff5a1b9f14f139b2e3b00adcfef3` | `958059eead0352f99e08ea5e7ce58cf6c81b1dff2c2fb3e4306f9de5affa4ad9` | `a85dfb5d616b80d9cbb10a711a545cb74662d2fb` |
| `libPvr_UnitySDKCV.so` | 1070372 | `261d46e39e707fc010d051b5cb6eee9f708406d6e862e660deb2fb9f70747b25` | `c9fce3e9706b7f1bb34de65385642bf13bc2300d2f7b6543bfc7948da52b4efc` | `6ed98a9dd7147d19f17feb4c12a2212cb652eb31` |

Patched `libPvr_UnitySDKCV.so` differs from stock only in the expected patch
byte runs: `0x4ba3e-0x4ba41`, `0x787d6-0x787d7`, `0x78996-0x78999`,
`0x78b4a-0x78b4b`, `0x78b50`, `0x78b96-0x78b97`, `0x78b9c`.
Patched `libCVController.so` differs only at its 8 patch rows.

### `bash -n system/tools/build/patch_cvservice_libs.sh`

```text
(no output; exit 0)
```

### `python research/ctrl-6dof/tools/t04a_disasm.py`

```text
libPvr_UnitySDKCV.so 0x787d6: mov r3, r0 -> movs r3, #2
libPvr_UnitySDKCV.so 0x78996: bl #0x787b0 -> movs r0, #0; nop
libCVController.so 0x3b800: blx r3 -> nop
libCVController.so 0x3d1f0: blx r3 -> nop
libCVController.so 0x3ee36: ldrb r7, [r3] -> movs r7, #0
libCVController.so 0x3ee54: blx r3 -> nop
libCVController.so 0x3f200: ldrb.w r8, [r7] -> mov.w r8, #1
libCVController.so 0x3f856: blx r3 -> nop
libCVController.so 0x3f860: blx r3 -> nop
libCVController.so 0x92aa9: data 01 -> 00
libPvr_UnitySDKCV.so 0x4ba3e: bl #0x4abf0 -> nop; nop
libPvr_UnitySDKCV.so 0x78b4a: mov ip, r4; pop.w {r4, r5, r6, r7, r8, lr}; bx ip -> blx r4; pop.w {r4, r5, r6, r7, r8, lr}; bx lr
libPvr_UnitySDKCV.so 0x78b96: mov ip, r4; pop.w {r4, r5, r6, r7, r8, lr}; bx ip -> blx r4; pop.w {r4, r5, r6, r7, r8, lr}; bx lr
0x3f200 rejected encoding: ldr r7, [pc, #0x3c0]; lsls r0, r1, #4
0x3f200 corrected encoding: mov.w r8, #1
OK 13 patch entries audited
```

Exit code: 0.

### Isolated patch application (fresh stock copies)

First run:

```text
  libCVController.so @243712 original bytes verified
  libCVController.so @250352 original bytes verified
  libCVController.so @257590 original bytes verified
  libCVController.so @257620 original bytes verified
  libCVController.so @258560 original bytes verified
  libCVController.so @260182 original bytes verified
  libCVController.so @260192 original bytes verified
  libCVController.so @600745 original bytes verified
  libCVController.so stock image verified (size, Build ID, SHA-256)
  libPvr_UnitySDKCV.so @493526 original bytes verified
  libPvr_UnitySDKCV.so @493974 original bytes verified
  libPvr_UnitySDKCV.so @309822 original bytes verified
  libPvr_UnitySDKCV.so @494410 original bytes verified
  libPvr_UnitySDKCV.so @494486 original bytes verified
  libPvr_UnitySDKCV.so stock image verified (size, Build ID, SHA-256)
  libCVController.so patched and verified (958059eead0352f99e08ea5e7ce58cf6c81b1dff2c2fb3e4306f9de5affa4ad9)
  libPvr_UnitySDKCV.so patched and verified (c9fce3e9706b7f1bb34de65385642bf13bc2300d2f7b6543bfc7948da52b4efc)
done
```

Exit code: 0.

Second run (idempotency):

```text
  libCVController.so @243712 already patched
  libCVController.so @250352 already patched
  libCVController.so @257590 already patched
  libCVController.so @257620 already patched
  libCVController.so @258560 already patched
  libCVController.so @260182 already patched
  libCVController.so @260192 already patched
  libCVController.so @600745 already patched
  libCVController.so already patched (size, Build ID, SHA-256 verified)
  libPvr_UnitySDKCV.so @493526 already patched
  libPvr_UnitySDKCV.so @493974 already patched
  libPvr_UnitySDKCV.so @309822 already patched
  libPvr_UnitySDKCV.so @494410 already patched
  libPvr_UnitySDKCV.so @494486 already patched
  libPvr_UnitySDKCV.so already patched (size, Build ID, SHA-256 verified)
done (already patched)
```

Exit code: 0.

### Negative failure-propagation test

Corrupted byte at `0x78b4a` (`a4` -> `a5`) in an isolated copy:

```text
  libCVController.so @243712 original bytes verified
  libCVController.so @250352 original bytes verified
  libCVController.so @257590 original bytes verified
  libCVController.so @257620 original bytes verified
  libCVController.so @258560 original bytes verified
  libCVController.so @260182 original bytes verified
  libCVController.so @260192 original bytes verified
  libCVController.so @600745 original bytes verified
  libCVController.so stock image verified (size, Build ID, SHA-256)
  libPvr_UnitySDKCV.so @493526 original bytes verified
  libPvr_UnitySDKCV.so @493974 original bytes verified
  libPvr_UnitySDKCV.so @309822 original bytes verified
FAIL libPvr_UnitySDKCV.so @494410: expected 'a4 46 bd e8 f0 41 60 47' or 'a0 47 bd e8 f0 41 70 47', found 'a5 46 bd e8 f0 41 60 47'
```

Exit code: 1. Failed target SHA-256 unchanged: `True`.

## 5. Git ancestry

| Item | Value |
| --- | --- |
| Current branch | `fix/controller-pairing-regression` |
| Official upstream remote | `origin` — `https://gitlab.com/neosalsa/HibiscusXR.git` |
| Fork remote | `fork` — `https://gitlab.com/indiveengamer/HibiscusXR.git` |
| Approved integration target | `neosalsa/HibiscusXR:main` (`origin/main`, MR !279) |
| Branch tracking | `fork/fix/controller-pairing-regression` |
| Original base SHA | `30703439978d5062f1a7b2ced11cc45ab8a26623` (`origin/main`, tag `prealpha-v2026.12.15-r34`) |
| Pre-commit HEAD SHA | `de2bf2b3225cf71023f84c2a1a4a6a14fdc8697c` |
| Merge base with `origin/main` | `30703439978d5062f1a7b2ced11cc45ab8a26623` |
| Base ancestor check | `git merge-base --is-ancestor 30703439978d5062f1a7b2ced11cc45ab8a26623 HEAD` -> exit 0 |

Existing branch commits preserved before this fix:
`ab48a15` (`fix(staging): drop run-flag patches that skip controller thread loop`),
`50daca1` (`fix(hud): propagate controller link lifecycle and failures`),
`de2bf2b` (`fix(set): show explicit controller linking and scan phases`).

The final commit adds this review file on top of `de2bf2b` without rewriting
history. Its SHA is reported in the final review response and is available via
`git rev-parse HEAD`.

## 6. Hardware validation limitations

The headset was unavailable through ADB at the last check:
`192.168.0.1:5555 offline transport_id:1`.

No physical headset testing, staging/flashing, device-side pulls, pairing,
slot-connection, or input validation was performed for this review. All
verification above is static (disassembly, hashes, Build ID, script execution
on isolated copies). In particular:

- `emSpiSensorThreadMain` surviving >30 s without a `0x3dcca` tombstone
  (`r4=0`, `0xfffffd20`) is not yet proven on hardware.
- UI pairing and physical `Trigger` + Pico `Home` pairing, slot connection,
  and controller input are not yet proven on hardware.
- The `0x3f200` SLPI-thread skip still requires hardware validation on the
  fully populated stock service environment.
- Runtime `libbinder.so` (`eaab2d1e...`) and stock `libpvrserviceclient.so`
  were analyzed from extracted images; device copies were not pulled while
  the device was offline.

## 7. Complete implementation diff

The complete diff for the three existing implementation files is reproduced
below. This review file is added in the same commit; see the final review
response for the complete commit diff including this file.

```diff
diff --git a/research/ctrl-6dof/T04a-cvservice-patch-audit.md b/research/ctrl-6dof/T04a-cvservice-patch-audit.md
index 8fbe82c..f7be5ae 100644
--- a/research/ctrl-6dof/T04a-cvservice-patch-audit.md
+++ b/research/ctrl-6dof/T04a-cvservice-patch-audit.md
@@ -43,6 +43,46 @@ Two comments were also stale:
 - `0x3b800`: bytes `98 47` decode as `blx r3`, not `blx r0`.
 - `0x3ee36`: bytes `1f 78` decode as `ldrb r7, [r3]`, not `ldrb r7, [r7]`.

+## Live r4=0 crash root cause and wrapper fix
+
+Live logcat shows 239 crashes with the same signature: `pc=0x3dcca`,
+`r4=0`, fault `0xfffffd20`, inside `emSpiSensorThreadMain`. `PvrService`
+logs show `Set Thread Priority` and `Set Thread Affinity` transactions
+completing immediately before each crash.
+
+Static trace of `libCVController.so` shows `emSpiSensorThreadMain`
+(`0x3db80`) keeps its context pointer in `r4` (`base+0x92c98`), calls
+`SetThreadPriority` at `0x3dc34` and `SetThreadAffinity` at `0x3dc4e`,
+then reaches `0x3dcca` (`ldr r3,[r4,r3]`) with `r4=0`.
+
+The two wrappers in `libPvr_UnitySDKCV.so` are tail-call wrappers into
+`PvrServiceClient` slots `+0x2c`/`+0x30`, which tail into
+`BpPvrService::setThreadPriority`/`setThreadAffinity` in the prebuilt
+`libpvrserviceclient.so` (`0xd4c0`/`0xd558`). Those methods construct a
+`Parcel` on the stack:
+
+- `setThreadPriority` (`0xd4c0`): `sub sp,#0x70`, `Parcel` at `sp+0x38`,
+  canary at `[sp,#0x6c]`, saved `r4` at `sp+0x70`.
+- `setThreadAffinity` (`0xd558`): identical layout.
+
+The prebuilt was compiled against an older `libbinder` whose `Parcel` is
+`0x34` bytes and writes only offsets `0x00..0x33`. The runtime
+`libbinder.so` (`eaab2d1ebc8149330923ef7a5d9ec092`) has a `Parcel` of at
+least `0x3c` bytes; its constructor/`initState` writes zero to
+`[this+0x38]`, which is the callee's saved `r4` slot. The stack canary
+at `sp+0x6c` is untouched, so the epilogue returns normally with `r4=0`.
+
+In the unpatched wrappers, `mov ip,r4` followed by `pop.w` and `bx ip`
+(`0x78b4a`/`0x78b96`) restores the caller's `r4` and then tail-calls the
+callee, so the callee's zeroed `r4` is returned directly to
+`emSpiSensorThreadMain`. Replacing that tail call with `blx r4` before
+`pop.w` and returning with `bx lr` makes the callee a normal call: its
+result returns in `r0`, the wrapper then restores the caller's saved
+`r4`, and the caller sees `r4` intact. Both `libCVController.so`
+imports (`_Z17SetThreadPriorityiii`, `_Z17SetThreadAffinityiib`) go
+through these two wrappers. The `0x3dcca`/`0x3dccc` run-flag rows are
+not restored.
+
 ## Target binaries

 Stock binaries verified independently (byte patches do not change GNU Build
@@ -53,12 +93,12 @@ ID, so SHA-256 and the per-site bytes are checked as well):
 | `libCVController.so` | 602396 | `dc16ea60c8e8c7812975dcdbe8b6c5b6c334ff5a1b9f14f139b2e3b00adcfef3` | `a85dfb5d616b80d9cbb10a711a545cb74662d2fb` |
 | `libPvr_UnitySDKCV.so` | 1070372 | `261d46e39e707fc010d051b5cb6eee9f708406d6e862e660deb2fb9f70747b25` | `6ed98a9dd7147d19f17feb4c12a2212cb652eb31` |

-Expected fully patched (11 rows) SHA-256:
+Expected fully patched (13 rows) SHA-256:

 | Library | Patched SHA-256 |
 | --- | --- |
 | `libCVController.so` | `958059eead0352f99e08ea5e7ce58cf6c81b1dff2c2fb3e4306f9de5affa4ad9` |
-| `libPvr_UnitySDKCV.so` | `bb150a1c700a07392bda0c2e2ad8764a54de284c33566691b2598009646c6bbd` |
+| `libPvr_UnitySDKCV.so` | `c9fce3e9706b7f1bb34de65385642bf13bc2300d2f7b6543bfc7948da52b4efc` |

 `patch_cvservice_libs.sh` preflights both files before writing any bytes,
 checks size, GNU Build ID, target bounds and original/replacement bytes, stages
@@ -73,6 +113,8 @@ post-write check restores the backup copy.
 | `libPvr_UnitySDKCV.so` | `0x787d6` | `03 46` | `mov r3, r0` (log argument) | `02 23` | `movs r3, #2` (log argument only) |
 | `libPvr_UnitySDKCV.so` | `0x78996` | `ff f7 0b ff` | `bl InitServiceClient` | `00 20 00 bf` | `movs r0, #0; nop` |
 | `libPvr_UnitySDKCV.so` | `0x4ba3e` | `ff f7 d7 f8` | `bl UpdateCustomInfoFromVRService` | `00 bf 00 bf` | `nop; nop` |
+| `libPvr_UnitySDKCV.so` | `0x78b4a` | `a4 46 bd e8 f0 41 60 47` | `mov ip, r4; pop.w {r4..r8, lr}; bx ip` (tail call) | `a0 47 bd e8 f0 41 70 47` | `blx r4; pop.w {r4..r8, lr}; bx lr` |
+| `libPvr_UnitySDKCV.so` | `0x78b96` | `a4 46 bd e8 f0 41 60 47` | `mov ip, r4; pop.w {r4..r8, lr}; bx ip` (tail call) | `a0 47 bd e8 f0 41 70 47` | `blx r4; pop.w {r4..r8, lr}; bx lr` |
 | `libCVController.so` | `0x3b800` | `98 47` | `blx r3` | `00 bf` | `nop` |
 | `libCVController.so` | `0x3d1f0` | `98 47` | `blx r3` | `00 bf` | `nop` |
 | `libCVController.so` | `0x3ee36` | `1f 78` | `ldrb r7, [r3]` | `00 27` | `movs r7, #0` |
@@ -122,13 +164,13 @@ Replacing `0x3dcca` with `00 23` (`movs r3, #0`) makes `r3` zero regardless of
 enters the controller radio/pairing/connect/input loop. The two rows were not
 in the R13 baseline (`011287c`); `c3c146f` (!276, "恢复控制器配对线程") removed
 them and matching audit rows, and `29ca335` (!278) re-added them with stale
-comments claiming R13 provenance. The script keeps the 11-row table above.
+comments claiming R13 provenance. The script keeps the 13-row table above.

-Removing them restores the r33/!276 behavior, but does not prove the Oct 24
-tombstone crash is gone: those tombstones show a `SIGSEGV` at original
-`0x3dcca` (`r4=0`) on unpatched bytes. The exact clobber origin remains
-unproven (see the independent investigation report); hardware validation must
-watch for a `RemoteService` crash/restart after staging.
+Removing them restores the r33/!276 behavior. The live `SIGSEGV` at
+`0x3dcca` (`r4=0`, fault `0xfffffd20`) is addressed by the two wrapper rows
+above (source of the `r4` clobber), not by masking `0x3dcca`/`0x3dccc`.
+Static analysis proves the clobber path; hardware validation must still
+confirm the worker survives and `RemoteService` stays up after staging.

 ## Reproduction

@@ -141,9 +183,11 @@ python3 research/ctrl-6dof/tools/t04a_disasm.py
 Expected tail:

 ```text
+libPvr_UnitySDKCV.so 0x78b4a: mov ip, r4; pop.w {r4, r5, r6, r7, r8, lr}; bx ip -> blx r4; pop.w {r4, r5, r6, r7, r8, lr}; bx lr
+libPvr_UnitySDKCV.so 0x78b96: mov ip, r4; pop.w {r4, r5, r6, r7, r8, lr}; bx ip -> blx r4; pop.w {r4, r5, r6, r7, r8, lr}; bx lr
 0x3f200 rejected encoding: ldr r7, [pc, #0x3c0]; lsls r0, r1, #4
 0x3f200 corrected encoding: mov.w r8, #1
-OK 11 patch entries audited
+OK 13 patch entries audited
 ```

 The script also compares its audited offset/byte table against
@@ -152,13 +196,17 @@ the audit.

 ## Verification status

-- Static/disassembly: performed with capstone 5.0.7; all 11 target byte
-  sequences verified against the stock libraries.
+- Static/disassembly: performed with capstone 5.0.7; all 13 target byte
+  sequences verified against the stock libraries, and both new replacement
+  sequences decode as `blx r4; pop.w {r4, r5, r6, r7, r8, lr}; bx lr`.
 - Shell syntax: `bash -n system/tools/build/patch_cvservice_libs.sh` passes.
 - Patch application: run against isolated copies of the stock libraries and
-  verified with SHA-256/Build ID and re-run idempotency; see the implementation
-  report for exact command results.
-- Device boot and controller regression: not run in this environment.
+  verified with SHA-256/Build ID and re-run idempotency:
+  `libCVController.so` -> `958059eead0352f99e08ea5e7ce58cf6c81b1dff2c2fb3e4306f9de5affa4ad9`,
+  `libPvr_UnitySDKCV.so` -> `c9fce3e9706b7f1bb34de65385642bf13bc2300d2f7b6543bfc7948da52b4efc`;
+  the second run reports both libraries already patched.
+- Device boot and controller regression: not run in this environment (device
+  offline at last check); hardware validation is still required.

 ## Hardware gates

@@ -169,9 +217,17 @@ path on a fully populated stock service environment. The `0x3f200` guard is
 the first of three lazy-init sites (`0x3f246` and `0x3f28c` have the same guard
 pattern), so the corrected patch only changes the first path.

-Hardware validation must also prove that removing the `0x3dcca`/`0x3dccc`
-run-flag patches restores controller pairing and input without re-introducing
-the Oct 24 `r4=0` crash in `RemoteService` (`txIMURead`).
+For the `r4` crash fix, hardware validation must prove that after staging:
+
+- `emSpiSensorThreadMain` stays alive for more than 30 s without a `0x3dcca`
+  tombstone (`r4=0`, `0xfffffd20`).
+- UI pairing and physical `Trigger` + Pico `Home` pairing complete.
+- Slot connection and controller input evidence persist.
+
+Other tail-call wrappers in `libPvr_UnitySDKCV.so` share the same shape and
+could clobber `r4` for other callers, but `libCVController.so` only imports
+`SetThreadPriority` and `SetThreadAffinity`; no other wrapper rows were added
+without a confirmed call path.

 ## Rollback

diff --git a/research/ctrl-6dof/tools/t04a_disasm.py b/research/ctrl-6dof/tools/t04a_disasm.py
index 8719b37..aa6b8d1 100644
--- a/research/ctrl-6dof/tools/t04a_disasm.py
+++ b/research/ctrl-6dof/tools/t04a_disasm.py
@@ -24,6 +24,8 @@ PATCHES = [
     ("libCVController.so", 260192, "98 47", "00 bf", "code"),
     ("libCVController.so", 600745, "01", "00", "data"),
     ("libPvr_UnitySDKCV.so", 309822, "ff f7 d7 f8", "00 bf 00 bf", "code"),
+    ("libPvr_UnitySDKCV.so", 494410, "a4 46 bd e8 f0 41 60 47", "a0 47 bd e8 f0 41 70 47", "code"),
+    ("libPvr_UnitySDKCV.so", 494486, "a4 46 bd e8 f0 41 60 47", "a0 47 bd e8 f0 41 70 47", "code"),
 ]

 # These rows disabled emSpiSensorThreadMain's loop and are intentionally absent.
diff --git a/system/tools/build/patch_cvservice_libs.sh b/system/tools/build/patch_cvservice_libs.sh
index bb99bee..7531657 100755
--- a/system/tools/build/patch_cvservice_libs.sh
+++ b/system/tools/build/patch_cvservice_libs.sh
@@ -13,6 +13,23 @@
 #                                     its error path and keeps defaults
 #   0x4ba3e  bl UpdateCustomInfoFromVRService -> nop nop   inside
 #                                     psmvr_InitConfigs
+#   0x78b4a  mov ip,r4; pop.w {r4..r8,lr}; bx ip
+#         -> blx r4; pop.w {r4..r8,lr}; bx lr
+#   0x78b96  same replacement in SetThreadAffinity
+#                                     Both wrappers tail-call BpPvrService
+#                                     methods that build a Parcel. The prebuilt
+#                                     libpvrserviceclient.so was compiled for a
+#                                     0x34-byte Parcel, while the runtime
+#                                     libbinder Parcel is >=0x3c bytes and its
+#                                     ctor zeroes [this+0x38], overlapping the
+#                                     BpPvrService saved-r4 slot. The callee
+#                                     therefore returns r4=0; the old tail call
+#                                     returned straight into
+#                                     emSpiSensorThreadMain with r4=0, which
+#                                     faults at 0x3dcca (ldr r3,[r4,r3], fault
+#                                     0xfffffd20). Calling blx r4 before the
+#                                     wrapper pops its saved registers keeps the
+#                                     caller's r4 intact across the callee.
 #
 # libCVController.so
 #   0x3b800  blx r3 -> nop            dead call through g_IMUsetEnable
@@ -44,7 +61,9 @@
 # check true and branches to the epilogue at 0x3e870 before the worker
 # loop, so the controller pairing/input thread never runs. Those rows were
 # never in the R13 baseline; !276 removed them and !278 re-added them with
-# stale comments. See research/ctrl-6dof/T04a-cvservice-patch-audit.md.
+# stale comments. The live 0x3dcca r4=0 crash is fixed at its source by the
+# 0x78b4a/0x78b96 wrapper rows, not by changing 0x3dcca/0x3dccc. See
+# research/ctrl-6dof/T04a-cvservice-patch-audit.md.
 #
 # Usage: patch_cvservice_libs.sh [libdir]
 #   libdir defaults to pvr_applibs/CVService/lib/arm, the dir 144_stage_full.sh
@@ -70,6 +89,8 @@ PATCHES=(
   "libCVController.so|260192|98 47|00 bf"
   "libCVController.so|600745|01|00"
   "libPvr_UnitySDKCV.so|309822|ff f7 d7 f8|00 bf 00 bf"
+  "libPvr_UnitySDKCV.so|494410|a4 46 bd e8 f0 41 60 47|a0 47 bd e8 f0 41 70 47"
+  "libPvr_UnitySDKCV.so|494486|a4 46 bd e8 f0 41 60 47|a0 47 bd e8 f0 41 70 47"
 )
 LIBS=(libCVController.so libPvr_UnitySDKCV.so)

@@ -102,7 +123,7 @@ stock_meta() {
   libCVController.so)
     echo "602396 dc16ea60c8e8c7812975dcdbe8b6c5b6c334ff5a1b9f14f139b2e3b00adcfef3 958059eead0352f99e08ea5e7ce58cf6c81b1dff2c2fb3e4306f9de5affa4ad9 a85dfb5d616b80d9cbb10a711a545cb74662d2fb" ;;
   libPvr_UnitySDKCV.so)
-    echo "1070372 261d46e39e707fc010d051b5cb6eee9f708406d6e862e660deb2fb9f70747b25 bb150a1c700a07392bda0c2e2ad8764a54de284c33566691b2598009646c6bbd 6ed98a9dd7147d19f17feb4c12a2212cb652eb31" ;;
+    echo "1070372 261d46e39e707fc010d051b5cb6eee9f708406d6e862e660deb2fb9f70747b25 c9fce3e9706b7f1bb34de65385642bf13bc2300d2f7b6543bfc7948da52b4efc 6ed98a9dd7147d19f17feb4c12a2212cb652eb31" ;;
   *)
     fatal "unknown library $1" ;;
   esac
```

Note: blank context lines in the block above omit the single diff-prefix space
to keep `git diff --check` clean; the authoritative complete diff is generated
with `git diff` in the final review. No implementation bytes were modified
during this review.
