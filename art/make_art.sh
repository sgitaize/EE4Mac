#!/bin/zsh
# art/make_art.sh - Symbol und Banner aus den Quellen neu erzeugen (nur macOS-Bordmittel: python3, swiftc, iconutil).
#   art/logo.svg, art/logo-small.svg   <- art/gen_logo.py
#   art/EE4Mac.icns                    <- logo.svg (ab 64 px), logo-small.svg (16/32 px); von Launcher- und Setup-App benutzt
#   art/logo-512.png                   Vorschau (README)
#   launcher/LogoImage.swift           Symbol (256 px) eingebettet für die Seitenleiste des Launchers
#   art/banner.svg, art/banner.png (1280x320), art/banner@2x.png (2560x640)   GitHub-Banner
# Die Ergebnisse liegen im Repo; Bau-Skripte brauchen dieses Skript nicht.
set -e
ROOT=${0:A:h:h}
cd "$ROOT"
w=$(mktemp -d); trap 'rm -rf "$w"' EXIT
python3 art/gen_logo.py >/dev/null
swiftc -O art/render.swift -o $w/render
swiftc -O art/banner.swift -o $w/banner
set_=$w/EE4Mac.iconset; mkdir -p $set_
r() { $w/render art/$1 $set_/$2 $3; }
r logo-small.svg icon_16x16.png 16
r logo-small.svg icon_16x16@2x.png 32
r logo-small.svg icon_32x32.png 32
r logo.svg icon_32x32@2x.png 64
r logo.svg icon_128x128.png 128
r logo.svg icon_128x128@2x.png 256
r logo.svg icon_256x256.png 256
r logo.svg icon_256x256@2x.png 512
r logo.svg icon_512x512.png 512
r logo.svg icon_512x512@2x.png 1024
iconutil -c icns $set_ -o art/EE4Mac.icns
cp $set_/icon_512x512.png art/logo-512.png
{
    print "// LogoImage.swift - EE4Mac-Symbol (256 px PNG) für die Seitenleiste. ERZEUGT von art/make_art.sh, nicht von Hand ändern."
    print "import AppKit"
    print "enum LogoImage {"
    print "    static let image: NSImage? = Data(base64Encoded: png).flatMap { NSImage(data: \$0) }"
    print -n "    static let png = \""
    base64 -i $set_/icon_128x128@2x.png | tr -d '\n'
    print "\""
    print "}"
} > launcher/LogoImage.swift
$w/banner art/logo.svg art/banner.svg >/dev/null
$w/render art/banner.svg art/banner.png 1280 320
$w/render art/banner.svg art/banner@2x.png 2560 640
ls -la art/EE4Mac.icns art/banner.png art/banner@2x.png launcher/LogoImage.swift
