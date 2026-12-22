#!/bin/sh
set -e

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"

VERSION=$(grep '^#define PPTCOUNTDOWN_VERSION_STRING' src/version.h | cut -d '"' -f2)
if [ -z "$VERSION" ]; then
  echo "error: cannot read version from src/version.h" >&2
  exit 1
fi

DIST=${PT_OUT:-${TMPDIR:-/tmp}/pptcountdown-build}
APP="$DIST/PPTCountdown.app"
BIN="$APP/Contents/MacOS/pptcountdown"

rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS"
sed "s/@VERSION@/$VERSION/g" resources/Info.plist.in > "$APP/Contents/Info.plist"

CFLAGS="-O2 -Os -fobjc-arc -mmacosx-version-min=12.0 -fdebug-prefix-map=$ROOT=."
clang $CFLAGS -framework Cocoa -framework Carbon \
  src/core.c src/platform_mac.m -o "$BIN"
strip "$BIN"
codesign --force --deep --sign - "$APP" >/dev/null 2>&1 || true

echo "Built $APP"
