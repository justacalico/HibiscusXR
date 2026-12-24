#!/usr/bin/env bash
set -euo pipefail

ROOT=$(cd "$(dirname "${BASH_SOURCE[0]}")/../../.." && pwd)
PREPARE="$ROOT/system/dist/scripts/prepare-release-notes.sh"
TMP=$(mktemp -d)
trap 'rm -rf "$TMP"' EXIT

mkdir -p "$TMP/bin"
cat > "$TMP/bin/python3" <<'FAKE'
#!/usr/bin/env bash
printf '%s\n' "$@" > "$FAKE_PYTHON_ARGS"
input=""
output=""
while [ "$#" -gt 0 ]; do
  case "$1" in
    --input)
      input="$2"
      shift 2
      ;;
    --output)
      output="$2"
      shift 2
      ;;
    *)
      shift
      ;;
  esac
done
cp "$input" "$output"
FAKE
chmod +x "$TMP/bin/python3"

printf 'Mirrored from the GitHub release.\n' > "$TMP/notes.md"

export FAKE_PYTHON_ARGS="$TMP/python-args"
env -u RELEASE_TRANSLATION_API_KEY -u RELEASE_TRANSLATION_MODEL PATH="$TMP/bin:$PATH" \
  bash "$PREPARE" prealpha-v2026.12.24-r37 "$TMP/notes.md" "$TMP/prealpha.md" >/dev/null
cmp "$TMP/notes.md" "$TMP/prealpha.md"
if [ -e "$FAKE_PYTHON_ARGS" ]; then
  echo 'FAIL: prealpha notes invoked the translation service' >&2
  exit 1
fi

env -u RELEASE_TRANSLATION_API_KEY -u RELEASE_TRANSLATION_MODEL PATH="$TMP/bin:$PATH" \
  bash "$PREPARE" alpha-v2026.12.24-r37 "$TMP/notes.md" "$TMP/alpha.md" >/dev/null
cmp "$TMP/notes.md" "$TMP/alpha.md"
if ! grep -q -- '--input' "$FAKE_PYTHON_ARGS" || ! grep -q -- '--output' "$FAKE_PYTHON_ARGS"; then
  echo 'FAIL: release notes did not invoke the translation service' >&2
  exit 1
fi

echo 'PASS: prealpha notes skip translation; release notes keep translation'
