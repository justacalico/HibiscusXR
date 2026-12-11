# Rollback

## T04a CVService patch script

Source rollback:

```sh
git revert <commit-containing-t04a>
```

Image rollback:

1. Restore pristine stock CVService libraries into the staging input.
2. Run the staging pipeline again.
3. Reflash only after normal image verification.

The patch script validates expected original bytes and does not commit or
stage proprietary libraries in this repository.

## T04b firmware/protocol audit

No runtime change exists. Delete:

```text
research/ctrl-6dof/T04b-controller-fw-protocol-audit.md
```

No firmware was written, so there is no device rollback.

## T07a decoder diagnostics

Source rollback covers:

```text
applications/vrhome/src/input/ctrl_state.c
applications/vrhome/src/input/ctrl_state.h
drivers/pn2/diag/
.gitignore diagnostic entries
```

Removing `CTRL_STATE_HOST_TEST` support restores the previous single build
surface. No Android runtime behavior was intentionally changed.

Generated local files do not need rollback because they are ignored:

```text
drivers/pn2/diag/fixtures/*.bin
drivers/pn2/diag/tests/build/
```

## T08a PN2 Monado audit

No functional driver behavior changed. Revert only the three comment edits:

```text
drivers/pn2/monado/pn2_ctrl.c
drivers/pn2/monado/pn2_ctrl.h
drivers/pn2/monado/pn2_driver.c
```

Delete the report if the audit itself is withdrawn.

## T10a pinned Monado audit

No runtime change exists. Delete:

```text
research/ctrl-6dof/T10a-pinned-monado-openxr-audit.md
```

## Coordination docs

Delete the files under `research/ctrl-6dof/` that are being withdrawn. Keep
individual reports that are still accurate because the coordination index is
not load-bearing.

## Hardware experiment rollback

The proposed handoff avoids persistent modification. If a runtime experiment
is run anyway:

1. Record the exact command and time first.
2. Stop or restart the affected service using the normal system controls.
3. Reboot the test device if service state is uncertain.
4. Never use firmware flashing as a rollback step unless a separate approved
   recovery plan exists.

## Full merge rollback

The safest full rollback is a single revert of the merge commit. This removes
source, tests, diagnostics, and documentation together without touching any
device or proprietary binary.
