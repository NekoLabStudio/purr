#!/usr/bin/env bash
# LunarG made MoltenVK optional in 1.4.370.0. Pin the last SDK that installs
# it by default. Checksums are published at https://vulkan.lunarg.com/sdk/home/
set -euo pipefail

if [ "$(uname -s)" != Darwin ]; then
	echo "The macOS Vulkan SDK installer requires macOS." >&2
	exit 1
fi

version=1.4.363.1
sha256=a65c707cf0a32bf8c2ca6b9af1985b7af61dbadfc19b352dae51a323f3a547a6
sdk="$HOME/VulkanSDK/$version"

if [ ! -d "$sdk" ]; then
	work=$(mktemp -d)
	trap 'rm -rf "$work"' EXIT
	curl -fsSL --retry 3 "https://sdk.lunarg.com/sdk/download/$version/mac/vulkansdk-macos-$version.zip" -o "$work/sdk.zip"
	echo "$sha256  $work/sdk.zip" | shasum -a 256 -c -
	unzip -q "$work/sdk.zip" -d "$work"
	installer="vulkansdk-macOS-$version"
	"$work/$installer.app/Contents/MacOS/$installer" --accept-licenses --default-answer --confirm-command install
fi

# Godot links the macOS library and copies both iOS slices into the Xcode template.
framework="$sdk/macOS/lib/MoltenVK.xcframework"
for slice in macos-arm64_x86_64 ios-arm64 ios-arm64_x86_64-simulator; do
	if [ ! -s "$framework/$slice/libMoltenVK.a" ]; then
		echo "Missing $framework/$slice/libMoltenVK.a. Reinstall the Vulkan SDK with MoltenVK." >&2
		exit 1
	fi
done

if [ -n "${GITHUB_ENV:-}" ]; then
	echo "VULKAN_SDK_PATH=$sdk" >> "$GITHUB_ENV"
fi
