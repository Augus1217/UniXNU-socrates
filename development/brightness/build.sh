#!/bin/bash
# Build both iOS libraries without modifying the shared UniXNU checkout.
set -euo pipefail
: "${UNIXNU_ROOT:?Set UNIXNU_ROOT to the UniXNU checkout}"
here=$(cd "$(dirname "$0")" && pwd)
output=${1:-"$here/../../.cache/brightness"}
mkdir -p "$output"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/scripts/appsync"
git -C "$UNIXNU_ROOT" show HEAD:scripts/appsync/BacklightMode.m > "$tmp/scripts/appsync/BacklightMode.m"
(cd "$tmp" && patch -s -F0 -p1 < "$here/../local-patches/unixnu-backlight-mode.patch")
sdk=$(xcrun --sdk iphoneos --show-sdk-path)
flags=(-target arm64e-apple-ios27.0 -isysroot "$sdk" -fobjc-arc -O2 -Wall -Wextra -Werror -framework IOKit -dynamiclib)
xcrun clang "${flags[@]}" -framework Foundation -framework CoreGraphics "$here/../socrates-ui/SocratesUI.m" \
    -install_name /usr/lib/SocratesUI.dylib -o "$tmp/SocratesUI.dylib"
xcrun clang "${flags[@]}" -I "$here" -framework CoreFoundation -Wl,-reexport_framework,Foundation \
    "$tmp/scripts/appsync/BacklightMode.m" -install_name /usr/lib/UniXNUBacklight.dylib \
    -compatibility_version 3000.0.0 -current_version 5027.0.69 -o "$tmp/UniXNUBacklight.dylib"
xcrun codesign --force --sign - --pagesize 16384 --identifier org.unixnu.socrates.ui "$tmp/SocratesUI.dylib"
xcrun codesign --force --sign - --pagesize 16384 --identifier org.unixnu.backlight "$tmp/UniXNUBacklight.dylib"
cp "$tmp/SocratesUI.dylib" "$tmp/UniXNUBacklight.dylib" "$output/"
