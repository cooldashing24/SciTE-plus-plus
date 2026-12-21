#!/usr/bin/env bash
set -euo pipefail

cd "$(dirname "$0")/.."
mkdir -p vendor
cd vendor

SCINTILLA_TGZ="scintilla570.tgz"
SCINTILLA_SHA256="cc9a20bb7ce9fdd8f4ef32a7ba69fa252fcab47f80a149acaa4f5dd597ea1d01"
LEXILLA_TGZ="lexilla560.tgz"
LEXILLA_SHA256="25a093ead6b57eb0babbc0b6726e2b6919b1449441a86c476184ee1d24ecd730"

if [[ ! -f "$SCINTILLA_TGZ" ]]; then
  curl -fsSLO "https://www.scintilla.org/$SCINTILLA_TGZ"
fi
echo "$SCINTILLA_SHA256  $SCINTILLA_TGZ" | shasum -a 256 -c -

if [[ ! -f "$LEXILLA_TGZ" ]]; then
  curl -fsSLO "https://www.scintilla.org/$LEXILLA_TGZ"
fi
echo "$LEXILLA_SHA256  $LEXILLA_TGZ" | shasum -a 256 -c -

[[ -d scintilla ]] || tar -xzf "$SCINTILLA_TGZ"
[[ -d lexilla ]] || tar -xzf "$LEXILLA_TGZ"

echo "Vendor sources ready in $(pwd)"
