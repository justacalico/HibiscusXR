# T08a PN2 Monado controller driver audit

## Scope

Static audit of the PN2 controller device implementation in
`drivers/pn2/monado/`. No input mapping, pose-validity behavior, binding
profile, output count, or runtime code path is changed by this audit. The only
source edits are corrections and clarification in comments.

## Evidence inputs

- `drivers/pn2/monado/pn2_ctrl.c`
- `drivers/pn2/monado/pn2_ctrl.h`
- `drivers/pn2/monado/pn2_driver.c`
- `applications/vrhome/src/input/ctrl_state.c`
- `research/notes/ctrl_sharemem_writer.md`
- pinned Monado commit `09741cbcb45236f4f4f79790ea133cd90d68d5eb`

## Input map

| Driver input | Wire source | Notes |
| --- | --- | --- |
| Grip/aim pose | fused pose | both poses currently use the same fused pose |
| A/X click | `keys.a` | A on right, X on left |
| B/Y click | `keys.b` | B on right, Y on left |
| Menu click | `keys.app` |  |
| System click | `keys.home` |  |
| Trigger click | `keys.trigger` | integer state treated as pressed or unpressed |
| Trigger value | `keys.trigger` | binary-derived `0.0` or `1.0` |
| Thumbstick vector | `keys.touch_x`, `keys.touch_y` | touchpad axes centered near 128 |
| Thumbstick click | `keys.rocker` |  |
| Squeeze click/value | `keys.grip_l`, `keys.grip_r` | either grip bit collapses to one squeeze input |
| Battery | `keys.battery` | charging state is always reported false |

The driver exposes no touch inputs and no haptic output. That matches the
currently documented shared-memory wire format; it is not evidence that the
physical controller lacks those capabilities.

## Findings

### T08a-F1: live sentinel poses are valid but untracked

Severity: high. State: deferred.

`pn2_ctrl_get_tracked_pose` sets both position and orientation `VALID` bits
whenever the controller is live and the fused pose block decoded. It adds the
`TRACKED` bits only when the fused pose status word is nonzero.

Pinned Monado converts valid and tracked flags independently in
`oxr_conversions.h`. It does not require `TRACKED` before exposing `VALID`.
Consequently, a live sentinel fused pose can be consumed by an application as
a valid position even though it is not tracked.

This is not fixed here. Existing writer notes record the stock sentinel shape
as position `(-300, ±100, -300)` in wire units with `q0=-1`; the driver scale
defaults to `0.001`, so applications can see that as a real meter-scale pose.
The exact capture matrix is still missing, and the existing notes do not prove
which status or timestamp values accompany every state. The correct policy
must come from T05 captures rather than hardcoded sentinel coordinates.

### T08a-F2: advertised profile and binding profile list differ

Severity: medium. State: documented.

The device uses `XRT_DEVICE_PICO_NEO3_CONTROLLER` as its Monado device name,
but `binding_profiles[]` contains only the simple-controller fallback.

The generated Pico Neo 3 OpenXR profile still binds by the device-name
fallback because the generated profile template uses the same enum name. The
simple profile exists so generic applications can bind trigger, menu, grip,
and aim through the simple-controller profile.

Missing touch inputs and the missing haptic output do not invalidate the
whole profile. Actions bound to missing inputs or outputs fail individually.

### T08a-F3: create does not fail when sharemem is down

Severity: low. State: comments corrected.

`pn2_ctrl_create` allocates and initializes the device. It does not open the
sharemem file. The first open attempt happens lazily in
`pn2_ctrl_update_inputs`, with retry backoff.

The stale comments in `pn2_ctrl.h` and `pn2_driver.c` claimed creation could
return `NULL` because the sharemem channel was down. That was wrong. `NULL`
means allocation failure.

### T08a-F4: disconnect is invisible in-band

Severity: medium. State: documented, unresolved.

The shared-memory writer keeps publishing after a controller disconnect. The
last block can retain stale keys and a home or sentinel pose. No in-band bit
in the decoded block identifies a disconnect.

The driver therefore uses write activity as wire liveness plus
`ctrl_block_has_data` as an empty-slot filter. This detects a dead writer and
a never-linked slot, but it cannot prove that a still-written slot represents
a currently connected controller.

The authoritative stock signal is the CVService binder connection-state call,
which this driver deliberately does not use.

### T08a-F5: pose mapping mirrors the head path

Severity: low. State: documented.

Controller poses pass through the same world-to-view rebase style used by the
head path, followed by a selectable controller-local mapping. The default
mapping remains unverified against a tracked hardware capture. The mapping is
runtime-selectable for experiments and must not be treated as final calibration.

### T08a-F6: trigger and touchpad mapping is wire-format limited

Severity: low. State: documented.

The shared wire format exposes trigger, grip, and button states as integer
fields. The driver maps trigger and squeeze to binary-derived scalar values:
pressed becomes `1.0`, unpressed becomes `0.0`. The touchpad axes are mapped
into the thumbstick vector using the approximately `0..255` wire range.

No analog trigger curve, capacitive touch state, or haptic command exists in
the documented wire format.

## Source comment corrections

- `pn2_ctrl.c` now explicitly records that pinned Monado treats `VALID` and
  `TRACKED` independently, and that tightening sentinel behavior waits for
  T05 rather than coordinate matching.
- `pn2_ctrl.h` now states that sharemem opens lazily and `NULL` means
  allocation failure.
- `pn2_driver.c` now states the same create behavior at the prober boundary.

## Verification status

- Static source inspection: performed.
- Pinned Monado conversion behavior: inspected at the pinned commit.
- Monado/Android build: not run.
- OpenXR runtime action test: not run.
- Hardware input capture: not run.

## Recommended follow-up order

1. Finish T05 captures for connected tracked, connected untracked, parked,
   disconnected, and never-linked slots.
2. Decide whether sentinel poses should omit `VALID` or whether a separate
   tracking-quality policy is needed.
3. Add runtime binding tests that distinguish missing individual actions from
   a missing profile.
4. Revisit in-band disconnect detection only if captures expose a reliable
   state transition.

## Rollback

No runtime behavior changed. Revert the comment edits or delete this report.
No device or image rollback is needed.
