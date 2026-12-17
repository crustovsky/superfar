#!/bin/sh
# Headless smoke runs of the built app: a few scripted sessions on a
# temp tree through the dev aids (offscreen platform, posted keys, a
# grab that quits), each checked for a clean exit and its effect on
# disk. CI runs this after the unit tests; it is what a reviewer could
# not do by hand there. Usage: tools/smoke.sh [path/to/superfar]
set -eu
BIN=${1:-build/src/app/superfar}
BIN=$(realpath "$BIN")
T=$(mktemp -d)
trap 'rm -rf "$T"' EXIT
export QT_QPA_PLATFORM=offscreen XDG_CONFIG_HOME=$T/cfg XDG_STATE_HOME=$T/state
# A scripted session makes no sound: what plays, plays to nobody.
export SDL_AUDIODRIVER=dummy
export QT_LOGGING_RULES='*.warning=false'
# No desktop entries in sight: a scripted session must never open a file
# with its default app on the developer's desktop (CI has none anyway).
export XDG_DATA_HOME=$T/data XDG_DATA_DIRS=$T/data
fail=0

# Each run starts from a fresh config; the state knows the version so the
# about note does not take the keys.
reset() {
    rm -rf "$XDG_CONFIG_HOME" "$XDG_STATE_HOME"
    mkdir -p "$XDG_STATE_HOME/superfar"
    printf '[about]\nlastVersion=%s\n' "$("$BIN" --version | cut -d' ' -f2)" > "$XDG_STATE_HOME/superfar/state.ini"
}
# run NAME KEYS MS ARGS...: a session that posts KEYS after the first load
# and quits MS later. The file operations get time to land: a
# sanitizer build runs slowly.
run() {
    name=$1 keys=$2 ms=$3; shift 3
    if SUPERFAR_DEV_KEYS="$keys" SUPERFAR_GRAB="$T/$name.png" SUPERFAR_GRAB_MS="$ms" \
        timeout 60 "$BIN" "$@" > "$T/$name.log" 2>&1 && [ -s "$T/$name.png" ]; then
        echo "ok   $name"
    else
        echo "FAIL $name (exit $?)"; sed 's/^/     /' "$T/$name.log" | head -20; fail=1
    fi
}
check() {  # check NAME CONDITION...
    name=$1; shift
    if "$@"; then echo "ok   $name"; else echo "FAIL $name"; fail=1; fi
}

mkdir -p "$T/a" "$T/b"
printf 'two\n' > "$T/a/two.txt"
mkdir "$T/a/sub"

reset
run start "" 800 "$T/a" "$T/b"
check "config written with keys" grep -q '^\[keys\]' "$XDG_CONFIG_HOME/superfar/superfar.ini"
check "session saved to state" grep -q '^\[session\]' "$XDG_STATE_HOME/superfar/state.ini"
check "state holds the session, not the config" sh -c "! grep -q '^\[session\]' '$XDG_CONFIG_HOME/superfar/superfar.ini'"
before=$(cat "$XDG_CONFIG_HOME/superfar/superfar.ini")
run restart "" 800
check "second start leaves the config alone" test "$before" = "$(cat "$XDG_CONFIG_HOME/superfar/superfar.ini")"

run mkdir "F7;n;Return" 2500 "$T/a" "$T/b"
check "F7 made the folder" test -d "$T/a/N"
mkdir "$T/r" && printf 'x\n' > "$T/r/a.zzqx"  # alone, so the cursor is on it
run rename "F2;b;Return" 2500 "$T/r" "$T/b"
check "F2 renamed the file" sh -c "test -e '$T/r/B.zzqx' && ! test -e '$T/r/a.zzqx'"
run copy "Ctrl+A;F5;Return" 2500 "$T/a" "$T/b"
check "F5 copied to the other pane" sh -c "test -e '$T/b/two.txt' && test -d '$T/b/sub'"
run newfile "Shift+F4;z;Return" 2500 "$T/a" "$T/b"
check "Shift+F4 made the file" test -f "$T/a/Z"
if command -v bsdtar > /dev/null; then
    run pack "Ctrl+A;Alt+F5;Return" 3500 "$T/a" "$T/b"
    check "Alt+F5 packed the folder into the other pane" sh -c "bsdtar -tf '$T/b/a.zip' | grep -q '^two.txt$'"
fi

