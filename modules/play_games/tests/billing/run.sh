#!/bin/sh
set -eu
cd "$(dirname "$0")"
classes=$(mktemp -d)
trap 'rm -rf "$classes"' EXIT
javac -d "$classes" Purchase.java EntitlementsTest.java \
    ../../android/billing/src/main/java/studio/nekolab/purr/playgames/Entitlements.java
java -ea -cp "$classes" studio.nekolab.purr.playgames.EntitlementsTest
