#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# --fast builds a development IPA with the Swift UI at -Onone.
# --app-store archives the App Store flavour and exports it signed for App Store Connect.
# It needs TEAM_ID and never uploads. ASC_KEY_ID and ASC_ISSUER_ID sign with an App Store Connect API key
# from ~/.appstoreconnect/private_keys instead of an Xcode account. PROFILE, the name of an installed
# App Store profile, signs manually with it and an Apple Distribution certificate from the keychain.
FAST_SETTINGS=()
APP_STORE_EXPORT=0
if [[ "${1:-}" == "--app-store" ]]; then
	if [[ -z "${TEAM_ID:-}" ]]; then
		echo "error: --app-store needs TEAM_ID, the Apple team that owns the App Store record." >&2
		exit 1
	fi
	APP_STORE_EXPORT=1
	export APP_STORE=ON
	ASC_AUTH=()
	if [[ -n "${ASC_KEY_ID:-}" ]]; then
		ASC_AUTH=(-authenticationKeyPath "$HOME/.appstoreconnect/private_keys/AuthKey_$ASC_KEY_ID.p8"
			-authenticationKeyID "$ASC_KEY_ID" -authenticationKeyIssuerID "${ASC_ISSUER_ID:?ASC_KEY_ID needs ASC_ISSUER_ID}")
	fi
	PROVISIONING_UPDATES=(-allowProvisioningUpdates)
	EXPORT_SIGNING="<key>signingStyle</key><string>automatic</string>"
	if [[ -n "${PROFILE:-}" ]]; then
		PROVISIONING_UPDATES=()
		EXPORT_SIGNING="<key>signingStyle</key><string>manual</string>
	<key>signingCertificate</key><string>Apple Distribution</string>
	<key>provisioningProfiles</key><dict><key>${BUNDLE_ID:-com.armsx2.ios}</key><string>$PROFILE</string></dict>"
	fi
	# Trained on the Mac runner built as App Store code (no code memory, VIF unpacked in C).
	export ARMSX2_PGO_PROFILE="${ARMSX2_PGO_PROFILE:-$ROOT_DIR/pgo/armsx2-ios-appstore.profdata}"
	BUILD_DIR="${BUILD_DIR:-$ROOT_DIR/build/device-appstore}"
elif [[ "${1:-}" == "--fast" ]]; then
	BUILD_DIR="${BUILD_DIR:-$ROOT_DIR/build/device-fast}"
	IPA_NAME="${IPA_NAME:-ARMSX2-iOS-development.ipa}"
	FAST_SETTINGS=(
		SWIFT_OPTIMIZATION_LEVEL=-Onone
		SWIFT_COMPILATION_MODE=singlefile
		SWIFT_ENABLE_BATCH_MODE=NO
		COMPILER_INDEX_STORE_ENABLE=NO
		DEBUG_INFORMATION_FORMAT=dwarf
		COPY_PHASE_STRIP=NO
		STRIP_INSTALLED_PRODUCT=NO
	)
fi
BUILD_DIR="${BUILD_DIR:-$ROOT_DIR/build/device}"
PROJECT="$BUILD_DIR/ARMSX2iOS.xcodeproj"
IPA_NAME="${IPA_NAME:-ARMSX2-iOS-unsigned.ipa}"
APP_PATH="$BUILD_DIR/Release-iphoneos/ARMSX2iOS.app"
STAGING_DIR="$BUILD_DIR/ipa-staging"
ARCHIVE_PATH="$BUILD_DIR/ARMSX2iOS.xcarchive"
EXPORT_DIR="$BUILD_DIR/app-store-export"
BUILD_LOG="$BUILD_DIR/xcodebuild.log"
ENTITLEMENTS_FILE="${ENTITLEMENTS_FILE:-$ROOT_DIR/Entitlements.plist}"
SIGN_IDENTITY="${SIGN_IDENTITY:-}"
AD_HOC_SIGN="${AD_HOC_SIGN:-0}"

