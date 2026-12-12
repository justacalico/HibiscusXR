# T07a CtrlShareMem decoder diagnostics

## Scope

Adds host-testable, read-only diagnostics around the existing CtrlShareMem
decoder. The decoder layout, flag rules, hashes, liveness semantics, shared
writer behavior, and Android runtime behavior are unchanged.

## Implementation

### Host-test guard

`applications/vrhome/src/input/ctrl_state.c` and `ctrl_state.h` now support
`CTRL_STATE_HOST_TEST`. The guard excludes only the POSIX, mmap, and probe
surface:

- `ctrl_share_open`
- `ctrl_share_close`
- `ctrl_share_snapshot`
- `ctrl_probe_start`
- `ctrl_probe_poll`
- `ctrl_probe_wait`

The pure decoder surface remains compiled:

- `ctrl_state_decode`
- `ctrl_state_hash`
- `ctrl_live_feed`
- `ctrl_block_has_data`

Normal Android and driver builds define nothing and keep the previous full
surface. Never define `CTRL_STATE_HOST_TEST` in an Android build.

### Diagnostic CLI

`drivers/pn2/diag/pn2_ctrl_diag.c` reads either the live file or a captured
1024 byte snapshot:

```text
pn2_ctrl_diag [--path PATH | --file CAPTURE] [--slot left|right|both]
              [--json] [--observe] [--probe] [--raw]
              [--version] [--help]
```

Safety properties:

- opens input read-only
- mmaps read-only
- never writes the share file
- never writes capture files
- never sends commands to CVService

JSON uses schema `pn2-ctrl-diag/1`. Observe mode emits newline-delimited JSON
when `--json` is active. Pose orientation arrays use the stock wire order
`w, x, y, z`.

Single-shot exit codes:

| Status | Meaning |
| --- | --- |
| 0 | Complete data in at least one selected slot, with no selected data slot incomplete. |
| 2 | No selected slot carries controller data. |
| 3 | Mid-write, invalid flags, or data without complete flags. |
| 1 | Bad arguments, unreadable input, wrong-size capture, or snapshot failure. |

A complete controller beside an empty slot is not treated as incomplete. An
empty slot reports `no-data`; a partially written or malformed data slot
reports `incomplete`.

### Fixtures and tests

`drivers/pn2/diag/tests/gen_fixtures.py` generates deterministic 1024 byte
fixtures:

- `complete.bin`
- `partial.bin`
- `midwrite.bin`
- `empty.bin`
- `sentinel.bin`

`drivers/pn2/diag/tests/test_ctrl_state.c` covers pure decode, flags, hash
behavior, liveness edge cases, block data detection, and layout constants.

`drivers/pn2/diag/tests/run_tests.py` performs compiler selection, fixture
generation, unit-test execution, and CLI contract checks.

## Verification

From the repository root:

```sh
python3 drivers/pn2/diag/tests/run_tests.py
```

Observed result:

```text
test_ctrl_state: 95 checks, 0 failure(s)
20/20 checks passed
```

Additional compile checks:

```sh
cc -std=c99 -Wall -Wextra -Werror -DCTRL_STATE_HOST_TEST \
  -Iapplications/vrhome/src/input \
  -c applications/vrhome/src/input/ctrl_state.c

cc -std=c99 -Wall -Wextra -Werror \
  -Iapplications/vrhome/src/input \
  -c applications/vrhome/src/input/ctrl_state.c -pthread
```

Both pass on the host used for this change.

Not run:

- Android NDK build
- device deployment
- live `/sdcard/CtrlShareMem` capture
- hardware connect/disconnect regression

## Limits

The CLI validates frame shape and exposes decoded fields. It does not decide
whether a pose is a sentinel. Sentinel classification deliberately waits for
the T05 capture matrix because the stock writer can publish a stable sentinel
pose while the controller is connected but untracked.

`--probe` is meaningful as a writer-liveness check on a live share file. It
is rejected for static captures because a quiet result there proves nothing
about the writer.

## Runtime risk

No runtime path in vrhome, cted, or the Monado driver is changed. The only
shared-code change is conditional compilation scaffolding around code that
already existed. If the guard is accidentally defined in a production build,
mmap/probe users fail to compile rather than silently changing behavior.

## Rollback

Revert the following together:

- the `CTRL_STATE_HOST_TEST` guards in `ctrl_state.c` and `ctrl_state.h`
- `drivers/pn2/diag/`
- the diagnostic entries in `.gitignore`

No staged image, binary blob, or device file needs a separate rollback.
