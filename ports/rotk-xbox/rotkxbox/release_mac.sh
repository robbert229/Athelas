#!/bin/bash
# release_mac.sh: the macOS (Apple Silicon) release, as release.sh is the Linux one. On a Mac with the Xcode command
# line tools, cmake, ninja and the game in assets/ (as for build.sh), it builds the macos-arm64 preset, then packs
#   release/ROTKXbox-<version>-macos-arm64.zip        a folder of that name: ROTKXbox.app and README.txt
#   release/ROTKXbox-<version>-macos-arm64.dmg        the same folder as a disk image (when hdiutil works here)
#   release/*.sha256                                  each as shasum -a 256 writes it
#   release/ROTKXbox-<version>-macos-arm64.dSYM.zip   the exe's debug information, for reading a crash log
# The .app holds Contents/MacOS/ROTKXbox, Contents/Resources (the icon, lang/, LICENSE.txt, THIRD_PARTY.txt) and the
# Vulkan driver: Contents/Frameworks/libvulkan.1.dylib (the loader) beside each driver's dylib, whose ICD JSON goes in
# Contents/Resources/vulkan/icd.d, where the loader looks inside an .app. They come from VULKAN_DIR, laid out as the
# LunarG Vulkan SDK's macOS folder (lib/libvulkan.1.dylib, share/vulkan/icd.d/*.json); VULKAN_ICDS="a.json b.json"
# picks some of its drivers (default: every one there). No game files go in.
# Signing: ad-hoc (codesign -s -) unless SIGN_IDENTITY names a Developer ID certificate in the keychain, which also
# turns on the hardened runtime that notarisation asks for (notes/mac-linux-plan.md, decision 4).
#   VULKAN_DIR=~/VulkanSDK/1.4.x/macOS ./release_mac.sh
set -e
GAME_EXE=ROTKXbox
PRESET=macos-arm64
VULKAN_DIR=${VULKAN_DIR:-$HOME/athelas-m3/shared/vulkan}
SIGN_IDENTITY=${SIGN_IDENTITY:--}

cd "$(dirname "$(realpath "$0")")"
HERE=$PWD
ROOT=$(cd ../../.. && pwd)
OUT=$HERE/out/build/$PRESET

fail() {
    echo
    echo "  RELEASE FAILED. $1"
    echo
    exit 1
}

[ "$(uname -s)" = Darwin ] || fail "release_mac.sh runs on a Mac (release.sh is the Linux release)."
[ -f assets/default.xbe ] || fail "Put the full game files in $HERE/assets first (as for build.sh)."
[ -f "$VULKAN_DIR/lib/libvulkan.1.dylib" ] ||
    fail "No Vulkan loader at $VULKAN_DIR/lib/libvulkan.1.dylib: set VULKAN_DIR to the Vulkan SDK's macOS folder."

echo "[1/6] Game build ($PRESET)"
./build.sh "$PRESET" || exit 1
APP=$OUT/$GAME_EXE.app
version=$("$APP/Contents/MacOS/$GAME_EXE" --version | awk '{print $NF}')
[ -n "$version" ] || fail "$GAME_EXE --version said nothing."
name=$GAME_EXE-$version-macos-arm64
lipo -archs "$APP/Contents/MacOS/$GAME_EXE" | grep -qw arm64 || fail "$GAME_EXE isn't an arm64 executable."

