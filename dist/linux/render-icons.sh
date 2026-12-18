#!/bin/sh
# Draws the app icon's PNG sizes from io.github.drewdalmedo.neogui.svg, the
# square icon (the artwork of assets/logo/neogui-icon.svg with room at the
# sides). Run it after changing the icon. Needs rsvg-convert (librsvg2-bin).
set -eu
cd "$(dirname "$0")"
for size in 16 24 32 48 64 128 256 512; do
    mkdir -p "icons/${size}x${size}"
    rsvg-convert -w "$size" -h "$size" -o "icons/${size}x${size}/io.github.drewdalmedo.neogui.png" \
        io.github.drewdalmedo.neogui.svg
done
