#!/bin/bash
set -eo pipefail
export LANG=en_US.UTF-8
cd "$(dirname "$0")"
bash build-app.sh
clang -std=gnu99 mac/Backdrop.m -framework Cocoa -o build/backdrop
build/backdrop
vol="TurboAgent 0.3.0"
disk="/Volumes/$vol"
test ! -e "$disk"
hdiutil create -ov -size 24m -fs HFS+ -volname "$vol" build/layout.dmg
hdiutil attach -noautoopen build/layout.dmg
trap 'hdiutil detach "$disk" || true' EXIT
ditto build/TurboAgent.app "$disk/TurboAgent.app"
ln -s /Applications "$disk/Applications"
mkdir "$disk/.background"
cp build/background.tiff "$disk/.background/"
osascript <<'APPLESCRIPT'
tell application "Finder"
 tell disk "TurboAgent 0.3.0"
  open
  set current view of container window to icon view
  set toolbar visible of container window to false
  set statusbar visible of container window to false
  set bounds of container window to {130, 120, 690, 420}
  set opts to icon view options of container window
  set arrangement of opts to not arranged
  set icon size of opts to 100
  set text size of opts to 13
  set background picture of opts to file ".background:background.tiff"
  set position of item "TurboAgent.app" of container window to {134,135}
  set position of item "Applications" of container window to {426,135}
  update without registering applications
  delay 2
  close
  delay 2
 end tell
end tell
APPLESCRIPT
sync
hdiutil detach "$disk"
trap - EXIT
hdiutil convert build/layout.dmg -ov -format UDZO -o build/TurboAgent-0.3.0.dmg
hdiutil verify build/TurboAgent-0.3.0.dmg
