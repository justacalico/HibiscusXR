#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -ne 3 ]; then
  echo "usage: $0 <tag> <input> <output>" >&2
  exit 2
fi

TAG="$1"
INPUT="$2"
OUTPUT="$3"
SCRIPT_DIR=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)

case "$TAG" in
  prealpha-*)
    cp "$INPUT" "$OUTPUT"
    echo "prealpha build - generated notes are already English"
    ;;
  *)
    python3 "$SCRIPT_DIR/translate_release_notes.py" --input "$INPUT" --output "$OUTPUT"
    ;;
esac
