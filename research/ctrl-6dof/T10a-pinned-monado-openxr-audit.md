# T10a pinned Monado OpenXR profile and binding audit

## Scope

Static audit of the OpenXR interaction-profile and binding path in the Monado
commit pinned by both `system/linux/xr/build-runtime.sh` and the legacy
`system/hsvr/monado/build.sh`. Documentation only. No generated Monado
source, binding JSON, driver input name, or runtime code is changed.

## Pin and feature state

Both runtime build scripts pin:

```text
09741cbcb45236f4f4f79790ea133cd90d68d5eb
```

At that commit:

```text
option(XRT_FEATURE_OPENXR_INTERACTION_BYTEDANCE "Enable XR_BD_controller_interaction" ON)
```

Neither build script overrides that option. The generated extension support
table maps `XR_BD_controller_interaction` to
`XRT_FEATURE_OPENXR_INTERACTION_BYTEDANCE`.

## Pico Neo 3 profile evidence

`src/xrt/auxiliary/bindings/bindings.json` contains:

```text
/interaction_profiles/bytedance/pico_neo3_controller
monado_device: XRT_DEVICE_PICO_NEO3_CONTROLLER
extension: BD_controller_interaction
```

The same profile is marked as promoted into OpenXR 1.1 in the binding data.

Generated binding instances copy the template enum into `profile->xname` in
`oxr_binding.c`.

## Binding-selection behavior

The important fallback is in pinned Monado's
`actions/oxr_input.c`:

1. `get_matching_binding_profile` searches the device's
   `xdev->binding_profiles[]` for a profile whose enum matches
   `profile->xname`.
2. `get_binding` rejects the profile only when both conditions are true:
   - `profile->xname != xdev->name`
   - no matching binding-profile fallback exists
3. `oxr_interaction_profile_array_find_by_device` first searches for a
   suggested profile matching `xdev->name`, then searches the alternative
   profiles listed in `xdev->binding_profiles[]`.

The PN2 controller device sets:

```c
d->base.name = XRT_DEVICE_PICO_NEO3_CONTROLLER;
```

Therefore the Pico Neo 3 profile is usable even though the driver only lists
the simple-controller profile in `binding_profiles[]`. The direct
`profile->xname == xdev->name` path accepts it. This corrects the earlier
misreading that the Pico Neo 3 profile would be unavailable.

The simple-controller entry is still useful. Generic applications suggesting
`/interaction_profiles/khr/simple_controller` can bind through the explicit
mapping table.

## Profile coverage against the PN2 driver

| Profile component | Generated Monado input/output | PN2 driver state |
| --- | --- | --- |
| Grip pose | `XRT_INPUT_PICO_NEO3_GRIP_POSE` | exposed |
| Aim pose | `XRT_INPUT_PICO_NEO3_AIM_POSE` | exposed |
| X/Y click | `XRT_INPUT_PICO_NEO3_X_CLICK`, `Y_CLICK` | exposed on the left |
| A/B click | `XRT_INPUT_PICO_NEO3_A_CLICK`, `B_CLICK` | exposed on the right |
| Menu click | `XRT_INPUT_PICO_NEO3_MENU_CLICK` | exposed |
| System click | `XRT_INPUT_PICO_NEO3_SYSTEM_CLICK` | exposed |
| Trigger click/value | `TRIGGER_CLICK`, `TRIGGER_VALUE` | exposed, value is binary-derived |
| Thumbstick position/click | `THUMBSTICK`, `THUMBSTICK_CLICK` | exposed through the touchpad mapping |
| Squeeze click/value | `SQUEEZE_CLICK`, `SQUEEZE_VALUE` | exposed, value is binary-derived |
| X/Y/A/B touch | `*_TOUCH` | missing |
| Trigger touch | `TRIGGER_TOUCH` | missing |
| Thumbstick touch | `THUMBSTICK_TOUCH` | missing |
| Haptic output | `XRT_OUTPUT_NAME_PICO_NEO3_HAPTIC` | missing |

Pinned Monado resolves each binding independently in `do_inputs` and
`do_outputs`. Missing touch inputs or the haptic output make those individual
actions fail to bind; they do not make every other Pico Neo 3 action
unavailable.

No synthetic touch inputs or haptic output should be added until the wire
format proves they exist.

## Pose flags

Pinned `oxr_conversions.h` maps each valid and tracked bit independently:

- orientation valid
- orientation tracked
- position valid
- position tracked

There is no conversion-layer rule that clears `VALID` when `TRACKED` is
absent. The live-sentinel problem is therefore driver policy, tracked as
T08a-F1 and gated on T05 captures.

## Runtime checklist

When hardware and a runtime build are available, verify:

1. `xrEnumerateInstanceExtensionProperties` exposes
   `XR_BD_controller_interaction`, or the runtime negotiates OpenXR 1.1
   profile availability.
2. `xrSuggestInteractionProfileBindings` accepts
   `/interaction_profiles/bytedance/pico_neo3_controller`.
3. `xrGetCurrentInteractionProfile` reports the Pico Neo 3 profile after the
   controller role is active.
4. Trigger, menu, squeeze, thumbstick, A/B/X/Y, grip, and aim actions bind.
5. Touch and haptic actions fail individually and log as missing inputs or
   outputs rather than breaking the whole profile.
6. The simple-controller fallback still binds for applications that only
   suggest the Khronos simple profile.

The legacy `system/hsvr/app-xrtest/native/setup.c` already suggests both the
Pico Neo 3 profile and the simple-controller fallback. A Linux runtime test
should keep the same two-profile coverage instead of treating that Android
app as the target architecture.

## Verification status

- Static pinned-source review: performed.
- `bindings.json` review: performed.
- Extension option review: performed.
- Binding-selection path review: performed.
- Linux or Android Monado build: not run.
- OpenXR runtime action test: not run.
- Hardware: not run.

## Risk and rollback

No runtime change. Revert by deleting this report.

The main audit risk is confusing static bindability with end-to-end runtime
behavior. The runtime checklist above is required before marking the profile
path hardware-verified.
