#!/bin/bash
set -eo pipefail
cd "$(dirname "$0")"
make clean
make CC=clang
app=build/TurboAgent.app/Contents
res="$app/Resources"
mkdir -p "$app/MacOS" "$res/ru.lproj" "$res/bin" build/vterm
( cd build/vterm; clang -std=gnu99 -O2 -I../../mac/libvterm-0.3.3/include -c ../../mac/libvterm-0.3.3/src/*.c )
clang -std=gnu99 -O2 -Imac/libvterm-0.3.3/include mac/TurboAgent.m cJSON.c build/vterm/*.o -lz -framework IOKit -framework OpenGL -framework Cocoa -framework ApplicationServices -o "$app/MacOS/TurboAgent"
cp mac/Info.plist "$app/"
cp mac/{Mono.ttf,OFL.txt,Nerd-LICENSE,TurboAgent.icns} LICENSE.cJSON "$res/"
cp mac/libvterm-0.3.3/LICENSE "$res/libvterm-LICENSE"
install -m 755 turboagent "$res/bin/turboagent"
plutil -lint "$app/Info.plist"
test -x /opt/local/bin/curl || echo 'Requires MacPorts curl'
