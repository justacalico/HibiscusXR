#!/usr/bin/env bash
# Patch CVService's native libs so the controller stack runs without
# pvrservice and without the SLPI sensor providers.
#
# libPvr_UnitySDKCV.so
#   0x787d6  mov r3,r0 -> movs r3,#2   log-message argument only: the
#                                     real iServiceLoadOrder is kept in r0
#                                     and stored unchanged at 0x787d8, so
#                                     client selection stays config-driven.
#                                     Forcing order 2 would need 02 20, not
#                                     02 23.
#   0x78996  bl InitServiceClient -> movs r0,#0; nop   GetDisplayInfo takes
#                                     its error path and keeps defaults
#   0x4ba3e  bl UpdateCustomInfoFromVRService -> nop nop   inside
#                                     psmvr_InitConfigs
#   0x78b4a  mov ip,r4; pop.w {r4..r8,lr}; bx ip
#         -> blx r4; pop.w {r4..r8,lr}; bx lr
#   0x78b96  same replacement in SetThreadAffinity
#                                     Both wrappers tail-call BpPvrService
#                                     methods that build a Parcel. The prebuilt
#                                     libpvrserviceclient.so was compiled for a
#                                     0x34-byte Parcel, while the runtime
#                                     libbinder Parcel is >=0x3c bytes and its
#                                     ctor zeroes [this+0x38], overlapping the
#                                     BpPvrService saved-r4 slot. The callee
#                                     therefore returns r4=0; the old tail call
#                                     returned straight into
#                                     emSpiSensorThreadMain with r4=0, which
#                                     faults at 0x3dcca (ldr r3,[r4,r3], fault
#                                     0xfffffd20). Calling blx r4 before the
#                                     wrapper pops its saved registers keeps the
#                                     caller's r4 intact across the callee.
#
# libCVController.so
#   0x3b800  blx r3 -> nop            dead call through g_IMUsetEnable
#   0x3d1f0  blx r3 -> nop            enableRX calls provider obj fn0, null
#                                     without pvrservice; SIGSEGV on every
#                                     ACTION_ENABLE_RX broadcast
#   0x3ee36  ldrb r7,[r3] -> movs r7,#0   per-packet sensor read always
#                                     takes the built-in access_eeprom path;
#                                     the g_EP* provider pointers stay null
#   0x3ee54  blx r3 -> nop            RX provider call in emSpiSensorThreadMain;
#                                     unreachable once 0x3ee36 is applied,
#                                     nop'd anyway for the unpatched case
#   0x3f200  ldrb.w r8,[r7] -> mov.w r8,#1   skip spawning emSLPIThreadMain,
#                                     which calls g_setEnable unguarded.
#                                     Thumb-2 little-endian encoding of
#                                     mov.w r8,#1 is 4f f0 01 08; the old
#                                     f0 4f 08 01 decoded as
#                                     ldr r7,[pc,#0x3c0]; lsls r0,r1,#4.
#   0x3f856  blx r3 -> nop            ~SpiSensor g_EPsetEnable(0)
#   0x3f860  blx r3 -> nop            ~SpiSensor g_IMUsetEnable(0)
#   0x92aa9  01 -> 00                 shouldread_rx init byte, belt and
#                                     suspenders with the 0x3ee36 patch.
#                                     Script arg 600745 is 0x92aa9; the old
#                                     0x92a69 comment was a wrong offset
#                                     (stock 0x92a69 is 0x54, not 01).
#
# NOT patched: 0x3dcca (ldr r3,[r4,r3]) / 0x3dccc (ldrb r3,[r3]) in
# emSpiSensorThreadMain. Replacing them with movs r3,#0 forces the run-flag
# check true and branches to the epilogue at 0x3e870 before the worker
# loop, so the controller pairing/input thread never runs. Those rows were
# never in the R13 baseline; !276 removed them and !278 re-added them with
# stale comments. The live 0x3dcca r4=0 crash is fixed at its source by the
# 0x78b4a/0x78b96 wrapper rows, not by changing 0x3dcca/0x3dccc. See
# research/ctrl-6dof/T04a-cvservice-patch-audit.md.
#
# Usage: patch_cvservice_libs.sh [libdir]
#   libdir defaults to pvr_applibs/CVService/lib/arm, the dir 144_stage_full.sh
#   copies into fullstage. Run once after re-pulling stock libs. The script
#   verifies the stock/patched binary size, SHA-256 and GNU Build ID, checks
#   every target offset/byte, stages normalized copies, and verifies the
#   written result; any failure exits nonzero.
set -euo pipefail

. "$(dirname "${BASH_SOURCE[0]}")/../lib/env.sh"
DIR="${1:-$HIBISCUS_ROOT/pvr_applibs/CVService/lib/arm}"

