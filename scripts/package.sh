#!/bin/sh
set -e

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"

VERSION=$(grep '^#define PPTCOUNTDOWN_VERSION_STRING' src/version.h | cut -d '"' -f2)
DIST=${PT_OUT:-${TMPDIR:-/tmp}/pptcountdown-build}

if [ -z "$VERSION" ]; then
  echo "error: cannot read version from src/version.h" >&2
  exit 1
fi

cd "$DIST"

if [ -f pptcountdown.exe ]; then
  ZIP="pptcountdown_win_${VERSION}.zip"
  rm -f "$ZIP"
  zip -q "$ZIP" pptcountdown.exe
  echo "Packed $ZIP"
fi

if [ -d PPTCountdown.app ]; then
  ZIP="pptcountdown_mac_${VERSION}.zip"
  rm -f "$ZIP"
  zip -q -r "$ZIP" PPTCountdown.app
  echo "Packed $ZIP"
fi
