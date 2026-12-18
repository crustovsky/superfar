#!/bin/sh
# Copies this tree into a prefix, ~/.local by default: ./install.sh [prefix]
set -eu
prefix="${1:-$HOME/.local}"
# Absolute before the folder changes: a relative prefix is meant from
# where the script was called, and the desktop entry needs a full path.
case "$prefix" in /*) ;; *) prefix="$PWD/$prefix" ;; esac
# A line break cannot be written to a desktop entry at all, and a percent
# sign in the program's path is read one way by the format (%%) and
# another by GLib, which then does not find the program.
case "$prefix" in *"
"* | *%*) echo "install: a prefix with a line break or a % in it cannot be named in a desktop entry" >&2; exit 1 ;; esac
cd "$(dirname "$0")"
mkdir -p "$prefix"
cp -r bin share "$prefix/"
# The entry names the binary by its full path: a launcher's PATH rarely
# has the prefix on it. Quoted as the desktop entry format asks, so a
# space or a dollar sign in the prefix stays part of the path: \ " ` $
# get a backslash, which the file format then wants doubled.
entry="$prefix/share/applications/superfar.desktop"
quoted=$(printf '%s' "$prefix/bin/superfar" | sed -e 's/\\/\\\\\\\\/g' -e 's/["`$]/\\\\&/g')
LINE="Exec=\"$quoted\" %U" awk '/^Exec=/ { print ENVIRON["LINE"]; next } { print }' "$entry" > "$entry.new"
mv "$entry.new" "$entry"
if command -v update-desktop-database >/dev/null 2>&1; then
    update-desktop-database "$prefix/share/applications" || true
fi
echo "superfar installed under $prefix; make sure $prefix/bin is on PATH"
