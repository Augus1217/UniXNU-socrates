#!/bin/sh
set -eu
bundle=${1:?expected NativeAdrenoMetal.bundle}
ui=${2:?expected SocratesUI.dylib}
for item in "$bundle" "$ui"; do
    codesign --verify --strict "$item"
    codesign -dv --verbose=4 "$item" 2>&1 | grep -qx 'Page size=16384'
done
xcrun otool -D "$ui" | grep -Fxq '/usr/lib/SocratesUI.dylib'
xcrun otool -l "$bundle/NativeAdrenoMetal" | awk '
    $1 == "cmd" { load = ($2 == "LC_LOAD_DYLIB") }
    load && $1 == "name" && $2 == "/usr/lib/SocratesUI.dylib" { found++ }
    END { exit(found != 1) }
'
python3 - "$bundle/gpu-build.json" "$ui" <<'PY'
import hashlib, json, pathlib, sys
metadata, ui = map(pathlib.Path, sys.argv[1:])
expected = json.loads(metadata.read_bytes()).get('socrates_ui_sha256')
if expected and hashlib.sha256(ui.read_bytes()).hexdigest() != expected:
    sys.exit('SocratesUI digest mismatch')
print('PASS SocratesUI linkage and signatures')
PY