run overlays "F1;Escape;F9;Escape;Ctrl+Q;Escape;Alt+Return;Escape;Ctrl+A;Shift+F2;Escape;Shift+F5;Escape;Ctrl+G;Escape;Ctrl+L;Escape" 8000 "$T/a" "$T/b"
# The session brings the cursor back to the Z file from the newfile run;
# Home first, so Return enters a folder instead of opening Z.
run navigation "Home;Return;Backspace;Tab;Ctrl+T;Ctrl+W;Ctrl+H;Ctrl+F5;Insert;Shift+Down;Shift+Up;Space;Asterisk;Ctrl+F1;Ctrl+F1" 7000 "$T/a" "$T/b"
run filter "t;w;Escape;p;Backspace" 3000 "$T/a" "$T/b"
# The keys of the function key layers that have no other session:
# hidden files on Ctrl+F7 (kept in the session), preview on Ctrl+F4, go
# to on Alt+F1, open with on Shift+F3, bookmark on Alt+F6 (set, removed).
run layers "Ctrl+F7;Ctrl+F4;Escape;Alt+F1;Escape;Shift+F3;Escape;Alt+F6;Alt+F6" 5500 "$T/a" "$T/b"
check "Ctrl+F7 showed hidden files" grep -q '^left.1.hidden=true' "$XDG_STATE_HOME/superfar/state.ini"
run layersback "Ctrl+H" 2000 "$T/a" "$T/b"
check "and Ctrl+H still hides them" grep -q '^left.1.hidden=false' "$XDG_STATE_HOME/superfar/state.ini"
# The tree takes the window's keys too: Tab comes back from it to the
# pane, and a function key pressed in it acts on the active tab.
run treekeys "Shift+Tab;Tab;F7;t;k;1;Return;Shift+Tab;F7;t;k;2;Return" 6500 "$T/a" "$T/b"
check "Tab came back from the tree, F7 worked after it and in it" sh -c "test -d '$T/a/TK1' && test -d '$T/a/TK2'"
run badargs "" 1200 /nonexistent/deeper foo://x
run fileargs "" 1200 /etc/hostname /etc
run viewer "Down;F3;Escape" 2000 "$T/a" "$T/b"
if command -v pdftoppm > /dev/null && [ -d /usr/share/mime ]; then
    # Alone in its folder, so the cursor is on it; the pages render in a
    # child. The MIME database must be in sight for the file to be a PDF
    # at all, but desktop entries must not: a data dir with only mime.
    mkdir "$T/pdf" "$T/mime" && cp "$(dirname "$0")/../tests/data/pages.pdf" "$T/pdf/"
    ln -s /usr/share/mime "$T/mime/mime"
    XDG_DATA_DIRS=$T/mime
    run pdfpages "Ctrl+Q;Ctrl+PgDown;Ctrl+End;Ctrl+PgUp;Ctrl+Home;Escape" 4500 "$T/pdf" "$T/b"
    XDG_DATA_DIRS=$T/data
fi
if command -v ffmpeg > /dev/null && [ -d /usr/share/mime ]; then
    # A clip made here, with a tone; the preview plays, seeks, mutes,
    # pauses and closes, and the sound's player goes with it.
    mkdir -p "$T/video" "$T/mime" && ln -sfn /usr/share/mime "$T/mime/mime"
    ffmpeg -nostdin -v error -f lavfi -i testsrc=duration=3:size=320x240:rate=25 \
        -f lavfi -i sine=frequency=440:duration=3 -c:v mpeg4 -c:a aac -shortest "$T/video/clip.mp4"
    XDG_DATA_DIRS=$T/mime
    run video "Ctrl+Q;Ctrl+PgDown;Ctrl+P;Ctrl+Home;Ctrl+M;Ctrl+M;Ctrl+P;Ctrl+End;Escape" 5500 "$T/video" "$T/b"
    XDG_DATA_DIRS=$T/data
    sleep 0.5
    check "the video's sound went with the window" sh -c "! pgrep -f '[f]fplay .*clip.mp4' > /dev/null"
    check "the mute was left as it was found" sh -c "! grep -q '^videoSound=false' '$XDG_STATE_HOME/superfar/state.ini'"