echo "[2/6] The .app, with the Vulkan driver"
STAGE=$OUT/release/$name
rm -rf "$OUT/release"
mkdir -p "$STAGE" release
ditto "$APP" "$STAGE/$GAME_EXE.app"
B=$STAGE/$GAME_EXE.app/Contents
mkdir -p "$B/Frameworks" "$B/Resources/vulkan/icd.d"
cp -L "$VULKAN_DIR/lib/libvulkan.1.dylib" "$B/Frameworks/libvulkan.1.dylib"
icds=${VULKAN_ICDS:-$(cd "$VULKAN_DIR/share/vulkan/icd.d" 2>/dev/null && ls ./*.json 2>/dev/null | sed 's|^\./||')}
[ -n "$icds" ] || fail "No Vulkan driver (ICD JSON) in $VULKAN_DIR/share/vulkan/icd.d."
for icd in $icds; do
    json=$VULKAN_DIR/share/vulkan/icd.d/$icd
    [ -f "$json" ] || fail "No $json."
    # the driver's dylib, as its JSON names it (relative to the JSON, or a bare name in lib/), goes in Frameworks;
    # the JSON in the bundle names it from where the JSON now is
    lib=$(python3 -c 'import json,sys; print(json.load(open(sys.argv[1]))["ICD"]["library_path"])' "$json")
    case "$lib" in
        /*) src=$lib ;;
        */*) src=$(dirname "$json")/$lib ;;
        *) src=$VULKAN_DIR/lib/$lib ;;
    esac
    [ -f "$src" ] || fail "$icd names $lib, which isn't there ($src)."
    cp -L "$src" "$B/Frameworks/$(basename "$lib")"
    python3 - "$json" "$B/Resources/vulkan/icd.d/$icd" "../../../Frameworks/$(basename "$lib")" <<'EOF'
import json, sys
d = json.load(open(sys.argv[1]))
d["ICD"]["library_path"] = sys.argv[3]
json.dump(d, open(sys.argv[2], "w"), indent=4)
EOF
    echo "      $icd: $(basename "$lib")"
done
cp mac/README.txt "$STAGE/README.txt"

echo "[3/6] Debug information"
# dsymutil gathers it from the build's object files; the exe then keeps its symbols only
dsymutil "$B/MacOS/$GAME_EXE" -o "$OUT/release/$name.dSYM" || fail "dsymutil failed."
strip -S "$B/MacOS/$GAME_EXE"
rm -f "release/$name.dSYM.zip"
ditto -c -k --keepParent "$OUT/release/$name.dSYM" "release/$name.dSYM.zip"

echo "[4/6] Signing ($([ "$SIGN_IDENTITY" = - ] && echo ad-hoc || echo "$SIGN_IDENTITY"))"
# the dylibs first, then the .app around them. A Developer ID adds the hardened runtime and a timestamp; ad-hoc
# can't take the hardened runtime (its library validation would refuse the ad-hoc dylibs)
opts=()
[ "$SIGN_IDENTITY" = - ] || opts=(--options runtime --timestamp)
for f in "$B"/Frameworks/*.dylib; do codesign --force -s "$SIGN_IDENTITY" "${opts[@]}" "$f"; done
codesign --force --deep -s "$SIGN_IDENTITY" "${opts[@]}" "$STAGE/$GAME_EXE.app"
codesign --verify --deep --strict "$STAGE/$GAME_EXE.app" || fail "codesign --verify failed."

# no game files: nothing of the disc's in the folder
if find "$STAGE" \( -iname '*.xbe' -o -iname '*.iso' -o -iname '*.xmv' -o -iname '*.xwb' -o -iname assets \) | grep -q .; then
    fail "Game files are in $STAGE."
fi

echo "[5/6] .zip"
rm -f "release/$name.zip" "release/$name.zip.sha256"
(cd "$OUT/release" && ditto -c -k --sequesterRsrc --keepParent "$name" "$HERE/release/$name.zip")
(cd release && shasum -a 256 "$name.zip" >"$name.zip.sha256")

echo "[6/6] .dmg"
rm -f "release/$name.dmg" "release/$name.dmg.sha256"
if hdiutil create -quiet -volname "ROTK Xbox $version" -srcfolder "$STAGE" -fs HFS+ -format UDZO -ov "release/$name.dmg"; then
    codesign --force -s "$SIGN_IDENTITY" "release/$name.dmg"
    (cd release && shasum -a 256 "$name.dmg" >"$name.dmg.sha256")
    dmg="  .dmg: $HERE/release/$name.dmg ($(du -h "release/$name.dmg" | cut -f1))"
else
    dmg="  .dmg: hdiutil couldn't make one here (over SSH it may need the user's session); the .zip is enough"
fi

echo
echo "  .zip: $HERE/release/$name.zip ($(du -h "release/$name.zip" | cut -f1))"
echo "$dmg"
echo "  Put the game (an .iso, or a folder named assets) beside ROTKXbox.app, or start it and choose where it is."
echo "  Settings, saves and logs: ~/Library/Application Support/Athelas/rotk-xbox (a portable.txt beside the .app"
echo "  keeps them beside it)"
echo
