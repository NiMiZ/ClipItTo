#!/bin/sh
# Builds the iPhone app for real iPhones, without a signature: archive.sh <archive to make> [build number]
set -e
root=$(cd "$(dirname "$0")/.." && pwd)
cmake -S "$root/ios" -B "$root/build/ios-device" -G Xcode -DCLIPITTO_IOS_BUILD="${2:-1}"
xcodebuild archive -quiet -project "$root/build/ios-device/ClipItTo.xcodeproj" -scheme ClipItTo -configuration Release \
    -destination 'generic/platform=iOS' -archivePath "$1" CODE_SIGNING_ALLOWED=NO
# An archive that Xcode does not take for an app has no such entry, and could not be exported.
/usr/libexec/PlistBuddy -c 'Print :ApplicationProperties:CFBundleVersion' "$1/Info.plist"
