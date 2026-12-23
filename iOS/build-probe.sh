#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
rid=${1:-iossimulator-arm64}
case "$rid" in
    ios-arm64) sdk=iphoneos; platform=iPhoneOS; target=arm64-apple-ios17.0 ;;
    iossimulator-arm64) sdk=iphonesimulator; platform=iPhoneSimulator; target=arm64-apple-ios17.0-simulator ;;
    *) echo "Unsupported RID $rid" >&2; exit 2 ;;
esac
dir="$PWD/out/apple/$rid"
mkdir -p "$dir"
tmp=$(mktemp -d "$dir/.build.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
app="$tmp/OrbitProbe.app"
host=Plugins/OrbitBridge/Source/OrbitBridge/Private/IOS
bash iOS/stage-runtime.sh "$rid" "$app" "${2:-}"
rm "$app/.orbit-staged"
# Match UE 5.7's ObjC++ module settings and IOSToolChain framework search paths.
flags=(-target "$target" -isysroot "$(xcrun --sdk "$sdk" --show-sdk-path)" -std=c++20 -O2 -Wall -Wextra -Werror)
frameworks=(-F "$app/Frameworks")
for path in "$app"/Frameworks/*.framework; do
    frameworks+=(-framework "$(basename "$path" .framework)")
done
xcrun --sdk "$sdk" clang++ "${flags[@]}" -fno-objc-arc -fno-objc-exceptions -fno-exceptions -fno-rtti \
    -c "$host/OrbitAppleRuntime.mm" -o "$tmp/host.o"
xcrun --sdk "$sdk" clang++ "${flags[@]}" -fobjc-arc -Wno-unused-parameter -I"$host" \
    "$tmp/host.o" iOS/Probe/*.mm "${frameworks[@]}" -framework UIKit -framework Foundation \
    -framework CoreGraphics -framework QuartzCore -Wl,-rpath,@executable_path/Frameworks -o "$app/OrbitProbe"
cat > "$app/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>OrbitProbe</string>
<key>CFBundleIdentifier</key><string>com.projecta.orbitprobe</string>
<key>CFBundleName</key><string>OrbitProbe</string>
<key>CFBundleDisplayName</key><string>Orbit Probe</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>CFBundleVersion</key><string>1</string>
<key>CFBundleShortVersionString</key><string>1.0</string>
<key>CFBundleSupportedPlatforms</key><array><string>$platform</string></array>
<key>MinimumOSVersion</key><string>17.0</string>
<key>UIDeviceFamily</key><array><integer>1</integer></array>
<key>UISupportedInterfaceOrientations</key><array><string>UIInterfaceOrientationPortrait</string></array>
<key>UILaunchScreen</key><dict/>
<key>UIApplicationSceneManifest</key><dict>
<key>UIApplicationSupportsMultipleScenes</key><false/>
</dict>
</dict></plist>
PLIST
if [[ $rid == iossimulator-arm64 ]]; then
    codesign --force --sign - --timestamp=none "$app"
    codesign --verify --deep --strict "$app"
elif codesign -d "$app/OrbitProbe" 2>/dev/null; then
    codesign --remove-signature "$app/OrbitProbe"
fi
xcrun vtool -show-build "$app/OrbitProbe"
if [[ -e "$dir/OrbitProbe.app" ]]; then mv "$dir/OrbitProbe.app" "$tmp/old.app"; fi
mv "$app" "$dir/OrbitProbe.app"
echo "$dir/OrbitProbe.app"
