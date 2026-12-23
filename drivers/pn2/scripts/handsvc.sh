#!/usr/bin/env bash
set -u
R="${HIBISCUS_ROOT:?set HIBISCUS_ROOT to a build root - see system/dist/README.md}"
IMG="$R/out/system-pn2-full.img"
XR="$R/hsvr"
LOG="$R/notes/410_pn2_handsvc.txt"
exec >"$LOG" 2>&1

fail=0
. "$R/tools/lib/img.sh"
[ -f "$IMG" ] || { echo "FAIL: $IMG missing"; exit 1; }

echo "=== hand tracking service ==="
put "$XR/monado/build-android/src/xrt/drivers/pn2_handsvc" /bin/pn2_handsvc 755
put "$XR/deps/onnxruntime-android-1.18.0/lib/libonnxruntime.so" /lib64/libonnxruntime.so 644
mkd /share
mkd /share/monado
mkd /share/monado/hand-tracking-models
for m in grayscale_detection_160x160.onnx grayscale_keypoint_jan18.onnx; do
  put "$XR/deps/hand-tracking-models/$m" "/share/monado/hand-tracking-models/$m" 644
done

img_fsck || fail=$((fail+1))
[ "$fail" -eq 0 ] && echo "PN2 HANDSVC OK" || echo "PN2 HANDSVC HAD $fail FAILURES"