fi
if command -v bsdtar > /dev/null; then
    # F5 inside an archive, onto a folder that has one of the members:
    # the conflict bar asks as for a copy. Skip keeps the old file, the
    # other member lands, and no staging folder is left; then Overwrite.
    mkdir "$T/arc" "$T/arcsrc" "$T/out"
    printf 'new\n' > "$T/arcsrc/two.txt"; printf 'more\n' > "$T/arcsrc/more.txt"
    bsdtar -cf "$T/arc/t.tar" -C "$T/arcsrc" two.txt more.txt
    printf 'old\n' > "$T/out/two.txt"
    run extractskip "Return;Ctrl+A;F5;Return;Alt+S" 4500 "$T/arc" "$T/out"
    check "extract asked, and Skip kept the old file" test "$(cat "$T/out/two.txt")" = old
    check "the other member was extracted" test "$(cat "$T/out/more.txt" 2> /dev/null)" = more
    check "no staging folder is left" sh -c "! ls -A '$T/out' | grep -q '^\.superfar-extract'"
    run extractover "Return;Ctrl+A;F5;Return;Alt+O;Alt+O" 4500 "$T/arc" "$T/out"
    check "Overwrite replaced it" test "$(cat "$T/out/two.txt")" = new
    # Shift+F6 on the archive itself: all of it, without opening it.
    mkdir "$T/whole"
    run extractwhole "Shift+F6;Return" 3500 "$T/arc" "$T/whole"
    check "the whole archive was extracted" test "$(cat "$T/whole/two.txt" "$T/whole/more.txt" 2> /dev/null | tr '\n' ' ')" = "new more "
    # An encrypted one asks in the window (the keys posted here type
    # capitals); Esc leaves nothing behind.
    mkdir "$T/enc" "$T/encout"
    bsdtar -a -cf "$T/enc/s.zip" --options zip:encryption=aes256 --passphrase PW -C "$T/arcsrc" two.txt
    run extractesc "Shift+F6;Return;Escape" 3500 "$T/enc" "$T/encout"
    check "Esc at the password extracted nothing" test -z "$(ls -A "$T/encout")"
    run extractpass "Shift+F6;Return;P;W;Return" 4500 "$T/enc" "$T/encout"
    check "the password opened the archive" test "$(cat "$T/encout/two.txt" 2> /dev/null)" = new
fi
if [ -d /usr/share/mime ]; then
    # An image in the preview: 100% and back, twice over.
    mkdir -p "$T/img" "$T/mime" && ln -sfn /usr/share/mime "$T/mime/mime"
    cp "$(dirname "$0")/../docs/icon.png" "$T/img/" 2> /dev/null || cp "$(dirname "$0")"/../docs/screenshots/preview.png "$T/img/"
    XDG_DATA_DIRS=$T/mime
    run zoom "Ctrl+Q;Ctrl+0;Ctrl+0;Ctrl+0;Escape" 4000 "$T/img" "$T/b"
    XDG_DATA_DIRS=$T/data
fi
if command -v ffmpeg > /dev/null && command -v ffplay > /dev/null && [ -d /usr/share/mime ]; then
    # A tone made here, played to a driver that makes no sound: play,
    # seek, stop, close. The player must not outlive the window.
    mkdir -p "$T/audio" "$T/mime" && ln -sfn /usr/share/mime "$T/mime/mime"
    ffmpeg -nostdin -v error -f lavfi -i sine=frequency=440:duration=20 "$T/audio/tone.wav"
    XDG_DATA_DIRS=$T/mime
    run audio "Ctrl+Q;Ctrl+P;Ctrl+PgDown;Ctrl+P;Ctrl+P" 4500 "$T/audio" "$T/b"
    XDG_DATA_DIRS=$T/data
    sleep 0.5
    check "the player went with the window" sh -c "! pgrep -f '[f]fplay .*tone.wav' > /dev/null"
fi

# The column list on Ctrl+F8: Space on the first row hides Size,
# Shift+Down moves it past Items, the last row resets.
before=$(cat "$XDG_CONFIG_HOME/superfar/superfar.ini")
run columns "Ctrl+F8;Space;Shift+Down;Escape" 3000 "$T/a" "$T/b"
check "the Columns bar hid Size, in the state" grep -q '^left.hidden=.*size' "$XDG_STATE_HOME/superfar/state.ini"
check "and moved it after Items" grep -q '^left.order=.*items,size' "$XDG_STATE_HOME/superfar/state.ini"
run columnsreset "Ctrl+F8;End;Return;Escape" 2500 "$T/a" "$T/b"
check "Reset columns forgot it" sh -c "! grep -q '^left.hidden' '$XDG_STATE_HOME/superfar/state.ini'"
check "the column list left the config alone" test "$before" = "$(cat "$XDG_CONFIG_HOME/superfar/superfar.ini")"

# The properties panel on the one file in its folder: three Tabs reach
# the owner's execute box, Space sets it, Alt+A applies through the job.
chmod 600 "$T/r/B.zzqx"
run permissions "Alt+F2;Tab;Tab;Tab;Space;Alt+A;Escape" 5000 "$T/r" "$T/b"
check "the panel set the owner's execute bit, and only that" test "$(stat -c %a "$T/r/B.zzqx")" = 700
# The same from the list: the config shows the Permissions column, F2
# and Tab reach its cell, the mode is typed.
printf '\n[columns/left]\norder=name,permissions\n' >> "$XDG_CONFIG_HOME/superfar/superfar.ini"
run modecell "F2;Tab;Ctrl+A;6;4;0;Return" 4500 "$T/r" "$T/b"
check "the Permissions cell took 640" test "$(stat -c %a "$T/r/B.zzqx")" = 640

exit $fail
