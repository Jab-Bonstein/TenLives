#!/bin/zsh
# build_app.sh [KIT]: the finished TenLives.app for everyone -> TenLives/build/release/TenLives.app
# macOS 11 Big Sur and later, Apple silicon and Intel in one app, with the build kit inside (default: a fresh one from cheetah/release/make_kit.py).
# Not through the Xcode project: Xcode 27 refuses anything before macOS 12, its compiler does not. (The project is for working on the app.)
set -e
cd ${0:A:h}; ROOT=${PWD:h}; O=build/release; A=$O/TenLives.app; W=$O/work; MIN=11.0; VER=$(sed -n 's/.*MARKETING_VERSION: "\(.*\)"/\1/p' project.yml); XC=$(xcode-select -p)
rm -rf $O; mkdir -p $W/car $A/Contents/{MacOS,Resources,Frameworks}
p=(); for a in arm64 x86_64; do xcrun swiftc -O -wmo -swift-version 5 -parse-as-library -module-name TenLives -target $a-apple-macos$MIN -Xlinker -rpath -Xlinker @executable_path/../Frameworks TenLives/*.swift -o $W/$a > $W/$a.log 2>&1 & p+=($!); done
xcrun actool TenLives/Assets.xcassets --compile $W/car --platform macosx --minimum-deployment-target $MIN --app-icon AppIcon --output-partial-info-plist $W/icon.plist > $W/actool.log 2>&1 & p+=($!)
for q in $p; do wait $q || { command grep -h "error" $W/*.log | head; exit 1; }; done
lipo -create $W/arm64 $W/x86_64 -output $A/Contents/MacOS/TenLives; strip -x $A/Contents/MacOS/TenLives 2>/dev/null; cp $W/car/* $A/Contents/Resources/
cp $XC/Toolchains/XcodeDefault.xctoolchain/usr/lib/swift-5.5/macosx/libswift_Concurrency.dylib $A/Contents/Frameworks/		# Big Sur has no async/await of its own
K=$1; [[ -n $K ]] || { K=$PWD/$W/Kit; /opt/homebrew/bin/python3 -I $ROOT/cheetah/release/make_kit.py $K | tail -1; }
rsync -a --exclude /build --exclude /sysroot --exclude .DS_Store $K/ $A/Contents/Resources/Kit/
print "$VER $(cd $A/Contents/Resources/Kit; command find . -type f -not -name VERSION -print0 | LC_ALL=C sort -z | xargs -0 shasum | shasum | cut -c1-16)" > $A/Contents/Resources/Kit/VERSION
cat > $A/Contents/Info.plist <<P
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleDevelopmentRegion</key><string>en</string><key>CFBundleExecutable</key><string>TenLives</string><key>CFBundleIdentifier</key><string>com.jab.TenLives</string>
<key>CFBundleName</key><string>TenLives</string><key>CFBundleDisplayName</key><string>TenLives</string><key>CFBundlePackageType</key><string>APPL</string><key>CFBundleInfoDictionaryVersion</key><string>6.0</string>
<key>CFBundleShortVersionString</key><string>$VER</string><key>CFBundleVersion</key><string>1</string><key>CFBundleIconFile</key><string>AppIcon</string><key>CFBundleIconName</key><string>AppIcon</string>
<key>LSMinimumSystemVersion</key><string>$MIN</string><key>LSApplicationCategoryType</key><string>public.app-category.utilities</string><key>NSHumanReadableCopyright</key><string>Every Mac OS, on every Intel Mac.</string>
<key>NSPrincipalClass</key><string>NSApplication</string><key>NSHighResolutionCapable</key><true/>
<key>NSRemovableVolumesUsageDescription</key><string>TenLives writes the installer to the disk you chose.</string>
</dict></plist>
P
xattr -cr $A; codesign -f -s - $A/Contents/Frameworks/*.dylib 2>/dev/null; codesign -f -s - $A 2>/dev/null; codesign --verify --strict $A; rm -rf $W
print "$A  $(lipo -archs $A/Contents/MacOS/TenLives), macOS $MIN and later, $(du -sm $A | cut -f1) MB"
