#!/bin/sh
# Runs a test program on a session bus of its own, with a home of its own:
# the GVfs daemons that bus starts then serve that home, so a test can
# list, restore from and empty a trash that is not the user's.
#   tools/private-bus.sh build/tests/test_jobs trashAsTheBackendShowsIt
# Without dbus-run-session the test is not run (it would skip itself).
set -eu
command -v dbus-run-session >/dev/null || { echo "no dbus-run-session: not run"; exit 0; }
home=$(mktemp -d "${TMPDIR:-/tmp}/superfar-bus.XXXXXX")
trap 'rm -rf "$home"' EXIT
mkdir -m 700 "$home/run"
env HOME="$home" XDG_DATA_HOME="$home/data" XDG_RUNTIME_DIR="$home/run" SUPERFAR_TEST_HOME="$home" \
    dbus-run-session -- "$@"
