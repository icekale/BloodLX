#!/bin/bash
# Builds out/BloodLX.app on macOS (Apple silicon). Needs Blood 0.0.25 and Xcode Command Line Tools 16.3+.
set -euo pipefail
cd "$(dirname "$0")/../.."
export PATH="$HOME/.blood/bin:$PATH"
version=$(sed -n 's/^ *version: "\(.*\)"/\1/p' app/bloodlx/package.blood)
[ -n "$version" ] || { echo "no version in app/bloodlx/package.blood"; exit 1; }
app=out/BloodLX.app
rm -rf "$app"
mkdir -p "$app/Contents/MacOS" "$app/Contents/Resources"
blood build --release bloodlx.main -o "$app/Contents/MacOS/BloodLX"
cp -R LICENSE NOTICE licenses "$app/Contents/Resources/"

cat > "$app/Contents/Info.plist" <<P
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleIdentifier</key><string>com.bloodlx.app</string>
  <key>CFBundleName</key><string>BloodLX</string>
  <key>CFBundleDisplayName</key><string>BloodLX</string>
  <key>CFBundleExecutable</key><string>BloodLX</string>
  <key>CFBundlePackageType</key><string>APPL</string>
  <key>CFBundleShortVersionString</key><string>$version</string>
  <key>CFBundleVersion</key><string>$version</string>
  <key>LSMinimumSystemVersion</key><string>15.0</string>
  <key>LSApplicationCategoryType</key><string>public.app-category.music</string>
  <key>LSMultipleInstancesProhibited</key><true/>
  <key>NSHighResolutionCapable</key><true/>
  <key>NSHumanReadableCopyright</key><string>GNU AGPL v3.0. Unofficial; not affiliated with LX Music.</string>
</dict></plist>
P

codesign --force --sign - --identifier com.bloodlx.app "$app"
echo "$app"
