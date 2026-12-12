# ctrl-6dof evidence pack

This directory coordinates the controller 6DoF investigation. It collects
static audits, host-testable decoder diagnostics, hardware handoff steps, and
rollback notes in one place.

The stock CVService path documented here is part of the legacy Android
reference implementation. Treat it as hardware and protocol evidence. New
runtime integration belongs in `system/linux/`; this pack does not make the
deprecated Android tree the target architecture.

## Current conclusions

1. The CVService patch script had a real Thumb-2 encoding bug at `0x3f200`.
   The corrected bytes are `4f f0 01 08`, which decode as `mov.w r8, #1`.
   See `T04a-cvservice-patch-audit.md`.
2. The controller firmware and BLE protocol are only partially evidenced.
   The exact sensor frame and command table remain blocked on binary or
   capture evidence. See `T04b-controller-fw-protocol-audit.md`.
3. The shared-memory decoder is now host-testable and has a read-only CLI.
   See `T07a-shared-memory-decoder.md` and `drivers/pn2/diag/README.md`.
4. The PN2 Monado driver can expose a live sentinel pose as valid but not
   tracked. Fixing that policy waits for the T05 capture matrix. See
   `T08a-pn2-monado-audit.md`.
5. Pinned Monado can bind the Pico Neo 3 interaction profile by device name
   even though the driver only lists the simple-controller fallback. Missing
   touch and haptic actions fail individually. See
   `T10a-pinned-monado-openxr-audit.md`.

## Reports

| File | Contents |
| --- | --- |
| `T04a-cvservice-patch-audit.md` | CVService patch table, encoding evidence, unresolved offset gate. |
| `T04b-controller-fw-protocol-audit.md` | Controller MCU, BLE, firmware-update, and protocol evidence. |
| `T07a-shared-memory-decoder.md` | Decoder diagnostics, host guard, fixtures, and verification. |
| `T08a-pn2-monado-audit.md` | PN2 Monado driver findings and deferred pose-policy fix. |
| `T10a-pinned-monado-openxr-audit.md` | OpenXR interaction profile and binding path audit. |

## Coordination files

| File | Contents |
| --- | --- |
| `TRACKER.md` | Editable ticket matrix and verification states. |
| `HARDWARE-HANDOFF.md` | Proposed read-only hardware capture procedure. |
| `BUILD-AND-TEST.md` | Host, cross-compile, NDK, and diagnostic commands. |
| `RISKS-AND-ASSUMPTIONS.md` | Active risks, assumptions, and open questions. |
| `ROLLBACK.md` | Per-file and per-ticket rollback instructions. |
| `tools/t04a_disasm.py` | Static capstone audit of the CVService patch table. |

## Verification rule

Every claim in these reports is one of:

- static source evidence
- disassembly evidence
- host-test evidence
- hardware evidence
- blocked or unverified

Do not promote a claim to hardware-verified without a capture or test record
in this directory.
