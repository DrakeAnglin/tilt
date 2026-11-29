#!/bin/sh
# Build the Tilt app for the App Store: tools/app_archive.sh <version> <build> <out dir>
# With ASC_KEY_ID, ASC_ISSUER_ID and ASC_KEY_PATH set, it also signs with Apple's cloud certificate and uploads.
# Without them (a pull request's dry run) it stops after the archive.
# No certificate is stored anywhere: the archive is built unsigned, signed "to run locally" so that it carries the
# app's entitlements, and Apple's cloud signing replaces that signature at export.
set -eu
VERSION=${1:?usage: app_archive.sh <version> <build> <out dir>}
BUILD=${2:?usage: app_archive.sh <version> <build> <out dir>}
mkdir -p "${3:?usage: app_archive.sh <version> <build> <out dir>}"
OUT=$(cd "$3" && pwd)
cd "$(dirname "$0")/../app/Tilt"
ARCHIVE="$OUT/Tilt.xcarchive"

xcodebuild -project Tilt.xcodeproj -scheme Tilt -configuration Release -destination 'generic/platform=iOS' \
  -archivePath "$ARCHIVE" -derivedDataPath "$OUT/derived" archive CODE_SIGNING_ALLOWED=NO \
  MARKETING_VERSION="$VERSION" CURRENT_PROJECT_VERSION="$BUILD"

TEAM=$(sed -n 's/.*DEVELOPMENT_TEAM = \([A-Z0-9]*\);.*/\1/p' Tilt.xcodeproj/project.pbxproj | head -1)
APP="$ARCHIVE/Products/Applications/Tilt.app"
entitlements() {   # the file with Xcode's variables filled in
  sed "s/\$(AppIdentifierPrefix)/$TEAM./g; s/\$(TeamIdentifierPrefix)/$TEAM./g; s/\$(CFBundleIdentifier)/app.tilt.blinds/g" \
    "$1" >"$OUT/$1"
  if grep -q '\$(' "$OUT/$1"; then echo "app_archive: $1 has a variable this script does not fill in" >&2; exit 1; fi
}
entitlements Tilt.entitlements
entitlements TiltWidget.entitlements
# Inside first: the app's signature covers its extensions.
codesign -f -s - --entitlements "$OUT/TiltWidget.entitlements" "$APP/PlugIns/TiltWidget.appex"
codesign -f -s - "$APP/PlugIns/TiltAlerts.appex"
codesign -f -s - --entitlements "$OUT/Tilt.entitlements" "$APP"

if [ -z "${ASC_KEY_ID:-}" ]; then echo "app_archive: no App Store Connect key, so nothing is uploaded"; exit 0; fi
cat >"$OUT/export.plist" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>method</key><string>app-store-connect</string>
<key>destination</key><string>upload</string>
<key>teamID</key><string>$TEAM</string>
<key>signingStyle</key><string>automatic</string>
<key>manageAppVersionAndBuildNumber</key><false/>
</dict></plist>
EOF
xcodebuild -exportArchive -archivePath "$ARCHIVE" -exportOptionsPlist "$OUT/export.plist" -exportPath "$OUT/export" \
  -allowProvisioningUpdates -authenticationKeyPath "$ASC_KEY_PATH" -authenticationKeyID "$ASC_KEY_ID" \
  -authenticationKeyIssuerID "$ASC_ISSUER_ID"