# file|decimal offset|original bytes|replacement bytes
PATCHES=(
  "libPvr_UnitySDKCV.so|493526|03 46|02 23"
  "libPvr_UnitySDKCV.so|493974|ff f7 0b ff|00 20 00 bf"
  "libCVController.so|243712|98 47|00 bf"
  "libCVController.so|250352|98 47|00 bf"
  "libCVController.so|257590|1f 78|00 27"
  "libCVController.so|257620|98 47|00 bf"
  "libCVController.so|258560|97 f8 00 80|4f f0 01 08"
  "libCVController.so|260182|98 47|00 bf"
  "libCVController.so|260192|98 47|00 bf"
  "libCVController.so|600745|01|00"
  "libPvr_UnitySDKCV.so|309822|ff f7 d7 f8|00 bf 00 bf"
  "libPvr_UnitySDKCV.so|494410|a4 46 bd e8 f0 41 60 47|a0 47 bd e8 f0 41 70 47"
  "libPvr_UnitySDKCV.so|494486|a4 46 bd e8 f0 41 60 47|a0 47 bd e8 f0 41 70 47"
)
LIBS=(libCVController.so libPvr_UnitySDKCV.so)

WORK=""
ACTIVE_BACKUP=""
ACTIVE_TARGET=""

fatal() {
  echo "FAIL $*" >&2
  exit 1
}

cleanup() {
  local rc=$?
  # Restore a file whose write was interrupted or failed verification.
  if [ "$rc" -ne 0 ] && [ -n "$ACTIVE_BACKUP" ] && [ -n "$ACTIVE_TARGET" ]; then
    cp -p -- "$ACTIVE_BACKUP" "$ACTIVE_TARGET" 2>/dev/null || true
  fi
  if [ -n "$WORK" ]; then rm -rf -- "$WORK"; fi
}
trap cleanup EXIT

for tool in od dd sha256sum sed tr awk cp wc mktemp; do
  command -v "$tool" >/dev/null 2>&1 || fatal "required tool '$tool' not found"
done

# name -> size, stock SHA-256, final patched SHA-256, GNU Build ID
stock_meta() {
  case "$1" in
  libCVController.so)
    echo "602396 dc16ea60c8e8c7812975dcdbe8b6c5b6c334ff5a1b9f14f139b2e3b00adcfef3 958059eead0352f99e08ea5e7ce58cf6c81b1dff2c2fb3e4306f9de5affa4ad9 a85dfb5d616b80d9cbb10a711a545cb74662d2fb" ;;
  libPvr_UnitySDKCV.so)
    echo "1070372 261d46e39e707fc010d051b5cb6eee9f708406d6e862e660deb2fb9f70747b25 c9fce3e9706b7f1bb34de65385642bf13bc2300d2f7b6543bfc7948da52b4efc 6ed98a9dd7147d19f17feb4c12a2212cb652eb31" ;;
  *)
    fatal "unknown library $1" ;;
  esac
}

sha256_of() {
  sha256sum -- "$1" | awk '{print tolower($1)}'
}

