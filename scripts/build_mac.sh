#!/bin/sh
set -e

ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"

VERSION=$(grep '^#define PPTCOUNTDOWN_VERSION_STRING' src/version.h | cut -d '"' -f2)
if [ -z "$VERSION" ]; then
  echo "error: cannot read version from src/version.h" >&2
  exit 1
fi
APP_NAME=$(grep '^#define PPTCOUNTDOWN_APP_NAME ' src/version.h | cut -d '"' -f2)
if [ -z "$APP_NAME" ]; then
  echo "error: cannot read app name from src/version.h" >&2
  exit 1
fi

DIST=${PT_OUT:-${TMPDIR:-/tmp}/pptcountdown-build}
APP="$DIST/$APP_NAME.app"
BIN="$APP/Contents/MacOS/$APP_NAME"

rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS"
sed -e "s/@VERSION@/$VERSION/g" -e "s/@APP_NAME@/$APP_NAME/g" \
  resources/Info.plist.in > "$APP/Contents/Info.plist"

CFLAGS="-O2 -Os -fobjc-arc -mmacosx-version-min=12.0 -arch x86_64 -arch arm64 -fdebug-prefix-map=$ROOT=."
clang $CFLAGS -framework Cocoa -framework Carbon \
  src/core.c src/ui.c src/platform_mac.m -o "$BIN"
strip "$BIN"
codesign --force --deep --sign - "$APP" >/dev/null 2>&1 || true

echo "Built $APP"