LIBRASHADER_RUST_TARGET="aarch64-apple-ios"

require_tool() {
	if ! command -v "$1" >/dev/null 2>&1; then
		echo "error: required tool '$1' was not found." >&2
		exit 1
	fi
}

ensure_librashader_toolchain() {
	if [[ -z "${CARGO_HOME:-}" && -x "$BUILD_DIR/cargo-home/bin/cargo" ]]; then
		export RUSTUP_HOME="$BUILD_DIR/rustup-home" CARGO_HOME="$BUILD_DIR/cargo-home"
		export PATH="$CARGO_HOME/bin:$PATH"
	fi

	if ! command -v cargo >/dev/null 2>&1 \
		|| ! command -v rustc >/dev/null 2>&1; then
		# Only a machine without Rust gets the build-local homes. Pointing an
		# existing rustup at them left it with no toolchain.
		export RUSTUP_HOME="${RUSTUP_HOME:-$BUILD_DIR/rustup-home}"
		export CARGO_HOME="${CARGO_HOME:-$BUILD_DIR/cargo-home}"
		require_tool curl
		local rustup_platform rustup_url installer expected_hash actual_hash
		case "$(uname -m)" in
			arm64) rustup_platform="aarch64-apple-darwin" ;;
			x86_64) rustup_platform="x86_64-apple-darwin" ;;
			*) echo "error: unsupported Rust host architecture: $(uname -m)" >&2; exit 1 ;;
		esac
		rustup_url="https://static.rust-lang.org/rustup/dist/$rustup_platform/rustup-init"
		installer="$BUILD_DIR/rustup-init"
		echo "Installing the project-local Rust toolchain required by librashader..."
		curl --proto '=https' --tlsv1.2 --fail --location --silent --show-error \
			"$rustup_url" --output "$installer"
		expected_hash="$(curl --proto '=https' --tlsv1.2 --fail --location --silent --show-error \
			"$rustup_url.sha256" | awk '{print $1}')"
		actual_hash="$(shasum -a 256 "$installer" | awk '{print $1}')"
		if [[ -z "$expected_hash" || "$actual_hash" != "$expected_hash" ]]; then
			echo "error: rustup-init checksum verification failed." >&2
			exit 1
		fi
		chmod u+x "$installer"
		"$installer" -y --no-modify-path --profile minimal --default-toolchain stable
		export PATH="$CARGO_HOME/bin:$PATH"
	fi

	if command -v rustup >/dev/null 2>&1; then
		rustup target add "$LIBRASHADER_RUST_TARGET"
	fi

	local target_libdir
	target_libdir="$(rustc --print target-libdir --target "$LIBRASHADER_RUST_TARGET" 2>/dev/null || true)"
	if [[ -z "$target_libdir" || ! -d "$target_libdir" ]]; then
		echo "error: Rust target $LIBRASHADER_RUST_TARGET is required for the iOS shader chain." >&2
		echo "Install it with: rustup target add $LIBRASHADER_RUST_TARGET" >&2
		exit 1
	fi
}

mkdir -p "$BUILD_DIR"
ensure_librashader_toolchain

if ! command -v xcodebuild >/dev/null 2>&1; then
	echo "error: xcodebuild was not found. Install full Xcode from Apple, then run:" >&2
	echo "  sudo xcode-select -s /Applications/Xcode.app/Contents/Developer" >&2
	exit 1
fi

if ! xcrun --sdk iphoneos --find metal >/dev/null 2>&1 || ! xcrun --sdk iphoneos --find metallib >/dev/null 2>&1; then
	echo "error: the iPhoneOS Metal compiler tools were not found." >&2
	echo "Make sure full Xcode is selected, not Command Line Tools only:" >&2
	echo "  sudo xcode-select -s /Applications/Xcode.app/Contents/Developer" >&2
	echo "  xcodebuild -downloadPlatform iOS" >&2
	exit 1
fi

