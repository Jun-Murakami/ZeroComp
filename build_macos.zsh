#!/bin/zsh

# ZeroComp macOS Release Build Script (zsh)
# - WebUI のビルド → JUCE (Xcode) で VST3/AU/Standalone をビルド
# - コード署名（Hardened Runtime）→ Notary Tool でノータライズ → ステープル
# - Windows 用スクリプト(build_windows_release.ps1)の体裁に合わせて段階表示・要約を出力

set -e
set -u
set -o pipefail

#============================================
#  出力用の装飾関数（PowerShell版に近い体裁）
#============================================
color_cyan="\033[36m"
color_yellow="\033[33m"
color_green="\033[32m"
color_red="\033[31m"
color_gray="\033[90m"
color_reset="\033[0m"

echo_header() {
    echo ""
    echo -e "${color_cyan}============================================${color_reset}"
    echo -e "${color_cyan}   $1${color_reset}"
    echo -e "${color_cyan}============================================${color_reset}"
    echo ""
}

echo_step() {
    echo -e "${color_yellow}► $1${color_reset}"
}

echo_success() {
    echo -e "${color_green}✓ $1${color_reset}"
}

echo_error() {
    echo -e "${color_red}✗ $1${color_reset}" 1>&2
}

#============================================
#  設定と前提
#============================================
# - バージョンはリポジトリ直下の VERSION から取得
# - 署名には Developer ID Application 証明書が必要
# - ノータライズには notarytool の資格情報が必要
#   (優先1) App Store Connect API キー: APPLE_API_KEY_PATH / APPLE_API_KEY_ID(/APPLE_API_KEY) / APPLE_API_ISSUER
#           例) xcrun notarytool submit ... --key "$APPLE_API_KEY_PATH" --key-id "$APPLE_API_KEY_ID" --issuer "$APPLE_API_ISSUER" --wait
#   (優先2) Keychain プロファイル: NOTARYTOOL_PROFILE
#   (優先3) Apple ID 直指定: APPLE_ID / APP_PASSWORD / TEAM_ID
#
# 必須環境変数:
#   CODESIGN_IDENTITY : 例) "Developer ID Application: Your Name (TEAMID)"
#   どれか一つ:
#     (A) APPLE_API_KEY_PATH / APPLE_API_KEY_ID(/APPLE_API_KEY) / APPLE_API_ISSUER
#     (B) NOTARYTOOL_PROFILE
#     (C) APPLE_ID / APP_PASSWORD / TEAM_ID
#
# 任意環境変数:
#   ENTITLEMENTS_PATH : 付与する entitlements の .plist パス
#   CODESIGN_DEEP     : "1" で --deep を付与
#   SKIP_WEBUI        : "1" で WebUI ビルドをスキップ

CONFIGURATION="Release"

while [[ $# -gt 0 ]]; do
    case "$1" in
        --config|-c)
            CONFIGURATION="${2:-Release}"
            shift 2
            ;;
        --skip-webui)
            export SKIP_WEBUI="1"
            shift 1
            ;;
        *)
            echo_error "Unknown argument: $1"
            exit 1
            ;;
    esac
done

SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
ROOT_DIR="${SCRIPT_DIR}"
VERSION_FILE="${ROOT_DIR}/VERSION"

if [[ ! -f "${VERSION_FILE}" ]]; then
    echo_error "VERSION file not found: ${VERSION_FILE}"
    exit 1
fi

VERSION="$(cat "${VERSION_FILE}" | tr -d '\r' | tr -d '\n')"
BUILD_DATE="$(date +%Y-%m-%d)"

