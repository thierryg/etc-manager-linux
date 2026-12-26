#!/usr/bin/env bash
# End-to-end tests: the service and the command line client on a private bus,
# with temporary directories instead of /etc.
set -uo pipefail

DAEMON="$1" CLI="$2"
command -v dbus-run-session >/dev/null || exit 77 # Skipped.
if [[ -z "${ETCMGR_PRIVATE_BUS:-}" ]]; then
    ETCMGR_PRIVATE_BUS=1 exec dbus-run-session -- bash "$0" "$@"
fi

WORK="$(mktemp -d)"
ETC="$WORK/etc"
FAILURES=0
PID=""
stop() {
    [[ -z "$PID" ]] || { kill "$PID" && wait "$PID"; } 2>/dev/null
    PID=""
}
trap 'stop; rm -rf -- "$WORK"' EXIT

expect() { # expect CODE DESCRIPTION COMMAND...
    local code="$1" description="$2" actual
    shift 2
    "$@" >"$WORK/output" 2>&1
    actual=$?
    if [[ "$actual" == "$code" ]]; then
        printf 'ok   %s\n' "$description"
    else
        printf 'FAIL %s (exit %s instead of %s)\n' "$description" "$actual" "$code"
        sed 's/^/     /' "$WORK/output" "$WORK/service.log"
        FAILURES=$((FAILURES + 1))
    fi
}
contains() { # contains TEXT COMMAND...
    local text="$1"
    shift
    "$@" 2>&1 | tee "$WORK/contains" | grep -F -- "$text" >/dev/null || { cat "$WORK/contains"; return 1; }
}
cli() { "$CLI" --session-bus --directory "$ETC" "$@"; }
eventually() { # eventually COMMAND...: retries during 15 seconds
    local attempt
    for ((attempt = 0; attempt < 75; attempt++)); do
        "$@" >/dev/null 2>&1 && return 0
        sleep 0.2
    done
    "$@"
}
start() {
    "$DAEMON" --session-bus --directory "$ETC" --config "$WORK/config/config.json" \
        --state "$WORK/state" >>"$WORK/service.log" 2>&1 &
    PID=$!
    eventually cli status
}

mkdir -p "$ETC/ssh"
printf 'atlas\n' >"$ETC/hostname"
printf 'Port 22\n' >"$ETC/ssh/sshd_config"
: >"$WORK/service.log"

expect 0 "version" "$CLI" --version
expect 2 "missing command" cli
expect 2 "unknown command" cli unknown
expect 1 "stopped service" cli status
expect 0 "the service starts" start
expect 0 "the directory is monitored" contains "$ETC" cli status
expect 0 "the history is private" test "$(stat -c %a "$ETC/.git")" = 700
expect 1 "a second instance is refused" "$DAEMON" --session-bus --directory "$ETC" \
    --config "$WORK/config/config.json" --state "$WORK/state"

printf 'Port 2222\n' >"$ETC/ssh/sshd_config"
expect 0 "a change is recorded" eventually contains "Modify ssh/sshd_config" cli log
expect 0 "the log can be filtered" contains "sshd_config" cli log --search sshd
ID="$(cli log --json --limit 1 | sed -n 's/^ *"id": "\([0-9a-f]*\)".*/\1/p' | head -n 1)"
expect 0 "the JSON output has identifiers" test "${#ID}" -ge 40
expect 0 "the difference is displayed" contains "+Port 2222" cli patch "$ID"
expect 0 "the author and the files are displayed" contains "ssh/sshd_config" cli show "$ID"
expect 0 "a patch is saved" cli patch "$ID" --output "$WORK/change.patch"
expect 0 "the patch can be applied" bash -c \
    'mkdir -p "$1/copy/ssh" && echo "Port 22" >"$1/copy/ssh/sshd_config" && cd "$1/copy" &&
     patch -p1 <"$1/change.patch" && grep -qx "Port 2222" ssh/sshd_config' _ "$WORK"
expect 0 "a revision is tagged" cli tag "$ID" before-upgrade
expect 0 "a change is reverted" cli revert "$ID" --yes
expect 0 "the file is back" grep -qx "Port 22" "$ETC/ssh/sshd_config"
expect 0 "a file is restored" cli restore "$ID" ssh/sshd_config --yes
expect 0 "the file has the chosen version" grep -qx "Port 2222" "$ETC/ssh/sshd_config"
expect 1 "an unknown revision is refused" cli revert 0123456789 --yes

mkdir "$WORK/site"
echo one >"$WORK/site/page"
expect 0 "another directory is added" cli add "$WORK/site"
echo two >"$WORK/site/page"
SITE="$WORK/site"
expect 0 "its changes are recorded" eventually contains "Modify page" cli log --directory "$SITE"
expect 0 "the directory itself is not modified" test ! -e "$WORK/site/.git"
expect 1 "a system directory is refused" cli add /proc

stop
printf 'zeus\n' >"$ETC/hostname"
expect 0 "the service starts again" start
expect 0 "a change made meanwhile is found" eventually contains "Modify hostname" cli log
expect 0 "the added directory is still monitored" contains "$WORK/site" cli status
expect 0 "a directory is removed" cli remove "$SITE" --yes --delete-history
expect 1 "it is not monitored anymore" cli log --directory "$SITE"
expect 0 "its history is deleted" bash -c '[[ -z "$(ls -A "$1/state/repositories")" ]]' _ "$WORK"
expect 0 "the service stops cleanly" bash -c 'kill "$1"; for i in {1..50}; do
    kill -0 "$1" 2>/dev/null || exit 0; sleep 0.1; done; exit 1' _ "$PID"
wait "$PID"
expect 0 "its exit code is 0" test "$?" = 0
PID=""

printf '%s failures\n' "$FAILURES"
((FAILURES == 0))
