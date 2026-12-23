#!/bin/sh
set -e

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"

VERSION=$(grep '^#define PPTCOUNTDOWN_VERSION_STRING' src/version.h | cut -d '"' -f2)
APP_NAME=$(grep '^#define PPTCOUNTDOWN_APP_NAME ' src/version.h | cut -d '"' -f2)
DIST=${PT_OUT:-${TMPDIR:-/tmp}/pptcountdown-build}

if [ -z "$VERSION" ] || [ -z "$APP_NAME" ]; then
  echo "error: cannot read version or app name from src/version.h" >&2
  exit 1
fi

cd "$DIST"

if [ -f "$APP_NAME.exe" ]; then
  ZIP="${APP_NAME}_win_${VERSION}.zip"
  rm -f "$ZIP"
  zip -q "$ZIP" "$APP_NAME.exe"
  echo "Packed $ZIP"
fi

if [ -d "$APP_NAME.app" ]; then
  ZIP="${APP_NAME}_mac_${VERSION}.zip"
  rm -f "$ZIP"
  zip -q -r "$ZIP" "$APP_NAME.app"
  echo "Packed $ZIP"
fi
