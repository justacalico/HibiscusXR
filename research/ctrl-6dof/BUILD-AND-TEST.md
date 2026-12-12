# Build and test commands

Run commands from the repository root unless stated otherwise.

## Host diagnostic suite

```sh
python3 drivers/pn2/diag/tests/run_tests.py
```

Expected output:

```text
test_ctrl_state: 95 checks, 0 failure(s)
20/20 checks passed
```

This is the primary verification command for the decoder diagnostic work. It
builds the pure decoder with `CTRL_STATE_HOST_TEST`, builds the CLI without
that guard, generates fixtures, and validates CLI behavior.

## vrhome host tests

The shared decoder is also compiled into vrhome's host suite:

```sh
make -C applications/vrhome test
```

This must pass before merging changes that touch
`applications/vrhome/src/input/ctrl_state.c` or `ctrl_state.h`.

## CVService patch checks

```sh
bash -n system/tools/build/patch_cvservice_libs.sh
python3 research/ctrl-6dof/tools/t04a_disasm.py
```

Expected tail:

```text
OK 13 patch entries audited
```

`capstone` must be available to Python for the disassembly audit.

## Pure decoder compile checks

Host-test guard:

```sh
cc -std=c99 -Wall -Wextra -Werror -DCTRL_STATE_HOST_TEST \
  -Iapplications/vrhome/src/input \
  -c applications/vrhome/src/input/ctrl_state.c \
  -o /tmp/ctrl_state_host.o
```

Full POSIX surface:

```sh
cc -std=c99 -Wall -Wextra -Werror \
  -Iapplications/vrhome/src/input \
  -c applications/vrhome/src/input/ctrl_state.c \
  -o /tmp/ctrl_state_full.o -pthread
```

C++ compatibility of the pure decoder, matching the vrhome host-test use:

```sh
c++ -std=c++17 -Wall -Wextra -Werror -DCTRL_STATE_HOST_TEST \
  -Iapplications/vrhome/src/input \
  -x c++ -c applications/vrhome/src/input/ctrl_state.c \
  -o /tmp/ctrl_state_cpp.o
```

## Non-host cross-compile smoke check

When an AArch64 cross compiler is installed:

```sh
aarch64-linux-gnu-gcc -std=c99 -Wall -Wextra -Werror \
  -Iapplications/vrhome/src/input \
  -c applications/vrhome/src/input/ctrl_state.c \
  -o /tmp/ctrl_state_aarch64.o -pthread
```

This checks the non-host type and endianness assumptions only. It is not an
Android build.

## Diagnostic CLI manual host build

```sh
cc -std=c99 -O2 -Wall -Wextra \
  -Iapplications/vrhome/src/input \
  drivers/pn2/diag/pn2_ctrl_diag.c \
  applications/vrhome/src/input/ctrl_state.c \
  -o /tmp/pn2_ctrl_diag -pthread -lm
```

Fixture checks:

```sh
python3 drivers/pn2/diag/tests/gen_fixtures.py --out /tmp/ctrl-fixtures
/tmp/pn2_ctrl_diag --file /tmp/ctrl-fixtures/complete.bin --json
/tmp/pn2_ctrl_diag --file /tmp/ctrl-fixtures/empty.bin
/tmp/pn2_ctrl_diag --file /tmp/ctrl-fixtures/midwrite.bin
```

Expected single-shot statuses are `0`, `2`, and `3` respectively.

## Android NDK diagnostic build

Set `NDK` to an NDK 26 or 27 installation:

```sh
"$NDK/toolchains/llvm/prebuilt/linux-x86_64/bin/aarch64-linux-android26-clang" \
  -O2 -Iapplications/vrhome/src/input \
  drivers/pn2/diag/pn2_ctrl_diag.c \
  applications/vrhome/src/input/ctrl_state.c \
  -o /tmp/pn2_ctrl_diag -pthread -lm
```

Then:

```sh
adb push /tmp/pn2_ctrl_diag /data/local/tmp/
adb shell chmod 755 /data/local/tmp/pn2_ctrl_diag
adb shell /data/local/tmp/pn2_ctrl_diag --path /sdcard/CtrlShareMem --json
```

This build was not run as part of the host-only verification.

## Monado runtime build

The current Linux runtime build is:

```sh
system/linux/xr/build-runtime.sh
```

It builds the pinned Monado runtime with the generic `hsvc` driver. It does
not compile the legacy PN2 CtrlShareMem driver or this diagnostic directory.

The deprecated Android reference build remains documented in
`system/hsvr/README.md` and is driven by:

```sh
system/hsvr/monado/build.sh
```

That path requires the Android NDK, CMake, Ninja, and Eigen. Neither runtime
build was run for this documentation and diagnostic change set.

## Hardware validation

Follow `HARDWARE-HANDOFF.md`. Hardware, adb, live capture, NDK, OpenXR, and
flashing results must not be claimed until their artifacts are recorded.
