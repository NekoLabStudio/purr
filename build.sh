#!/bin/sh
# Builds Purr for macOS (Apple Silicon) from this checkout.
#
#   ./build.sh            the editor
#   ./build.sh templates  the debug and release export templates
#   ./build.sh all        both
#   ./build.sh tvos       the Apple TV export templates (devices),
#                         bundled as godot/bin/godot_tvos.zip
#   ./build.sh visionos   the Apple Vision Pro export templates (devices), bundled as
#                         godot/bin/godot_visionos.zip
#   ./build.sh android    the Android export templates for arm64 devices, and the Android plugins
#                         (purr_*.aar in godot/bin/). Needs ANDROID_HOME and JDK 17 in
#                         JAVA_HOME. Set ANDROID_ARCHS="arm64 x86_64" for a PC build.
#                         Releases build every architecture.
#
# Binaries end up in godot/bin/.

set -eu
cd "$(dirname "$0")"
root="$(pwd)"

what="${1:-editor}"
case "$what" in
editor | templates | all | tvos | visionos | android) ;;
*)
	echo "Usage: ./build.sh [editor|templates|all|tvos|visionos|android]" >&2
	exit 1
	;;
esac

if ! command -v scons >/dev/null 2>&1; then
	echo "SCons is missing. Install it with: brew install pipx && pipx install scons && pipx inject scons zstandard" >&2
	exit 1
fi

# Engine and module sources are built in place. The three branded resources
# are part of the tree, so a build never rewrites a developer's checkout.

python3 support/check-source.py

BUILD_NAME="$(cat VERSION.txt)"
GODOT_VERSION_STATUS="$(sed -n 's/^status: //p' UPSTREAM.txt)"
export BUILD_NAME GODOT_VERSION_STATUS

cd godot

# Vulkan (through MoltenVK) beside Metal: from the Vulkan SDK in ~/VulkanSDK, or VULKAN_SDK_PATH
# naming an SDK, or just a MoltenVK release's MoltenVK.xcframework.
vulkan=yes
vulkan_path=""
if [ -n "${VULKAN_SDK_PATH:-}" ]; then
	vulkan_path="vulkan_sdk_path=$VULKAN_SDK_PATH"
elif ! ls -d "$HOME"/VulkanSDK/*/ >/dev/null 2>&1; then
	vulkan=no
	echo "No Vulkan SDK in ~/VulkanSDK, so this build has Metal only."
	echo "To add Vulkan, run: support/install-vulkan-sdk-macos.sh"
fi

if [ ! -d bin/build_deps/accesskit ]; then
	python3 misc/scripts/install_accesskit.py >/dev/null
fi

# Only the headers are needed to build GodotSteam.
steam=yes
if [ ! -d ../sdk/steamworks/public ]; then
	steam=no
	echo "No Steamworks SDK in sdk/steamworks, so this build has no Steam module."
fi

# SDK and cache directories often live on a volume with spaces in
# its name. Keep each SCons option a single argument.
purr_scons() {
	if [ -n "${SCONS_CACHE:-}" ]; then
		set -- "$@" "cache_path=$SCONS_CACHE" cache_limit=6
	fi
	if [ "$1" = platform=macos ] && [ -n "$vulkan_path" ]; then
		set -- "$@" "$vulkan_path"
	fi
	scons profile=../build/purr.py custom_modules=../modules -j"$(sysctl -n hw.ncpu)" "$@"
}

if [ "$what" = editor ] || [ "$what" = all ]; then
	purr_scons platform=macos arch=arm64 "module_godotsteam_enabled=$steam" "vulkan=$vulkan" target=editor
fi
if [ "$what" = templates ] || [ "$what" = all ]; then
	purr_scons platform=macos arch=arm64 "module_godotsteam_enabled=$steam" "vulkan=$vulkan" target=template_debug
	purr_scons platform=macos arch=arm64 "module_godotsteam_enabled=$steam" "vulkan=$vulkan" target=template_release production=yes lto=full
fi
# The VR streamer the editor and Mac games start beside Purr's OpenXR runtime (bin/libvr_runtime.dylib,
# built by SCons). It needs Rust (rustup.rs); without it, the build leaves the streamer out.
if [ "$what" = editor ] || [ "$what" = templates ] || [ "$what" = all ]; then
	if command -v cargo >/dev/null 2>&1; then
		cargo build --quiet --release --manifest-path ../modules/vr_streamer/streamer/Cargo.toml
		cp ../modules/vr_streamer/streamer/target/release/vr_streamer bin/
	else
		echo "No Rust toolchain, so this build has no VR streamer. Install it from https://rustup.rs."
	fi
fi
if [ "$what" = tvos ]; then
	purr_scons platform=tvos arch=arm64 target=template_debug
	purr_scons platform=tvos arch=arm64 target=template_release production=yes lto=full
	# The same flags again, now bundling the four into the Xcode project the exporter uses.
	purr_scons platform=tvos arch=arm64 target=template_release production=yes lto=full generate_bundle=yes
fi
if [ "$what" = visionos ]; then
	purr_scons platform=visionos arch=arm64 target=template_debug
	purr_scons platform=visionos arch=arm64 target=template_release production=yes lto=full
	purr_scons platform=visionos arch=arm64 target=template_release production=yes lto=full generate_bundle=yes
fi
if [ "$what" = android ]; then
	# Frame pacing, which release builds need (the libraries stay out of git: *.a in .gitignore).
	if [ ! -f thirdparty/swappy-frame-pacing/arm64-v8a/libswappy_static.a ]; then
		"${PYTHON:-python3}" misc/scripts/install_swappy_android.py >/dev/null
	fi
	for arch in ${ANDROID_ARCHS:-arm64}; do
		case "$arch" in
		arm32 | arm64 | x86_32 | x86_64) ;;
		*) echo "Unknown Android architecture: $arch" >&2; exit 1 ;;
		esac
		purr_scons platform=android "arch=$arch" module_godotsteam_enabled=no target=template_debug
		purr_scons platform=android "arch=$arch" module_godotsteam_enabled=no target=template_release production=yes
	done
	(cd platform/android/java && ./gradlew -q generateGodotTemplates)
	"${PYTHON:-python3}" ../modules/play_games/android/package_template.py bin/android_source.zip
	platform/android/java/gradlew -q -p ../modules/play_games/android copyAar
	cp ../modules/play_games/android/build/purr/purr_*.aar bin/
fi
