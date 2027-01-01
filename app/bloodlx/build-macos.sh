#!/bin/bash
# Builds out/BloodLX.app on macOS (Apple silicon). Needs Blood 0.0.30 and Xcode Command Line Tools 16.3+.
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
# Only our own .mjs scripts and README are copied. Official ByteDance security JS/HTML
# and `security/` are deliberately never copied into the app bundle.
mkdir -p "$app/Contents/Resources/qishui-signer"
for f in tools/qishui-signer/*.mjs tools/qishui-signer/README.md; do
  cp "$f" "$app/Contents/Resources/qishui-signer/"
done
if [ -d "$app/Contents/Resources/qishui-signer/security" ]; then
  echo "refusing to package qishui-signer/security" >&2
  exit 1
fi

icons=$(mktemp -d)/BloodLX.iconset
mkdir "$icons"
for s in 16 32 128 256 512; do
  sips -z $s $s app/bloodlx/icon/logo-macos.png --out "$icons/icon_${s}x$s.png" >/dev/null
  sips -z $((s * 2)) $((s * 2)) app/bloodlx/icon/logo-macos.png --out "$icons/icon_${s}x$s@2x.png" >/dev/null
done
iconutil -c icns "$icons" -o "$app/Contents/Resources/BloodLX.icns"

cat > "$app/Contents/Info.plist" <<P
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>CFBundleIdentifier</key><string>com.bloodlx.app</string>
  <key>CFBundleName</key><string>BloodLX</string>
  <key>CFBundleDisplayName</key><string>BloodLX</string>
  <key>CFBundleExecutable</key><string>BloodLX</string>
  <key>CFBundleIconFile</key><string>BloodLX</string>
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
