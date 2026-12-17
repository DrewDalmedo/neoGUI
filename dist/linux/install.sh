#!/bin/sh
# Installs neoGUI on Linux so that the desktop knows it: the program, its
# entry in the list of apps, its icon, and what software centres show.
#
#   dist/linux/install.sh                          for you alone, in ~/.local
#   sudo dist/linux/install.sh --prefix /usr/local for everyone on the computer
#   dist/linux/install.sh --uninstall              takes it out again (give the
#                                                  same --prefix as before)
#
# It installs target/linux/release/neogui, made by `sadl build --release`,
# unless --binary names another. A CMake build installs the same files with
# `cmake --install`, and dist/linux/package.sh makes .deb and .rpm packages.
#
# Options: --prefix DIR, --binary FILE, --uninstall, and --destdir DIR, which
# puts the files under DIR as if it were /, for making packages.
set -eu

id=io.github.drewdalmedo.neogui
dist=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$dist/../.." && pwd)

prefix=${HOME:?}/.local
destdir=
binary=$top/target/linux/release/neogui
uninstall=false

usage() {
    sed -n '2,17s/^# \{0,1\}//p' "$0"
}

while [ $# -gt 0 ]; do
    case $1 in
    --prefix) prefix=${2:?--prefix needs a folder}; shift ;;
    --destdir) destdir=${2:?--destdir needs a folder}; shift ;;
    --binary) binary=${2:?--binary needs a file}; shift ;;
    --uninstall) uninstall=true ;;
    -h | --help) usage; exit 0 ;;
    *) echo "install.sh: unknown option $1" >&2; usage >&2; exit 2 ;;
    esac
    shift
done

case $prefix in
/*) prefix=${prefix%/} ;;
*) echo "install.sh: --prefix must be a full path, such as /usr/local" >&2; exit 2 ;;
esac
root=$destdir$prefix

icon_sizes="16 24 32 48 64 128 256 512"
files="bin/neogui
share/applications/$id.desktop
share/icons/hicolor/scalable/apps/$id.svg
share/metainfo/$id.metainfo.xml
share/doc/neogui/LICENSE
share/doc/neogui/THIRD-PARTY-NOTICES.md
share/doc/neogui/README.md"
for size in $icon_sizes; do
    files="$files
share/icons/hicolor/${size}x${size}/apps/$id.png"
done

# Tells a running desktop about the change. Not when making a package: its
# own installer does this.
refresh() {
    [ -z "$destdir" ] || return 0
    if command -v update-desktop-database >/dev/null 2>&1; then
        update-desktop-database -q "$root/share/applications" 2>/dev/null || true
    fi
    icons=$root/share/icons/hicolor
    if [ -d "$icons" ]; then
        # A cache older than the folder is not used.
        touch "$icons"
        if [ -f "$icons/icon-theme.cache" ] && command -v gtk-update-icon-cache >/dev/null 2>&1; then
            gtk-update-icon-cache -q -t -f "$icons" || true
        fi
    fi
}

if $uninstall; then
    echo "$files" | while IFS= read -r file; do
        if [ -e "$root/$file" ]; then
            rm -f "$root/$file"
            echo "removed $root/$file"
        fi
    done
    rmdir "$root/share/doc/neogui" 2>/dev/null || true
    refresh
    exit 0
fi

if [ ! -f "$binary" ]; then
    echo "install.sh: $binary is not there. Build it first with \`sadl build --release\`," >&2
    echo "or name another with --binary." >&2
    exit 1
fi

# The desktop starts programs by name only from folders in every session's
# PATH; anywhere else the entry needs the full path, quoted.
case $prefix in
/usr | /usr/local) exec_line="Exec=neogui %F" ;;
*)
    case $prefix in
    *[\"\`\$\\]*)
        echo "install.sh: the desktop entry cannot name a folder with \" \` \$ or \\ in it" >&2
        exit 2
        ;;
    esac
    exec_line="Exec=\"$prefix/bin/neogui\" %F"
    ;;
esac

put() { # mode, from, to (under $root)
    install -D -m "$1" "$2" "$root/$3"
    echo "installed $root/$3"
}

put 0755 "$binary" bin/neogui

entry=$(mktemp)
trap 'rm -f "$entry"' EXIT
while IFS= read -r line; do
    case $line in
    Exec=*) printf '%s\n' "$exec_line" ;;
    *) printf '%s\n' "$line" ;;
    esac
done < "$dist/$id.desktop" > "$entry"
put 0644 "$entry" "share/applications/$id.desktop"

put 0644 "$dist/$id.svg" "share/icons/hicolor/scalable/apps/$id.svg"
for size in $icon_sizes; do
    put 0644 "$dist/icons/${size}x${size}/$id.png" "share/icons/hicolor/${size}x${size}/apps/$id.png"
done
put 0644 "$dist/$id.metainfo.xml" "share/metainfo/$id.metainfo.xml"
for doc in LICENSE THIRD-PARTY-NOTICES.md README.md; do
    put 0644 "$top/$doc" "share/doc/neogui/$doc"
done

refresh

if [ -z "$destdir" ]; then
    case ":$PATH:" in
    *":$prefix/bin:"*) ;;
    *) echo "note: $prefix/bin is not in your PATH, so a terminal will not find neogui by name." ;;
    esac
fi