# Extract the GNU build-id note payload. Prefer readelf; fall back to an
# od/awk scan for the 16-byte note header + 20-byte payload in the first
# 64 KiB (the stock libs carry it at file offset 0x168).
build_id_of() {
  local f=$1 id=""
  if command -v readelf >/dev/null 2>&1; then
    id=$(readelf -n -- "$f" 2>/dev/null |
      sed -n 's/^[[:space:]]*Build ID:[[:space:]]*\([0-9a-fA-F]\{40\}\)[[:space:]]*$/\1/p' |
      head -n 1 | tr 'A-F' 'a-f' || true)
  fi
  if [ -z "$id" ]; then
    id=$(od -An -v -tx1 -N 65536 -- "$f" | tr -s ' \n' '\n' |
      sed '/^$/d' | awk -v want="04 00 00 00 14 00 00 00 03 00 00 00 47 4e 55 00" '
        function joined(s, e,   k, r) {
          r = ""
          for (k = s; k <= e; k++) r = r (k > s ? " " : "") b[k]
          return r
        }
        function hex(s, e,   k, r) {
          r = ""
          for (k = s; k <= e; k++) r = r b[k]
          return r
        }
        {
          b[++n] = tolower($1)
          if (!start && n >= 16 && joined(n - 15, n) == want) start = n + 1
          if (start && n >= start + 19) { print hex(start, start + 19); exit }
        }' || true)
  fi
  printf '%s' "$id"
}

hex_width() {
  local -a tok
  read -ra tok <<< "$1"
  echo "${#tok[@]}"
}

read_hex() { # file offset width
  od -A n -t x1 -v -N "$3" -j "$2" -- "$1" |
    tr -s ' \n' ' ' | sed 's/^ //; s/ $//'
}

write_hex() { # file offset "hex bytes"
  local esc
  esc=$(printf '%s' "$3" | tr -d ' ' |
        sed 's/\([0-9a-f][0-9a-f]\)/\\x\1/g')
  printf '%b' "$esc" |
    dd of="$1" bs=1 seek="$2" conv=notrunc status=none
}

preflight_lib() {
  local name=$1 f="$DIR/$1"
  local size stock_sha final_sha want_id
  read -r size stock_sha final_sha want_id <<< "$(stock_meta "$name")"

  [ -f "$f" ] || fatal "$name missing at $f"
  [ -r "$f" ] || fatal "$name not readable at $f"

  local got_size
  got_size=$(wc -c < "$f" | tr -d '[:space:]')
  [ "$got_size" = "$size" ] ||
    fatal "$name size $got_size != expected $size"

  local got_id
  got_id=$(build_id_of "$f")
  [ "$got_id" = "$want_id" ] ||
    fatal "$name GNU Build ID '${got_id:-<missing>}' != expected '$want_id'"

  local actual_sha
  actual_sha=$(sha256_of "$f")
  local norm="$WORK/$name.norm"
  cp -- "$f" "$norm" || fatal "$name staging copy failed"

  local row pname off want new
  local wlen olen cur changed=0 sites=0
  for row in "${PATCHES[@]}"; do
    IFS='|' read -r pname off want new <<< "$row"
    [ "$pname" = "$name" ] || continue
    sites=$((sites + 1))
    wlen=$(hex_width "$new")
    olen=$(hex_width "$want")
    [ "$wlen" = "$olen" ] ||
      fatal "$name @$off: replacement width $wlen != original width $olen"
    [ "$off" -ge 0 ] && [ $((off + olen)) -le "$size" ] ||
      fatal "$name @$off: offset+width outside $size-byte image"
    cur=$(read_hex "$f" "$off" "$olen")
    if [ "$cur" = "$new" ]; then
      echo "  $name @$off already patched"
    elif [ "$cur" = "$want" ]; then
      echo "  $name @$off original bytes verified"
      write_hex "$norm" "$off" "$new" || fatal "$name @$off: staging write failed"
      changed=1
    else
      fatal "$name @$off: expected '$want' or '$new', found '${cur:-<eof>}'"
    fi
  done
  [ "$sites" -gt 0 ] || fatal "$name has no entries in the patch table"

  # Every byte outside the patch sites must still match the stock library:
  # with all sites normalized to the replacement bytes the whole-file hash
  # has to equal the known final image.
  local norm_sha
  norm_sha=$(sha256_of "$norm")
  [ "$norm_sha" = "$final_sha" ] ||
    fatal "$name normalized SHA-256 $norm_sha != expected patched $final_sha (unexpected bytes outside patch table)"

  if [ "$actual_sha" = "$final_sha" ]; then
    [ "$changed" = 0 ] ||
      fatal "$name hash matches patched image but a patch site was stock"
    echo "  $name already patched (size, Build ID, SHA-256 verified)"
    return 1   # no write needed
  elif [ "$actual_sha" = "$stock_sha" ]; then
    echo "  $name stock image verified (size, Build ID, SHA-256)"
  else
    echo "  $name partially patched image: only patch sites differ from stock; will normalize"
  fi
  return 0
}

commit_lib() {
  local name=$1 f="$DIR/$1"
  local size stock_sha final_sha want_id
  read -r size stock_sha final_sha want_id <<< "$(stock_meta "$name")"
  local norm="$WORK/$name.norm" backup="$WORK/$name.orig"

  [ -w "$f" ] || fatal "$name not writable at $f"
  cp -p -- "$f" "$backup" || fatal "$name backup failed"
  ACTIVE_BACKUP="$backup"
  ACTIVE_TARGET="$f"
  dd if="$norm" of="$f" bs=65536 conv=notrunc status=none ||
    fatal "$name write failed"

  local now_sha now_id
  now_sha=$(sha256_of "$f")
  [ "$now_sha" = "$final_sha" ] ||
    fatal "$name post-write SHA-256 $now_sha != expected $final_sha"
  now_id=$(build_id_of "$f")
  [ "$now_id" = "$want_id" ] ||
    fatal "$name post-write GNU Build ID '$now_id' != expected '$want_id'"
  ACTIVE_BACKUP=""
  ACTIVE_TARGET=""
  echo "  $name patched and verified ($now_sha)"
}

WORK=$(mktemp -d "${TMPDIR:-/tmp}/cvpatch.XXXXXX") ||
  fatal "could not create staging directory"

declare -a NEEDS_WRITE=()
for name in "${LIBS[@]}"; do
  if preflight_lib "$name"; then
    NEEDS_WRITE+=("$name")
  fi
done

if [ "${#NEEDS_WRITE[@]}" -eq 0 ]; then
  echo "done (already patched)"
  exit 0
fi
for name in "${NEEDS_WRITE[@]}"; do
  commit_lib "$name"
done

echo "done"