# Load .env file if present (KEY=VALUE format, one per line)
ENV_FILE="${ROOT_DIR}/.env"
if [[ -f "${ENV_FILE}" ]]; then
    echo -e "${color_gray}Loading environment variables from .env ...${color_reset}"
    while IFS= read -r line || [[ -n "$line" ]]; do
        line="${line%$'\r'}"       # strip trailing CR (CRLF .env で値末尾に \r が混入し PACE 認証等が壊れるのを防ぐ)
        line="${line## }"          # trim leading
        line="${line%% }"          # trim trailing
        [[ -z "$line" || "$line" == \#* ]] && continue
        key="${line%%=*}"
        value="${line#*=}"
        value="${value#\"}" ; value="${value%\"}"   # strip surrounding quotes
        value="${value#\'}" ; value="${value%\'}"
        # .env が優先 (build_windows.ps1 と同じ理由: シェル設定や先に回した別製品のスクリプトで
        # export された値が残っていると、別製品の Wrap Config で AAX に署名してしまう)。差があれば表示。
        if [[ -n "${(P)key:-}" && "${(P)key}" != "$value" ]]; then
            echo -e "${color_yellow}  .env overrides inherited ${key}${color_reset}"
        fi
        export "$key=$value"
    done < "${ENV_FILE}"
fi

echo_header "ZeroComp ${VERSION} Build Script (macOS zsh)"

# Xcode 27 cannot target anything older than macOS 12, and the release supports 10.15: use Xcode 16.4
# for this process only (xcode-select stays as it is). Set DEVELOPER_DIR to use another one.
export DEVELOPER_DIR="${DEVELOPER_DIR:-/Applications/Xcode_16.4.app/Contents/Developer}"
if [[ ! -d "${DEVELOPER_DIR}" ]]; then
    echo_error "Xcode not found: ${DEVELOPER_DIR}. Install Xcode 16.4 or set DEVELOPER_DIR."
    exit 1
fi
echo_step "Using developer tools: ${DEVELOPER_DIR}"
xcodebuild -version
MACOS_SDK_PATH="$(xcrun --sdk macosx --show-sdk-path)"
SDK_MIN_MACOS="$(/usr/libexec/PlistBuddy -c 'Print :SupportedTargets:macosx:MinimumDeploymentTarget' "${MACOS_SDK_PATH}/SDKSettings.plist")"
autoload -Uz is-at-least
if ! is-at-least "${SDK_MIN_MACOS}" 10.15; then
    echo_error "The selected SDK needs macOS ${SDK_MIN_MACOS} or later, and the release supports 10.15. Use Xcode 16.4."
    exit 1
fi

# ディレクトリ設定
WEBUI_DIR="${ROOT_DIR}/webui"
BUILD_DIR="${ROOT_DIR}/build"
OUTPUT_DIR="${ROOT_DIR}/releases/${VERSION}/macOS"
AAX_SDK_PATH="${ROOT_DIR}/aax-sdk"

# Check AAX SDK
echo_step "Checking AAX SDK..."
if [[ -f "${AAX_SDK_PATH}/Interfaces/AAX.h" ]]; then
    echo_success "AAX SDK found - AAX will be built"
    BUILD_AAX=1
    
    # Build AAX Library (Universal Binary)
    echo_step "Building AAX Library (Universal Binary)..."
    AAX_LIBRARY_BUILD_DIR="${AAX_SDK_PATH}/Libs/AAXLibrary/build"
    
    # Clean existing build
    if [[ -d "${AAX_LIBRARY_BUILD_DIR}" ]]; then
        echo "  Cleaning existing AAX Library build..." 
        rm -rf "${AAX_LIBRARY_BUILD_DIR}"
    fi
    
    mkdir -p "${AAX_LIBRARY_BUILD_DIR}"
    cd "${AAX_LIBRARY_BUILD_DIR}"
    
    # Directory for Universal Binary
    AAX_LIB_DIR="${AAX_SDK_PATH}/Libs/x86_64_arm64/Release"
    
    echo "  Configuring AAX Library with CMake (Universal Binary)..."
    cmake .. -G Xcode \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_OSX_ARCHITECTURES="x86_64;arm64"
    if [[ $? -ne 0 ]]; then
        echo_error "Failed to configure AAX Library"
        exit 1
    fi
    
    echo "  Building AAX Library (Release, Universal Binary)..."
    cmake --build . --config Release -- -parallelizeTargets
    if [[ $? -ne 0 ]]; then
        echo_error "Failed to build AAX Library"
        exit 1
    fi
    
    # Copy library to expected location
    BUILT_LIB="${AAX_LIBRARY_BUILD_DIR}/Release/libAAXLibrary.a"
    if [[ -f "${BUILT_LIB}" ]]; then
        mkdir -p "${AAX_LIB_DIR}"
        cp "${BUILT_LIB}" "${AAX_LIB_DIR}/"
        
        # Verify Universal Binary
        echo "  Checking architecture of built library..."
        lipo -info "${AAX_LIB_DIR}/libAAXLibrary.a"
        
        echo_success "AAX Library build completed (Universal Binary)"
    else
        echo_error "AAX Library build output not found"
        exit 1
    fi
    
    cd "${ROOT_DIR}"
else
    echo -e "${color_yellow}AAX SDK not found: ${AAX_SDK_PATH} - AAX will be skipped${color_reset}"
    BUILD_AAX=0
fi

echo_step "Creating output directories..."
mkdir -p "${OUTPUT_DIR}"
echo_success "Output directories created"

#============================================
# Step 1: WebUI を本番ビルド
#============================================
echo_header "Step 1: Building WebUI for production"

if [[ "${SKIP_WEBUI:-0}" != "1" ]]; then
    if [[ ! -d "${WEBUI_DIR}" ]]; then
        echo_error "WebUI directory not found: ${WEBUI_DIR}"
        exit 1
    fi

    # Remove previous build artifacts
    UI_PUBLIC_DIR="${ROOT_DIR}/plugin/ui/public"
    if [[ -d "${UI_PUBLIC_DIR}" ]]; then
        echo_step "Removing previous WebUI output..."
        rm -rf "${UI_PUBLIC_DIR}"
        echo_success "Cleanup completed"
    fi

    pushd "${WEBUI_DIR}" >/dev/null

    # Always install/refresh deps (Syncthing-synced tree; node_modules may be stale).
    echo_step "Installing npm dependencies..."
    npm install --no-audit --no-fund

    # Build
    echo_step "Building WebUI..."
    npm run build
    echo_success "WebUI build completed"

    popd >/dev/null

    if [[ ! -f "${ROOT_DIR}/plugin/ui/public/index.html" ]]; then
        echo_error "WebUI build output not found (plugin/ui/public/index.html)"
        exit 1
    fi
else
    echo_step "Skipping WebUI build due to SKIP_WEBUI=1"
fi

echo -e "${color_gray}Output: ${ROOT_DIR}/plugin/ui/public${color_reset}"

#============================================
# Step 2: CMake (Xcode) で VST3/AU/Standalone (+ AAX) をビルド
#============================================
if [[ ${BUILD_AAX} -eq 1 ]]; then
    echo_header "Step 2: Building Plugins (VST3/AU/Standalone/CLAP/AAX)"
else
    echo_header "Step 2: Building Plugins (VST3/AU/Standalone/CLAP)"
fi

# Clean existing artifacts (detect permission issues early)
EXISTING_ARTIFACTS_DIR="${BUILD_DIR}/plugin/ZeroComp_artefacts/${CONFIGURATION}"
if [[ -d "${EXISTING_ARTIFACTS_DIR}" ]]; then
    echo_step "Removing existing plugin artifacts..."
    if rm -rf "${EXISTING_ARTIFACTS_DIR}"; then
        echo_success "Old artifacts removed"
    else
        echo_error "Failed to remove old artifacts. Please check ownership and permissions."
        exit 1
    fi
fi

# CMake configuration (Universal Binary)
echo_step "CMake configuration (${CONFIGURATION}, Universal Binary)..."
# Do not reuse the compiler and SDK of another Xcode. JUCE's helper tool keeps a cache of its own.
rm -rf "${BUILD_DIR}/JUCE/tools"
cmake --fresh -S "${ROOT_DIR}" -B "${BUILD_DIR}" \
    -G Xcode \
    -DCMAKE_BUILD_TYPE="${CONFIGURATION}" \
    -DCMAKE_OSX_ARCHITECTURES="x86_64;arm64" \
    -DZEROCOMP_COPY_PLUGIN_AFTER_BUILD=OFF

echo_step "Executing build..."
if [[ ${BUILD_AAX} -eq 1 ]]; then
    cmake --build "${BUILD_DIR}" --config "${CONFIGURATION}" --target ZeroComp_VST3 ZeroComp_AU ZeroComp_Standalone ZeroComp_CLAP ZeroComp_AAX
else
    cmake --build "${BUILD_DIR}" --config "${CONFIGURATION}" --target ZeroComp_VST3 ZeroComp_AU ZeroComp_Standalone ZeroComp_CLAP
fi
echo_success "Plugin build completed"

# Artifact paths
ARTIFACTS_DIR="${BUILD_DIR}/plugin/ZeroComp_artefacts/${CONFIGURATION}"

# Verify Universal Binary
echo_step "Checking architecture of built plugins..."
if [[ -f "${ARTIFACTS_DIR}/VST3/ZeroComp.vst3/Contents/MacOS/ZeroComp" ]]; then
    echo "  VST3:"
    lipo -info "${ARTIFACTS_DIR}/VST3/ZeroComp.vst3/Contents/MacOS/ZeroComp"
fi
if [[ -f "${ARTIFACTS_DIR}/AU/ZeroComp.component/Contents/MacOS/ZeroComp" ]]; then
    echo "  AU:"
    lipo -info "${ARTIFACTS_DIR}/AU/ZeroComp.component/Contents/MacOS/ZeroComp"
fi
if [[ -f "${ARTIFACTS_DIR}/Standalone/ZeroComp.app/Contents/MacOS/ZeroComp" ]]; then
    echo "  Standalone:"
    lipo -info "${ARTIFACTS_DIR}/Standalone/ZeroComp.app/Contents/MacOS/ZeroComp"
fi
if [[ -f "${ARTIFACTS_DIR}/CLAP/ZeroComp.clap/Contents/MacOS/ZeroComp" ]]; then
    echo "  CLAP:"
    lipo -info "${ARTIFACTS_DIR}/CLAP/ZeroComp.clap/Contents/MacOS/ZeroComp"
fi
if [[ ${BUILD_AAX} -eq 1 ]] && [[ -f "${ARTIFACTS_DIR}/AAX/ZeroComp.aaxplugin/Contents/MacOS/ZeroComp" ]]; then
    echo "  AAX:"
    lipo -info "${ARTIFACTS_DIR}/AAX/ZeroComp.aaxplugin/Contents/MacOS/ZeroComp"
fi
echo_success "Architecture verification completed"
SRC_VST3="${ARTIFACTS_DIR}/VST3/ZeroComp.vst3"
SRC_AU="${ARTIFACTS_DIR}/AU/ZeroComp.component"
SRC_APP="${ARTIFACTS_DIR}/Standalone/ZeroComp.app"
SRC_CLAP="${ARTIFACTS_DIR}/CLAP/ZeroComp.clap"

if [[ ! -d "${SRC_VST3}" ]]; then echo_error "VST3 not found: ${SRC_VST3}"; exit 1; fi
if [[ ! -d "${SRC_AU}" ]]; then echo_error "AU not found: ${SRC_AU}"; exit 1; fi
if [[ ! -d "${SRC_APP}" ]]; then echo_error "Standalone not found: ${SRC_APP}"; exit 1; fi
if [[ ! -d "${SRC_CLAP}" ]]; then echo_error "CLAP not found: ${SRC_CLAP}"; exit 1; fi

# AAX check
if [[ ${BUILD_AAX} -eq 1 ]]; then
    SRC_AAX="${ARTIFACTS_DIR}/AAX/ZeroComp.aaxplugin"
    if [[ ! -d "${SRC_AAX}" ]]; then echo_error "AAX not found: ${SRC_AAX}"; exit 1; fi
fi

echo_step "Collecting artifacts..."
DEST_VST3="${OUTPUT_DIR}/ZeroComp.vst3"
DEST_AU="${OUTPUT_DIR}/ZeroComp.component"
DEST_APP="${OUTPUT_DIR}/ZeroComp.app"
DEST_CLAP="${OUTPUT_DIR}/ZeroComp.clap"

rm -rf "${DEST_VST3}" "${DEST_AU}" "${DEST_APP}" "${DEST_CLAP}"
cp -R "${SRC_VST3}" "${DEST_VST3}"
cp -R "${SRC_AU}" "${DEST_AU}"
cp -R "${SRC_APP}" "${DEST_APP}"
cp -R "${SRC_CLAP}" "${DEST_CLAP}"

if [[ ${BUILD_AAX} -eq 1 ]]; then
    DEST_AAX="${OUTPUT_DIR}/ZeroComp.aaxplugin"
    rm -rf "${DEST_AAX}"
    cp -R "${SRC_AAX}" "${DEST_AAX}"
fi

echo_success "Artifacts copied successfully"

#============================================
# Step 2.5: 各フォーマットの CFBundleIdentifier を一意化
#   JUCE は BUNDLE_ID を VST3/AU/Standalone/AAX すべてに同一適用するため、
#   pkg 内のバンドル ID が衝突し、macOS インストーラで「コンポーネントを 1 つ
#   しかオフにできない／2 つ目を外すと別が復活する」不具合が起きる。
#   コード署名は Info.plist をシールするので、必ず署名前に書き換える。
#============================================
echo_header "Step 2.5: Making CFBundleIdentifier unique per format"

set_unique_bundle_id() {
    local bundle_path="$1"
    local suffix="$2"
    local plist="${bundle_path}/Contents/Info.plist"
    if [[ ! -f "${plist}" ]]; then
        echo_error "Info.plist not found: ${plist}"
        exit 1
    fi
    local base
    base="$(/usr/libexec/PlistBuddy -c "Print :CFBundleIdentifier" "${plist}")"
    # 再実行時に二重付与しない（DEST は毎回作り直されるので通常は素の ID）
    if [[ "${base}" == *."${suffix}" ]]; then
        echo "  $(basename "${bundle_path}"): ${base} (already unique)"
        return
    fi
    /usr/libexec/PlistBuddy -c "Set :CFBundleIdentifier ${base}.${suffix}" "${plist}"
    echo "  $(basename "${bundle_path}"): ${base} -> ${base}.${suffix}"
}

set_unique_bundle_id "${DEST_VST3}" "vst3"
set_unique_bundle_id "${DEST_AU}"   "au"
set_unique_bundle_id "${DEST_APP}"  "app"
set_unique_bundle_id "${DEST_CLAP}" "clap"
if [[ ${BUILD_AAX} -eq 1 ]]; then
    set_unique_bundle_id "${DEST_AAX}" "aax"
fi
echo_success "CFBundleIdentifier uniquification completed"

#============================================
# Step 3: コード署名（Hardened Runtime）
#============================================
echo_header "Step 3: Code Signing"

# Auto-detect CODESIGN_IDENTITY if not set (Developer ID Application priority, filter by CODESIGN_TEAM_ID)
if [[ -z "${CODESIGN_IDENTITY:-}" ]]; then
    echo_step "CODESIGN_IDENTITY not set, attempting auto-detection..."
    if [[ -n "${CODESIGN_TEAM_ID:-}" ]]; then
        CODESIGN_IDENTITY=$(security find-identity -v -p codesigning 2>/dev/null | awk -v team="${CODESIGN_TEAM_ID}" -F '"' '/Developer ID Application:/ && $0 ~ team {print $2; exit}') || true
    fi
    if [[ -z "${CODESIGN_IDENTITY:-}" ]]; then
        CODESIGN_IDENTITY=$(security find-identity -v -p codesigning 2>/dev/null | awk -F '"' '/Developer ID Application:/ {print $2; exit}') || true
    fi
    if [[ -n "${CODESIGN_IDENTITY:-}" ]]; then
        echo_success "Auto-selected signing ID: ${CODESIGN_IDENTITY}"
    else
        echo_error "CODESIGN_IDENTITY is not set. Example: \"Developer ID Application: Your Name (TEAMID)\""
        echo -e "${color_gray}Available signing IDs:${color_reset}"
        security find-identity -v -p codesigning || true
        exit 1
    fi
fi

sign_bundle() {
    local bundle_path="$1"
    local entitlements_args=()
    local deep_args=()

    # Apply Hardened Runtime (--options runtime). Add entitlements if needed.
    if [[ -n "${ENTITLEMENTS_PATH:-}" && -f "${ENTITLEMENTS_PATH}" ]]; then
        entitlements_args=(--entitlements "${ENTITLEMENTS_PATH}")
    fi
    if [[ "${CODESIGN_DEEP:-0}" == "1" ]]; then
        deep_args=(--deep)
    fi

    # Sign the executable inside the bundle first (if it exists)
    local main_binary="${bundle_path}/Contents/MacOS/$(basename "${bundle_path}" .app | sed 's/\\.vst3$//' | sed 's/\\.component$//')"
    if [[ -f "${main_binary}" ]]; then
        codesign --force --timestamp --options runtime "${entitlements_args[@]}" "${deep_args[@]}" --sign "${CODESIGN_IDENTITY}" "${main_binary}"
    fi

    # Sign the bundle
    codesign --force --timestamp --options runtime "${entitlements_args[@]}" "${deep_args[@]}" --sign "${CODESIGN_IDENTITY}" "${bundle_path}"

    # Verify (deep/strict)
    codesign --verify --deep --strict --verbose=2 "${bundle_path}"
}

echo_step "Signing VST3..."
sign_bundle "${DEST_VST3}"
echo_success "VST3 signing OK"

echo_step "Signing AU..."
sign_bundle "${DEST_AU}"
echo_success "AU signing OK"

echo_step "Signing Standalone..."
sign_bundle "${DEST_APP}"
echo_success "Standalone signing OK"

echo_step "Signing CLAP..."
sign_bundle "${DEST_CLAP}"
echo_success "CLAP signing OK"

if [[ ${BUILD_AAX} -eq 1 ]]; then
    echo_step "Signing AAX..."
    sign_bundle "${DEST_AAX}"
    echo_success "AAX signing OK (unsigned developer build)"
fi

#============================================
# Step 3.5: AAX PACE 署名（wraptool sign, 任意）
#============================================
if [[ ${BUILD_AAX} -eq 1 ]]; then
    echo_header "Step 3.5: PACE Eden 署名 (AAX macOS)"

    # PACE アカウント情報と WCGUID は .env (または環境変数) から取得。
    # Windows 側 build_windows.ps1 と揃えた変数名セット:
    #   PACE_USERNAME     : iLok アカウント名
    #   PACE_PASSWORD     : iLok パスワード
    #   PACE_ORGANIZATION : PACE Central Web で発行された WCGUID (プラグインごとに固有)
    # 旧スクリプト互換のため PACE_WCGUID が設定されていて PACE_ORGANIZATION が未設定なら
    # それを採用する。
    PACE_ORGANIZATION_EFFECTIVE="${PACE_ORGANIZATION:-${PACE_WCGUID:-}}"

    # Guess wraptool location (can be overridden)
    WRAPTOOL_PATH_CANDIDATES=()
    if [[ -n "${WRAPTOOL_PATH:-}" ]]; then
        WRAPTOOL_PATH_CANDIDATES+=("${WRAPTOOL_PATH}")
    fi
    # PACE Code Signing for AAX SDK v6 (2026-09、Versions/6/bin/) を先に探し、無ければ v5.10。
    # v5 の WCGUID は v6 の wraptool でも使える (build_windows.ps1 と同じ)。
    WRAPTOOL_PATH_CANDIDATES+=(
        "/Applications/PACEAntiPiracy/Eden/Fusion/Versions/6/bin/wraptool"
        "/Applications/PACE Anti-Piracy/Eden/Fusion/Versions/6/bin/wraptool"
        "/Applications/PACEAntiPiracy/Eden/Fusion/Versions/5/bin/wraptool"
        "/Applications/PACE Anti-Piracy/Eden/Fusion/Versions/5/bin/wraptool"
        "/Applications/PACEAntiPiracy/Eden/Fusion/Versions/5/wraptool"
        "/Applications/PACE Anti-Piracy/Eden/Fusion/Versions/5/wraptool"
        "/usr/local/bin/wraptool"
        "/opt/local/bin/wraptool"
    )

    FOUND_WRAPTOOL=""
    for p in "${WRAPTOOL_PATH_CANDIDATES[@]}"; do
        if [[ -x "$p" ]]; then
            FOUND_WRAPTOOL="$p"
            break
        fi
    done

    # 必須環境変数チェック（Windows 側と同じセット）
    MISSING_PACE_VARS=()
    [[ -z "${PACE_USERNAME:-}" ]]              && MISSING_PACE_VARS+=("PACE_USERNAME")
    [[ -z "${PACE_PASSWORD:-}" ]]              && MISSING_PACE_VARS+=("PACE_PASSWORD")
    [[ -z "${PACE_ORGANIZATION_EFFECTIVE}" ]]  && MISSING_PACE_VARS+=("PACE_ORGANIZATION")

    # PACE 署名が失敗/スキップされると未ラップ AAX が出荷され、Pro Tools に拒否される。
    # リリースでは致命エラーで停止する。意図的に未署名 dev ビルドを作る場合のみ
    # ALLOW_UNSIGNED_AAX=1 で明示的に回避できる。
    if [[ -z "${FOUND_WRAPTOOL}" ]]; then
        if [[ "${ALLOW_UNSIGNED_AAX:-0}" == "1" ]]; then
            echo -e "${color_yellow}wraptool not found. Skipping AAX PACE signing (ALLOW_UNSIGNED_AAX=1).${color_reset}"
        else
            echo_error "wraptool not found. Cannot PACE-sign AAX (Pro Tools will reject an unsigned AAX). Set WRAPTOOL_PATH, or set ALLOW_UNSIGNED_AAX=1 for an intentional unsigned dev build."
            exit 1
        fi
    elif (( ${#MISSING_PACE_VARS[@]} > 0 )); then
        if [[ "${ALLOW_UNSIGNED_AAX:-0}" == "1" ]]; then
            echo -e "${color_yellow}Missing PACE credentials: ${MISSING_PACE_VARS[*]}. Skipping AAX PACE signing (ALLOW_UNSIGNED_AAX=1).${color_reset}"
        else
            echo_error "Missing PACE credentials: ${MISSING_PACE_VARS[*]}. Set them in .env (project root) or export them, or set ALLOW_UNSIGNED_AAX=1 for an intentional unsigned dev build."
            exit 1
        fi
    else
        echo_step "Using wraptool to apply iLok signing to AAX..."

        # Build signing arguments
        WRAP_ARGS=(
            sign
            --verbose
            --account "${PACE_USERNAME}"
            --password "${PACE_PASSWORD}"
            --wcguid "${PACE_ORGANIZATION_EFFECTIVE}"
            --signid "${CODESIGN_IDENTITY}"
            --dsigharden
            --dsig1-compat on
            --in "${DEST_AAX}"
            --out "${DEST_AAX}"
        )

        # パスワードをログに出さないよう、コマンドダンプは抑制する
        echo -e "${color_gray}wraptool command: ${FOUND_WRAPTOOL} sign --verbose --account ${PACE_USERNAME} --password *** --wcguid ${PACE_ORGANIZATION_EFFECTIVE} --signid ${CODESIGN_IDENTITY} --dsigharden --dsig1-compat on --in ${DEST_AAX} --out ${DEST_AAX}${color_reset}"
        if ! "${FOUND_WRAPTOOL}" "${WRAP_ARGS[@]}"; then
            echo_error "AAX PACE signing failed. Pro Tools will reject an unsigned AAX. Check PACE account/password/WCGUID (note: a CRLF .env can corrupt these values with a trailing \\r)."
            [[ "${ALLOW_UNSIGNED_AAX:-0}" == "1" ]] || exit 1
            echo -e "${color_yellow}Continuing with unsigned AAX (ALLOW_UNSIGNED_AAX=1).${color_reset}"
        elif [[ ! -e "${DEST_AAX}/Contents/__Pace_Eden.bundle" ]]; then
            echo_error "wraptool returned success but __Pace_Eden.bundle is missing — the AAX is NOT PACE-wrapped and Pro Tools will reject it."
            [[ "${ALLOW_UNSIGNED_AAX:-0}" == "1" ]] || exit 1
            echo -e "${color_yellow}Continuing with unsigned AAX (ALLOW_UNSIGNED_AAX=1).${color_reset}"
        else
            echo_success "AAX PACE signing completed (PACE Eden wrap verified)"
        fi
    fi
fi

#============================================
# Step 4: ドキュメントとバージョン情報の生成
#============================================
echo_header "Step 4: Creating documentation and version info"

# Architecture detection (from VST3 executable)
ARCH="universal"  # Built as Universal Binary
if [[ -f "${DEST_VST3}/Contents/MacOS/ZeroComp" ]]; then
    INFO="$(lipo -info "${DEST_VST3}/Contents/MacOS/ZeroComp" 2>/dev/null || true)"
    if echo "$INFO" | grep -q "x86_64" && echo "$INFO" | grep -q "arm64"; then
        ARCH="universal"
        echo "  Verified: Universal Binary (x86_64 + arm64) confirmed"
    elif echo "$INFO" | grep -q "arm64"; then
        ARCH="arm64"
    elif echo "$INFO" | grep -q "x86_64"; then
        ARCH="x86_64"
    fi
fi


# 英語README（Windows版と同じ体裁）
AAX_SECTION_EN=""
if [[ ${BUILD_AAX} -eq 1 ]]; then
    AAX_SECTION_EN="6. For AAX Plugin (Pro Tools):
   Copy the entire ZeroComp.aaxplugin folder to the following location:
   /Library/Application Support/Avid/Audio/Plug-Ins/

Note about AAX Plugin:
- This is an unsigned developer build
- It will not work in regular Pro Tools
- Pro Tools Developer Edition is required (free, requires Avid account):
  https://developer.avid.com

"
fi

cat > "${OUTPUT_DIR}/ReadMe.txt" <<EOF
ZeroComp ${VERSION} - macOS Installation Guide
====================================================

Installation Steps
-------------------
1. Close your DAW before proceeding.

2. For VST3 Plugin:
   Copy the entire ZeroComp.vst3 folder to the following location:
   ~/Library/Audio/Plug-Ins/VST3/

3. For Audio Unit (AU):
   Copy the entire ZeroComp.component folder to the following location:
   ~/Library/Audio/Plug-Ins/Components/

4. For Standalone Application:
   Copy ZeroComp.app to any preferred location, for example:
   /Applications/ or your Desktop.

5. For CLAP Plugin:
   Copy the entire ZeroComp.clap folder to the following location:
   ~/Library/Audio/Plug-Ins/CLAP/

${AAX_SECTION_EN}7. If macOS shows security warnings:
   Right-click the plugin and select "Open"
   Or go to System Preferences > Security & Privacy > General
   and click "Open Anyway"

8. Launch your DAW and rescan for plugins.
EOF

# フォーマットリストを構築
if [[ ${BUILD_AAX} -eq 1 ]]; then
    FORMATS='["VST3", "AU", "Standalone", "CLAP", "AAX"]'
    AAX_SIGNING='"unsigned_developer"'
else
    FORMATS='["VST3", "AU", "Standalone", "CLAP"]'
    AAX_SIGNING='"N/A"'
fi

cat > "${OUTPUT_DIR}/version.json" <<VERSION_JSON
{
  "name": "ZeroComp",
  "version": "${VERSION}",
  "build_date": "${BUILD_DATE}",
  "platform": "macOS",
  "architecture": "${ARCH}",
  "formats": ${FORMATS},
  "webui": "embedded",
  "build_type": "${CONFIGURATION}",
  "aax_signing": ${AAX_SIGNING}
}
VERSION_JSON

echo_success "ReadMe.txt and version.json created"

#============================================
# Step 5: コンポーネント PKG 生成（VST3/AU/AAX/Standalone）
#============================================
echo_header "Step 5: Creating component PKGs"

PKG_WORK_DIR="${OUTPUT_DIR}/pkgwork"
mkdir -p "${PKG_WORK_DIR}"

# Base ID (can be overridden by environment variable)
PKG_ID_BASE="${PKG_ID_BASE:-com.bucketrelay.zerocomp}"

# VST3
echo_step "Creating VST3 component PKG..."
PKGROOT_VST3="${PKG_WORK_DIR}/root_vst3"
rm -rf "${PKGROOT_VST3}" && mkdir -p "${PKGROOT_VST3}/Library/Audio/Plug-Ins/VST3"
cp -R "${DEST_VST3}" "${PKGROOT_VST3}/Library/Audio/Plug-Ins/VST3/"
PKG_VST3="${PKG_WORK_DIR}/ZeroComp_VST3.pkg"
pkgbuild \
    --root "${PKGROOT_VST3}" \
    --identifier "${PKG_ID_BASE}.vst3" \
    --version "${VERSION}" \
    --install-location "/" \
    --ownership recommended \
    "${PKG_VST3}"
echo_success "VST3 PKG creation completed"

# AU
echo_step "Creating AU component PKG..."
PKGROOT_AU="${PKG_WORK_DIR}/root_au"
rm -rf "${PKGROOT_AU}" && mkdir -p "${PKGROOT_AU}/Library/Audio/Plug-Ins/Components"
cp -R "${DEST_AU}" "${PKGROOT_AU}/Library/Audio/Plug-Ins/Components/"

# --- Logic カテゴリ用 postinstall（tagset seed）---------------------------------
#  Logic/GarageBand/MainStage は AU のプラグインカテゴリを Info.plist ではなく
#   ~/Music/Audio Music Apps/Databases/Tags/<type>-<subtype>-<manufacturer>.tagset
#   という自前 DB で管理する（UAD 等もこの方式）。ここへ既定カテゴリを seed する。
#  ※ AU pkg は /Library(システム) へ入るが、この DB はユーザ領域なので postinstall で
#    実ユーザの $HOME に書く。Logic 系を使わないユーザ(他の AU ホスト専用環境)では
#    DB が存在しないので、その場合は何もしない（破壊しない・ディレクトリも作らない）。
SCRIPTS_AU="${PKG_WORK_DIR}/scripts_au"
rm -rf "${SCRIPTS_AU}" && mkdir -p "${SCRIPTS_AU}"

AU_TYPE=$(/usr/libexec/PlistBuddy -c "Print :AudioComponents:0:type"         "${DEST_AU}/Contents/Info.plist")
AU_SUB=$(/usr/libexec/PlistBuddy  -c "Print :AudioComponents:0:subtype"      "${DEST_AU}/Contents/Info.plist")
AU_MAN=$(/usr/libexec/PlistBuddy  -c "Print :AudioComponents:0:manufacturer" "${DEST_AU}/Contents/Info.plist")
_hexof() { printf '%s' "$1" | xxd -p; }
TAGSET_NAME="$(_hexof "$AU_TYPE")-$(_hexof "$AU_SUB")-$(_hexof "$AU_MAN").tagset"
LOGIC_CATEGORY="${LOGIC_CATEGORY:-Dynamics}"
echo_step "AU Logic category seed: ${LOGIC_CATEGORY} (tagset=${TAGSET_NAME})"

cat > "${SCRIPTS_AU}/postinstall" <<'POSTINSTALL'
#!/bin/sh
# Logic/GarageBand/MainStage のプラグインカテゴリ DB に既定カテゴリを seed。
#  破壊編集を避けるための多重ガード:
#   - 実 GUI ユーザが取れない/root のみ → 何もしない
#   - DB(Tags ディレクトリ)が存在しない(= Apple audio apps 未使用) → 何もしない(作らない)
#   - 書込不可(ロック/権限) → スキップ
#   - 既に当該 tagset がある(ユーザ/別バージョンが分類済み) → 上書きしない
#   - 書込/plist 検証に失敗 → 残骸を消してスキップ
#  いずれもインストールは必ず成功させる(exit 0)。
set -u
TAGSET_NAME="@@TAGSET_NAME@@"
CATEGORY="@@CATEGORY@@"

CONSOLE_USER="$(/usr/bin/stat -f%Su /dev/console 2>/dev/null)"
[ -n "$CONSOLE_USER" ] || exit 0
[ "$CONSOLE_USER" != "root" ] || exit 0
USER_HOME="$(/usr/bin/dscl . -read /Users/"$CONSOLE_USER" NFSHomeDirectory 2>/dev/null | /usr/bin/awk '{print $2}')"
[ -n "$USER_HOME" ] || exit 0

TAGDIR="$USER_HOME/Music/Audio Music Apps/Databases/Tags"
[ -d "$TAGDIR" ] || exit 0    # 存在ガード: DB が無ければ何もしない
[ -w "$TAGDIR" ] || exit 0    # ロック/権限で書けないならスキップ

TAGFILE="$TAGDIR/$TAGSET_NAME"
# 既存 tagset があっても、カテゴリ未割当(空 dict / tags キー無し。Logic がスキャン時に作る
#  placeholder)なら seed する。既にカテゴリが入っている(ユーザ手動分類等)場合のみ尊重してスキップ。
if [ -e "$TAGFILE" ] && /usr/libexec/PlistBuddy -c "Print :tags" "$TAGFILE" 2>/dev/null | grep -q ' = '; then
    exit 0
fi

TMP="$TAGDIR/.au_logic_tagset.$$"
cat > "$TMP" 2>/dev/null <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>tags</key>
	<dict>
		<key>$CATEGORY</key>
		<string>tag</string>
	</dict>
</dict>
</plist>
PLIST
[ -s "$TMP" ] || { rm -f "$TMP" 2>/dev/null; exit 0; }
if /usr/bin/plutil -lint "$TMP" >/dev/null 2>&1; then
    /bin/mv -f "$TMP" "$TAGFILE" 2>/dev/null || { rm -f "$TMP" 2>/dev/null; exit 0; }
    /usr/sbin/chown "$CONSOLE_USER" "$TAGFILE" 2>/dev/null || true
else
    rm -f "$TMP" 2>/dev/null
fi
exit 0
POSTINSTALL

/usr/bin/sed -i '' \
    -e "s/@@TAGSET_NAME@@/${TAGSET_NAME}/" \
    -e "s/@@CATEGORY@@/${LOGIC_CATEGORY}/" \
    "${SCRIPTS_AU}/postinstall"
chmod +x "${SCRIPTS_AU}/postinstall"
# ------------------------------------------------------------------------------

PKG_AU="${PKG_WORK_DIR}/ZeroComp_AU.pkg"
pkgbuild \
    --root "${PKGROOT_AU}" \
    --identifier "${PKG_ID_BASE}.au" \
    --version "${VERSION}" \
    --install-location "/" \
    --ownership recommended \
    --scripts "${SCRIPTS_AU}" \
    "${PKG_AU}"
echo_success "AU PKG creation completed"

# Standalone (using --component, /Applications as default. Supports installer location changes)
echo_step "Creating Standalone component PKG..."
PKG_APP="${PKG_WORK_DIR}/ZeroComp_Standalone.pkg"
pkgbuild \
    --component "${DEST_APP}" \
    --identifier "${PKG_ID_BASE}.app" \
    --version "${VERSION}" \
    --install-location "/Applications" \
    "${PKG_APP}"
echo_success "Standalone PKG creation completed"

# CLAP
echo_step "Creating CLAP component PKG..."
PKGROOT_CLAP="${PKG_WORK_DIR}/root_clap"
rm -rf "${PKGROOT_CLAP}" && mkdir -p "${PKGROOT_CLAP}/Library/Audio/Plug-Ins/CLAP"
cp -R "${DEST_CLAP}" "${PKGROOT_CLAP}/Library/Audio/Plug-Ins/CLAP/"
PKG_CLAP="${PKG_WORK_DIR}/ZeroComp_CLAP.pkg"
pkgbuild \
    --root "${PKGROOT_CLAP}" \
    --identifier "${PKG_ID_BASE}.clap" \
    --version "${VERSION}" \
    --install-location "/" \
    --ownership recommended \
    "${PKG_CLAP}"
echo_success "CLAP PKG creation completed"

# AAX (only if exists)
PKG_AAX=""
if [[ ${BUILD_AAX} -eq 1 ]]; then
    echo_step "Creating AAX component PKG..."
    PKGROOT_AAX="${PKG_WORK_DIR}/root_aax"
    rm -rf "${PKGROOT_AAX}" && mkdir -p "${PKGROOT_AAX}/Library/Application Support/Avid/Audio/Plug-Ins"
    cp -R "${DEST_AAX}" "${PKGROOT_AAX}/Library/Application Support/Avid/Audio/Plug-Ins/"
    PKG_AAX="${PKG_WORK_DIR}/ZeroComp_AAX.pkg"
    pkgbuild \
        --root "${PKGROOT_AAX}" \
        --identifier "${PKG_ID_BASE}.aax" \
        --version "${VERSION}" \
        --install-location "/" \
        --ownership recommended \
        "${PKG_AAX}"
    echo_success "AAX PKG creation completed"
fi

#============================================
# Step 6: Distribution を組み立て、製品 PKG を署名
#============================================
echo_header "Step 6: Building signed product PKG"

DIST_XML="${PKG_WORK_DIR}/Distribution.xml"
RESOURCES_DIR="${PKG_WORK_DIR}/resources"
# LICENSE をリソースに同梱（存在すれば）
mkdir -p "${RESOURCES_DIR}"
if [[ -f "${ROOT_DIR}/LICENSE" ]]; then
    cp "${ROOT_DIR}/LICENSE" "${RESOURCES_DIR}/LICENSE.txt"
    LICENSE_ENTRY="  <license file=\"LICENSE.txt\"/>"
else
    LICENSE_ENTRY=""
fi
{
    echo "<?xml version=\"1.0\" encoding=\"utf-8\"?>"
    echo "<installer-gui-script minSpecVersion=\"1\">"
    echo "  <title>ZeroComp ${VERSION}</title>"
    # カスタムインストールパネルをデフォルト表示
    echo "  <options customize=\"always\" allow-external-scripts=\"no\"/>"
    # ドメイン選択（自分のみ/このMacのすべてのユーザ）を有効化
    echo "  <domains enable_currentUserHome=\"true\" enable_localSystem=\"true\"/>"
    # ライセンス表示（存在時のみ）
    if [[ -n \"${LICENSE_ENTRY}\" ]]; then
        echo "${LICENSE_ENTRY}"
    fi
    echo "  <choices-outline>"
    echo "    <line choice=\"choice_vst3\"/>"
    echo "    <line choice=\"choice_au\"/>"
    echo "    <line choice=\"choice_app\"/>"
    echo "    <line choice=\"choice_clap\"/>"
    if [[ ${BUILD_AAX} -eq 1 ]]; then
        echo "    <line choice=\"choice_aax\"/>"
    fi
    echo "  </choices-outline>"
    # NOTE: selected/enabled は選択変化のたびに再評価される JS 式のため定数 "true" だと毎回 ON へ戻る。初期状態のみ指定する start_selected/start_enabled を使う。
    echo "  <choice id=\"choice_vst3\" title=\"VST3 Plugin\" start_enabled=\"true\" start_selected=\"true\">"
    echo "    <pkg-ref id=\"${PKG_ID_BASE}.vst3\"/>"
    echo "  </choice>"
    echo "  <choice id=\"choice_au\" title=\"Audio Unit (AU)\" start_enabled=\"true\" start_selected=\"true\">"
    echo "    <pkg-ref id=\"${PKG_ID_BASE}.au\"/>"
    echo "  </choice>"
    echo "  <choice id=\"choice_app\" title=\"Standalone Application\" start_enabled=\"true\" start_selected=\"true\">"
    echo "    <pkg-ref id=\"${PKG_ID_BASE}.app\"/>"
    echo "  </choice>"
    echo "  <choice id=\"choice_clap\" title=\"CLAP Plugin\" start_enabled=\"true\" start_selected=\"true\">"
    echo "    <pkg-ref id=\"${PKG_ID_BASE}.clap\"/>"
    echo "  </choice>"
    if [[ ${BUILD_AAX} -eq 1 ]]; then
        echo "  <choice id=\"choice_aax\" title=\"AAX (Pro Tools)\" start_enabled=\"true\" start_selected=\"true\">"
        echo "    <pkg-ref id=\"${PKG_ID_BASE}.aax\"/>"
        echo "  </choice>"
    fi
    echo "  <pkg-ref id=\"${PKG_ID_BASE}.vst3\">ZeroComp_VST3.pkg</pkg-ref>"
    echo "  <pkg-ref id=\"${PKG_ID_BASE}.au\">ZeroComp_AU.pkg</pkg-ref>"
    echo "  <pkg-ref id=\"${PKG_ID_BASE}.app\">ZeroComp_Standalone.pkg</pkg-ref>"
    echo "  <pkg-ref id=\"${PKG_ID_BASE}.clap\">ZeroComp_CLAP.pkg</pkg-ref>"
    if [[ ${BUILD_AAX} -eq 1 ]]; then
        echo "  <pkg-ref id=\"${PKG_ID_BASE}.aax\">ZeroComp_AAX.pkg</pkg-ref>"
    fi
    echo "</installer-gui-script>"
} > "${DIST_XML}"

# Auto-detect Developer ID Installer certificate (if not specified)
if [[ -z "${INSTALLER_IDENTITY:-}" ]]; then
    echo_step "INSTALLER_IDENTITY not set, attempting auto-detection..."
    # Current environment doesn't support -p installer, so filter from all identities
    INSTALLER_IDENTITY=$(security find-identity -v 2>/dev/null | awk -F '"' '/Developer ID Installer:/ {print $2; exit}') || true
    # If still not found, also show codesigning policy output for reference
    if [[ -n "${INSTALLER_IDENTITY:-}" ]]; then
        echo_success "Auto-selected installer signing ID: ${INSTALLER_IDENTITY}"
    else
        echo_error "Developer ID Installer certificate not found. Please set INSTALLER_IDENTITY environment variable."
        echo "  --- security find-identity -v (all) ---"
        security find-identity -v || true
        echo "  --- security find-identity -v -p codesigning (reference) ---"
        security find-identity -v -p codesigning || true
        echo "  Hint: Make sure the certificate and private key pair is in the 'login' keychain and unlocked."
        exit 1
    fi
fi

PRODUCT_PKG_PATH="${OUTPUT_DIR}/../ZeroComp_${VERSION}_macOS.pkg"
echo_step "Creating product PKG with productbuild..."
productbuild \
    --distribution "${DIST_XML}" \
    --package-path "${PKG_WORK_DIR}" \
    --resources "${RESOURCES_DIR}" \
    --sign "${INSTALLER_IDENTITY}" \
    "${PRODUCT_PKG_PATH}"
echo_success "Product PKG creation and signing completed: ${PRODUCT_PKG_PATH}"

#============================================
# Step 7: PKG をノータライズ → ステープル
#============================================
echo_header "Step 7: Notarization and Stapling for PKG"

API_KEY_ID_EFFECTIVE="${APPLE_API_KEY_ID:-}"
if [[ -z "${API_KEY_ID_EFFECTIVE}" && -n "${APPLE_API_KEY:-}" ]]; then
    API_KEY_ID_EFFECTIVE="${APPLE_API_KEY}"
fi

if [[ -n "${APPLE_API_KEY_PATH:-}" && -n "${API_KEY_ID_EFFECTIVE}" && -n "${APPLE_API_ISSUER:-}" ]]; then
    echo_step "Submitting to notarytool (App Store Connect API key)..."
    xcrun notarytool submit "${PRODUCT_PKG_PATH}" \
        --key "${APPLE_API_KEY_PATH}" \
        --key-id "${API_KEY_ID_EFFECTIVE}" \
        --issuer "${APPLE_API_ISSUER}" \
        --wait
elif [[ -n "${NOTARYTOOL_PROFILE:-}" ]]; then
    echo_step "Submitting to notarytool (profile: ${NOTARYTOOL_PROFILE})..."
    xcrun notarytool submit "${PRODUCT_PKG_PATH}" --keychain-profile "${NOTARYTOOL_PROFILE}" --wait
elif [[ -n "${APPLE_ID:-}" && -n "${APP_PASSWORD:-}" && -n "${TEAM_ID:-}" ]]; then
    echo_step "Submitting to notarytool (Apple ID direct)..."
    xcrun notarytool submit "${PRODUCT_PKG_PATH}" --apple-id "${APPLE_ID}" --password "${APP_PASSWORD}" --team-id "${TEAM_ID}" --wait
else
    echo_error "Notarization credentials not set. Please set API key (APPLE_API_KEY_PATH/ID/ISSUER) or NOTARYTOOL_PROFILE or APPLE_ID/APP_PASSWORD/TEAM_ID."
    exit 1
fi

echo_success "PKG notarization completed"

echo_step "Stapling PKG..."
xcrun stapler staple "${PRODUCT_PKG_PATH}"
echo_success "PKG stapling completed"

#============================================
# Step 8: 互換用 ZIP の作成（オプション）
#============================================
echo_header "Step 8: Creating ZIP (optional)"

if [[ ${BUILD_AAX} -eq 1 ]]; then
    ZIP_NAME="ZeroComp_${VERSION}_macOS_VST3_AU_AAX_CLAP_Standalone.zip"
else
    ZIP_NAME="ZeroComp_${VERSION}_macOS_VST3_AU_CLAP_Standalone.zip"
fi
ZIP_PATH="${OUTPUT_DIR}/../${ZIP_NAME}"

# LICENSE を ZIP にも同梱（PKG resources 同梱とは別経路で、トップレベル zip 内からアクセスできるように）
if [[ -f "${ROOT_DIR}/LICENSE" && ! -f "${OUTPUT_DIR}/LICENSE.txt" ]]; then
    cp "${ROOT_DIR}/LICENSE" "${OUTPUT_DIR}/LICENSE.txt"
fi

echo_step "Creating ZIP..."
(
    cd "${OUTPUT_DIR}"
    rm -f "${ZIP_PATH}"
    if [[ ${BUILD_AAX} -eq 1 ]]; then
        /usr/bin/zip -r -y "${ZIP_PATH}" \
            "$(basename "${DEST_VST3}")" \
            "$(basename "${DEST_AU}")" \
            "$(basename "${DEST_APP}")" \
            "$(basename "${DEST_CLAP}")" \
            "$(basename "${DEST_AAX}")" \
            LICENSE.txt ReadMe.txt version.json >/dev/null
    else
        /usr/bin/zip -r -y "${ZIP_PATH}" \
            "$(basename "${DEST_VST3}")" \
            "$(basename "${DEST_AU}")" \
            "$(basename "${DEST_APP}")" \
            "$(basename "${DEST_CLAP}")" \
            LICENSE.txt ReadMe.txt version.json >/dev/null
    fi
)
echo_success "ZIP creation completed: ${ZIP_PATH}"

# 最終サマリー
PRODUCT_SIZE_MB=$(python3 -c 'import os,sys;print(round(os.path.getsize(sys.argv[1])/1024/1024,2))' "${PRODUCT_PKG_PATH}") || PRODUCT_SIZE_MB="-"
ZIP_SIZE_MB=$(python3 -c 'import os,sys;print(round(os.path.getsize(sys.argv[1])/1024/1024,2))' "${ZIP_PATH}") || ZIP_SIZE_MB="-"

echo_header "Build completed successfully!"
echo -e "PKG: ${PRODUCT_PKG_PATH} (${PRODUCT_SIZE_MB} MB)"
echo -e "ZIP: ${ZIP_PATH} (${ZIP_SIZE_MB} MB)"
echo ""
echo -e "${color_cyan}The package includes (component choices):${color_reset}"
echo -e "${color_green}[✓] VST3 (固定先: /Library/Audio/Plug-Ins/VST3)${color_reset}"
echo -e "${color_green}[✓] AU (固定先: /Library/Audio/Plug-Ins/Components)${color_reset}"
echo -e "${color_green}[✓] Standalone (既定: /Applications、場所変更可)${color_reset}"
echo -e "${color_green}[✓] CLAP (固定先: /Library/Audio/Plug-Ins/CLAP)${color_reset}"
if [[ ${BUILD_AAX} -eq 1 ]]; then
    echo -e "${color_green}[✓] AAX (固定先: /Library/Application Support/Avid/Audio/Plug-Ins)${color_reset}"
fi
echo -e "${color_green}[✓] Installer signed (Developer ID Installer)${color_reset}"
echo -e "${color_green}[✓] Notarized and stapled (PKG)${color_reset}"
echo -e "${color_green}[✓] Bundles code-signed (Hardened Runtime)${color_reset}"
if [[ ${BUILD_AAX} -eq 1 ]]; then
    echo -e "${color_green}[✓] AAX PACE signed (if wraptool available)${color_reset}"
fi
echo -e "${color_yellow}[ ] Upload to distribution platform${color_reset}"
echo -e "${color_yellow}[ ] Share with beta testers${color_reset}"

exit 0
