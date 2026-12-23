#!/bin/bash
set -euo pipefail
cd "$(dirname "$0")/.."
export PATH="$HOME/.dotnet:$PATH"
rid=${1:?Expected ios-arm64 or iossimulator-arm64}
dest=${2:?Missing staging directory}
case "$rid" in
    ios-arm64) platform=iPhoneOS; mach=IOS ;;
    iossimulator-arm64) platform=iPhoneSimulator; mach=IOSSIMULATOR ;;
    *) echo "Unsupported RID $rid" >&2; exit 2 ;;
esac
case "${3:-}" in ""|--v1-only) ;; *) exit 2 ;; esac
version=${ORBIT_RUNTIME_VERSION:-11.0.1}
pack="${NUGET_PACKAGES:-$HOME/.nuget/packages}/microsoft.netcore.app.runtime.$rid/$version"
runtime="$pack/runtimes/$rid"
if [[ ! -f "$runtime/native/libcoreclr.dylib" ]]; then
    dotnet restore Managed/Host/Orbit.Host.csproj -r "$rid" -p:RuntimeFrameworkVersion="$version" -p:SelfContained=true
fi
test -f "$runtime/native/libcoreclr.dylib" || { echo "Missing iOS CoreCLR pack $pack" >&2; exit 1; }
mkdir -p "$dest"
dest=$(cd "$dest" && pwd -P)
if [[ (-e "$dest/Managed" || -e "$dest/Frameworks") && ! -f "$dest/.orbit-staged" ]]; then
    echo "Refusing to replace non-Orbit content at $dest" >&2
    exit 1
fi
tmp=$(mktemp -d "$dest/.orbit.XXXXXX")
trap 'rm -rf "$tmp"' EXIT
mkdir -p "$tmp/Managed" "$tmp/Frameworks"
art="$PWD/out/apple/$rid/v1"
dotnet build Managed/Host/Orbit.Host.csproj -c Release --artifacts-path "$art"
dotnet build Managed/Game/Orbit.Game.csproj -c Release --artifacts-path "$art"
cp "$art"/bin/Orbit.Host/release/Orbit.{Host,Bindings,Contracts}.dll "$tmp/Managed/"
cp "$art/bin/Orbit.Game/release/Orbit.Game.dll" "$tmp/Managed/"
if [[ ${3:-} != --v1-only ]]; then
    patch="$PWD/out/apple/$rid/v2"
    dotnet build Managed/Game/Orbit.Game.csproj -c Release -p:PatchVersion=2 --artifacts-path "$patch"
    mkdir "$tmp/Managed/Patch"
    cp "$patch/bin/Orbit.Game/release/Orbit.Game.dll" "$tmp/Managed/Patch/"
fi
cp "$runtime"/lib/net11.0/*.dll "$pack"/{LICENSE,THIRD-PARTY-NOTICES}.TXT "$tmp/Managed/"
for source in "$runtime"/native/{libcoreclr,libSystem.*Native*}.dylib "$runtime"/lib/net11.0/Microsoft.NETCore.App.r2r.dylib; do
    name=$(basename "$source" .dylib)
    dir="$tmp/Frameworks/$name.framework"
    bin="$dir/$name"
    mkdir "$dir"
    cp "$source" "$bin"
    # CoreCLR resolves its bootstrap assembly next to its native image before consulting the TPA list.
    if [[ $name == libcoreclr ]]; then mv "$tmp/Managed/System.Private.CoreLib.dll" "$dir/"; fi
    chmod 755 "$bin"
    xcrun vtool -show-build "$bin" | grep -Eq "platform +$mach$" || { echo "Wrong platform $name" >&2; exit 1; }
    if codesign -d "$bin" 2>/dev/null; then codesign --remove-signature "$bin"; fi
    xcrun install_name_tool -id "@rpath/$name.framework/$name" "$bin"
    cat > "$dir/Info.plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<plist version="1.0"><dict>
<key>CFBundleExecutable</key><string>$name</string>
<key>CFBundleIdentifier</key><string>com.projecta.orbit.$name</string>
<key>CFBundleName</key><string>$name</string>
<key>CFBundlePackageType</key><string>FMWK</string>
<key>CFBundleVersion</key><string>1</string>
<key>CFBundleShortVersionString</key><string>1.0</string>
<key>CFBundleSupportedPlatforms</key><array><string>$platform</string></array>
<key>MinimumOSVersion</key><string>17.0</string>
</dict></plist>
PLIST
    if [[ $rid == iossimulator-arm64 ]]; then codesign --force --sign - --timestamp=none "$dir"; fi
done
touch "$dest/.orbit-staged"
for part in Managed Frameworks; do
    if [[ -e "$dest/$part" ]]; then mv "$dest/$part" "$tmp/old-$part"; fi
    mv "$tmp/$part" "$dest/$part"
done
echo "Staged CoreCLR $version for $rid in $dest"
