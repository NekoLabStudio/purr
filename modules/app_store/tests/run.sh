#!/bin/sh
set -eu
cd "$(dirname "$0")/../../.."
temp=$(mktemp -d)
trap 'rm -rf "$temp"' EXIT
xcrun --sdk macosx swiftc -swift-version 5 modules/app_store/store_kit.swift modules/app_store/tests/transactions.swift -o "$temp/check"
"$temp/check" samples/app_store/Products.storekit
