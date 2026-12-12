# ctrl-6dof tracker

Use one state per ticket:

- `NOT STARTED`
- `STATIC AUDIT`
- `HOST VERIFIED`
- `BLOCKED`
- `READY FOR HARDWARE`
- `VERIFIED ON HARDWARE`

A ticket can move backward when new evidence invalidates an assumption.
Record the date or commit beside any state change that affects hardware work.

| Ticket | State | Owner | Evidence | Next action |
| --- | --- | --- | --- | --- |
| T00 evidence pack baseline | STATIC AUDIT | unassigned | existing `research/notes/` logs | inventory missing stock captures |
| T01 stock runtime baseline | NOT STARTED | unassigned | none | capture stock controller connect, pose, key, and battery behavior |
| T02 service startup map | STATIC AUDIT | unassigned | `ctrl_sharemem_writer.md` | confirm startup broadcast and service restart behavior on current image |
| T03 RemoteService stability | STATIC AUDIT | unassigned | existing crash-loop notes | re-test after corrected CVService patch is staged |
| T04a CVService patch audit | HOST VERIFIED | unassigned | `T04a-cvservice-patch-audit.md` | stage patched libraries and run hardware regression |
| T04b controller firmware/protocol audit | BLOCKED | unassigned | `T04b-controller-fw-protocol-audit.md` | obtain stock binary dump, BLE capture, or SPI capture |
| T05 sentinel and liveness capture matrix | NOT STARTED | unassigned | none | run the matrix in `HARDWARE-HANDOFF.md` |
| T06 sharemem writer semantics | STATIC AUDIT | unassigned | `research/notes/ctrl_sharemem_writer.md` | compare live writer cadence with T05 captures |
| T07a decoder diagnostics | HOST VERIFIED | unassigned | `T07a-shared-memory-decoder.md` | run CLI against a live device capture |
| T07b runtime liveness validation | NOT STARTED | unassigned | none | verify driver connect and loss transitions on hardware |
| T08a PN2 Monado audit | STATIC AUDIT | unassigned | `T08a-pn2-monado-audit.md` | complete T05 before changing pose flags |
| T08b pose-validity policy fix | BLOCKED | unassigned | T08a-F1 | implement only after T05 evidence |
| T09 OpenXR input end-to-end test | NOT STARTED | unassigned | legacy `system/hsvr/app-xrtest/` | build or port binding/action tests for the Linux runtime |
| T10a pinned Monado audit | STATIC AUDIT | unassigned | `T10a-pinned-monado-openxr-audit.md` | run runtime checklist |
| T10b runtime binding validation | NOT STARTED | unassigned | T10a checklist | verify extension, profile, and per-action binding results |
| T11 image regression | NOT STARTED | unassigned | none | flash staged image, boot, pair, input, pose, battery, reboot |
| T12 hardware handoff review | NOT STARTED | unassigned | `HARDWARE-HANDOFF.md` | annotate procedure with real command output |
| T13 device-neutral extraction review | NOT STARTED | unassigned | this pack | separate reusable controller diagnostics from device-specific policy |

## Immediate critical path

1. T04a hardware regression.
2. T05 capture matrix.
3. T08b pose-validity policy.
4. T09 and T10b runtime validation.
5. T11 full image regression.

T04b remains parallel research. Do not block host decoder or Monado binding
validation on the missing firmware protocol.