echo "Using Xcode:"
xcodebuild -version
echo "Developer directory: $(xcode-select -p)"
echo "Metal compiler: $(xcrun --sdk iphoneos --find metal)"
echo

BUILD_DIR="$BUILD_DIR" "$ROOT_DIR/scripts/generate-ios-xcode.sh"
if ! grep -q "ARMSX2_HAS_LIBRASHADER" "$PROJECT/project.pbxproj"; then
	echo "error: production project omitted librashader; refusing to package a shader-disabled IPA." >&2
	exit 1
fi
if [[ "$APP_STORE_EXPORT" == 1 && "${PS2_MODE:-ON}" == ON ]] && ! grep -q "ARMSX2_HAS_FFMPEG" "$PROJECT/project.pbxproj"; then
	echo "error: PS2 Mode's FFmpeg was not built; see the warning above." >&2
	exit 1
fi

# An archive leaves the app here as a link into a folder Xcode then deletes, and a build cannot write through it.
if [[ -L "$APP_PATH" ]]; then
	rm "$APP_PATH"
fi

XCODEBUILD_ACTION=(CODE_SIGNING_ALLOWED=NO CODE_SIGNING_REQUIRED=NO CODE_SIGN_IDENTITY="" build)
if [[ "$APP_STORE_EXPORT" == 1 ]]; then
	rm -rf "$ARCHIVE_PATH" "${APP_PATH%/*}"/*.dSYM
	# CMake turns debug symbols off for Release, and Xcode then makes no dSYM. The archived app is still stripped.
	XCODEBUILD_ACTION=(
		GCC_GENERATE_DEBUGGING_SYMBOLS=YES
		${PROVISIONING_UPDATES[@]+"${PROVISIONING_UPDATES[@]}"}
		${ASC_AUTH[@]+"${ASC_AUTH[@]}"}
		-archivePath "$ARCHIVE_PATH"
		archive
	)
fi

set +e
xcodebuild \
	-project "$PROJECT" \
	-scheme ARMSX2iOS \
	-configuration Release \
	-sdk iphoneos \
	${FAST_SETTINGS[@]+"${FAST_SETTINGS[@]}"} \
	"${XCODEBUILD_ACTION[@]}" 2>&1 | tee "$BUILD_LOG"
XCODEBUILD_STATUS=${PIPESTATUS[0]}
set -e

if [[ "$XCODEBUILD_STATUS" -ne 0 ]]; then
	if grep -q "CompileMetalFile" "$BUILD_LOG"; then
		echo >&2
		echo "Metal shader compilation failed. Common fixes:" >&2
		echo "  1. Select full Xcode: sudo xcode-select -s /Applications/Xcode.app/Contents/Developer" >&2
		echo "  2. Install the iOS platform in Xcode Settings > Platforms, or run: xcodebuild -downloadPlatform iOS" >&2
		echo "  3. Open $BUILD_LOG and search above the CompileMetalFile line for the first shader error." >&2
	fi
	exit "$XCODEBUILD_STATUS"
fi

if [[ "$APP_STORE_EXPORT" == 1 ]]; then
	# CMake's project puts them beside the app, where an archive doesn't look.
	for dsym in ARMSX2iOS.app.dSYM ${ARMSX2_DISCORD_SDK:+ARMSX2Discord.framework.dSYM}; do
		cp -R "${APP_PATH%/*}/$dsym" "$ARCHIVE_PATH/dSYMs/$dsym"
	done
	rm -rf "$EXPORT_DIR"
	mkdir -p "$EXPORT_DIR"
	cat > "$BUILD_DIR/ExportOptions.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>method</key>
	<string>app-store-connect</string>
	<key>destination</key>
	<string>export</string>
	$EXPORT_SIGNING
	<key>teamID</key>
	<string>$TEAM_ID</string>
</dict>
</plist>
EOF
	xcodebuild -exportArchive ${PROVISIONING_UPDATES[@]+"${PROVISIONING_UPDATES[@]}"} ${ASC_AUTH[@]+"${ASC_AUTH[@]}"} \
		-archivePath "$ARCHIVE_PATH" \
		-exportPath "$EXPORT_DIR" \
		-exportOptionsPlist "$BUILD_DIR/ExportOptions.plist"

	# The archive is signed for development; only the exported app carries the entitlements Apple sees.
	EXPORTED_IPA="$(find "$EXPORT_DIR" -maxdepth 1 -name '*.ipa' -print -quit)"
	CHECK_DIR="$BUILD_DIR/app-store-check"
	rm -rf "$CHECK_DIR"
	unzip -q "$EXPORTED_IPA" -d "$CHECK_DIR"
	if ! python3 "$ROOT_DIR/scripts/check_app_store.py" "$CHECK_DIR/Payload/ARMSX2iOS.app"; then
		rm -f "$EXPORTED_IPA"
		exit 1
	fi
	echo "Created App Store IPA:"
	echo "  $EXPORTED_IPA"
	exit 0
fi

if [[ ! -d "$APP_PATH" ]]; then
	echo "error: built app was not found at $APP_PATH" >&2
	exit 1
fi

rm -rf "$STAGING_DIR"
mkdir -p "$STAGING_DIR/Payload"
ditto "$APP_PATH" "$STAGING_DIR/Payload/ARMSX2iOS.app"
STAGED_APP="$STAGING_DIR/Payload/ARMSX2iOS.app"

CONTROLLER_SKINS_DIR="$ROOT_DIR/assets/controller_skins"
if [[ -d "$CONTROLLER_SKINS_DIR" ]]; then
	ditto "$CONTROLLER_SKINS_DIR" "$STAGED_APP/controller_skins"
fi

if [[ -n "$SIGN_IDENTITY" || "$AD_HOC_SIGN" == "1" ]]; then
	if [[ ! -f "$ENTITLEMENTS_FILE" ]]; then
		echo "error: entitlements file was not found at $ENTITLEMENTS_FILE" >&2
		exit 1
	fi

	IDENTITY="$SIGN_IDENTITY"
	if [[ -z "$IDENTITY" ]]; then
		IDENTITY="-"
	fi

	echo "Signing staged app with identity '$IDENTITY' and entitlements:"
	echo "  $ENTITLEMENTS_FILE"

	if [[ -d "$STAGED_APP/Frameworks" ]]; then
		while IFS= read -r -d '' nested; do
			codesign --force --sign "$IDENTITY" --timestamp=none "$nested"
		done < <(find "$STAGED_APP/Frameworks" -type d -name '*.framework' -print0)
		while IFS= read -r -d '' nested; do
			codesign --force --sign "$IDENTITY" --timestamp=none "$nested"
		done < <(find "$STAGED_APP/Frameworks" -type f \( -name '*.dylib' -o -perm -111 \) -print0)
	fi

	codesign --force --sign "$IDENTITY" --entitlements "$ENTITLEMENTS_FILE" --timestamp=none "$STAGED_APP"
	codesign -d --entitlements :- "$STAGED_APP" 2>&1 | sed -n '1,80p'
fi

if [[ "${APP_STORE:-OFF}" == ON ]]; then
	python3 "$ROOT_DIR/scripts/check_app_store.py" "$STAGED_APP" "$PROJECT/project.pbxproj"
fi

OUTPUT_IPA="$BUILD_DIR/$IPA_NAME"
# zip updates an existing archive in place and preserves entries that no longer
# exist in Payload. Always create the IPA from an empty output path so removed
# app resources cannot survive a later incremental package.
if [[ -e "$OUTPUT_IPA" ]]; then
	rm "$OUTPUT_IPA"
fi
(cd "$STAGING_DIR" && zip -qry "$OUTPUT_IPA" Payload)

if [[ -n "$SIGN_IDENTITY" || "$AD_HOC_SIGN" == "1" ]]; then
	echo "Created signed IPA:"
else
	echo "Created unsigned IPA:"
fi
echo "  $OUTPUT_IPA"
