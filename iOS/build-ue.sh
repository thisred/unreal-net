#!/bin/bash
# UE 5.7 Modern Xcode, iPhone/iPad arm64。只构建未签名 .app，不安装或发布。
set -euo pipefail

die() { printf '%s\n' "$*" >&2; exit 1; }
if [[ $# -gt 1 || ( $# -eq 1 && $1 != --check ) ]]; then
    die "用法  UE_ROOT=/path/to/UE_5.7 UE_DEVELOPER_DIR=/path/to/Xcode.app/Contents/Developer bash iOS/build-ue.sh [--check]"
fi
[[ $(uname -s) == Darwin ]] || die "请在 Mac 上运行此脚本。"
project=$(cd "$(dirname "$0")/.." && pwd)
engine="${UE_ROOT:-/Users/Shared/Epic Games/UE_5.7}/Engine"
uat="$engine/Build/BatchFiles/RunUAT.sh"
runtime="$project/Plugins/OrbitBridge/ThirdParty/IOS"
cd "$project"

# .NET iOS 工作负载和 UE 可能要求不同的 Xcode。仅为 UE 子进程选择工具链。
ue_developer="${UE_DEVELOPER_DIR:-$(xcode-select -p 2>/dev/null || true)}"
check_ue() (
    export DEVELOPER_DIR="$ue_developer"
    blocked=0
    problem() { printf '✗ %s\n' "$*" >&2; blocked=1; }
    plist() { plutil -extract "$2" raw -o - "$1"; }
    version_number() { awk -F. '{print $1 * 1000000 + $2 * 1000 + $3}' <<< "$1"; }

    # 无引擎时先按 UE 5.7.4 的 Apple_SDK.json 诊断，安装后以实际配置为准。
    min=15.2.0
    max=26.9.0
    sdk="$engine/Config/Apple/Apple_SDK.json"
    build="$engine/Build/Build.version"
    if [[ ! -f "$uat" || ! -f "$sdk" || ! -f "$build" ]]; then
        problem "未找到完整的 $engine，请安装 UE 5.7 并勾选 iOS 组件，或将 UE_ROOT 指向含 Engine 的目录。"
    else
        [[ "$(plist "$build" MajorVersion).$(plist "$build" MinorVersion)" == 5.7 ]] || problem "Orbit 需要 UE 5.7。"
        min=$(plist "$sdk" MinVersion)
        max=$(plist "$sdk" MaxVersion)
        if [[ -f "$engine/Build/InstalledBuild.txt" ]]; then
            [[ -d "$engine/Binaries/Mac/UnrealEditor.app" ]] || problem "未找到 Mac 版 UnrealEditor，请验证引擎安装。"
            [[ -f "$engine/Binaries/IOS/UnrealGame-IOS-Shipping.target" ]] || problem "缺少 iOS Shipping 组件，请在 Epic Games Launcher 的引擎选项中勾选 iOS。"
        fi
    fi
    version=$(xcodebuild -version 2>/dev/null | awk '/^Xcode / { print $2 }' || true)
    if [[ -z "$version" ]]; then
        problem "未找到完整 Xcode，请确认 UE_DEVELOPER_DIR 路径并完成 Xcode 首次启动。"
    else
        printf 'UE 工具链为 Xcode %s，支持范围为 %s 至 %s\n' "$version" "$min" "$max"
        number=$(version_number "$version")
        if (( number < $(version_number "$min") || number > $(version_number "$max") )); then
            problem "请并行安装兼容的 Xcode，并设置 UE_DEVELOPER_DIR 指向它的 Contents/Developer。保留 .NET 原有 Xcode。"
        fi
        xcrun --sdk iphoneos --show-sdk-version >/dev/null 2>&1 || problem "请在 Xcode 的 Components 中安装 iOS 平台。"
        if ! xcrun --sdk iphoneos metal -v >/dev/null 2>&1 || ! xcrun --sdk iphoneos --find metallib >/dev/null 2>&1; then
            problem "缺少 Metal 工具链，请在该 Xcode 的 Components 中安装 Metal Toolchain。"
        fi
    fi
    exit "$blocked"
)

check_ue
if [[ ${1:-} == --check ]]; then
    printf 'UE 与 Xcode 预检通过。尚未构建 .NET 或 UE。\n'
    exit 0
fi
bash "$project/iOS/stage-runtime.sh" ios-arm64 "$runtime"

mkdir -p "$project/out/IOS"
archive=$(mktemp -d "$project/out/IOS/Orbit.XXXXXX")
# UBT 的 PostBuildSync 也会调用 xcodebuild，单独传给 UAT 的选项只覆盖 stage 和 package。
export DEVELOPER_DIR="$ue_developer"
export XCODE_XCCONFIG_FILE="$archive/Unsigned.xcconfig"
cat > "$XCODE_XCCONFIG_FILE" <<'EOF'
CODE_SIGNING_ALLOWED = NO
CODE_SIGNING_REQUIRED = NO
CODE_SIGN_IDENTITY =
CODE_SIGN_STYLE = Manual
EOF
bash "$uat" BuildCookRun -project="$project/Orbit.uproject" -nop4 -unattended \
    -platform=IOS -clientconfig=Shipping -build -cook -map=/Engine/Maps/Entry \
    -stage -pak -iostore -package -archive -archivedirectory="$archive" \
    "-xcodebuildoptions=CODE_SIGNING_ALLOWED=NO CODE_SIGNING_REQUIRED=NO CODE_SIGN_IDENTITY="

# UE 5.7 非 Distribution 的 Modern Xcode 归档直接输出 .app。
app=$(find "$archive" -type d -name 'Orbit*.app' -prune -print)
[[ -d "$app" ]] || die "未找到唯一的 Orbit .app，请查看 $archive 及 UAT 日志。"
executable=$(plutil -extract CFBundleExecutable raw -o - "$app/Info.plist")
check_device() {
    xcrun lipo "$1" -verify_arch arm64 && xcrun vtool -show-build "$1" | grep -Eq 'platform[[:space:]]+IOS$' ||
        die "未找到有效的 iOS 真机 arm64 文件 $1"
}
check_device "$app/$executable"
corelib=Frameworks/libcoreclr.framework/System.Private.CoreLib.dll
cmp -s "$runtime/$corelib" "$app/$corelib" || die "请检查 libcoreclr.framework 内的 System.Private.CoreLib.dll。"
diff -qr "$runtime/Managed" "$app/Managed" || die "Managed 目录与打包输入不同，请检查 Xcode 的 Copy Bundle Resources。"
for framework in "$runtime/Frameworks/"*.framework; do
    name=$(basename "$framework" .framework)
    actual=$(plutil -extract CFBundleExecutable raw -o - "$app/Frameworks/$name.framework/Info.plist")
    [[ "$name" == "$actual" ]] || die "Framework 可执行文件名称与 $name 不符。"
    check_device "$app/Frameworks/$name.framework/$name"
done
printf '已检查真机架构、Managed 内容和 Frameworks。未签名应用位于 %s\n' "$app"
