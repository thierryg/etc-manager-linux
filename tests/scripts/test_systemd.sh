#!/usr/bin/env bash
# Installs Etc Manager in a disposable container where systemd really runs. This
# verifies that the restrictions of the unit do not block the monitoring, the
# identification of processes or the restoration of files.
#
# Usage: tests/scripts/test_systemd.sh [IMAGE] (a Debian or Ubuntu image)
set -Eeuo pipefail

IMAGE="${1:-debian:12}"
NAME="etc-manager-systemd-$$"
cd "$(dirname "$0")/../.."
trap 'docker rm -f "$NAME" >/dev/null 2>&1' EXIT

inside() { docker exec "$NAME" "$@"; }
ok() { printf 'ok   %s\n' "$*"; }
eventually() {
    local attempt
    for ((attempt = 0; attempt < 60; attempt++)); do
        "$@" >/dev/null 2>&1 && return 0
        sleep 0.5
    done
    "$@"
}
fail() {
    printf 'FAIL %s\n' "$*"
    inside journalctl --no-pager -n 40 -u etc-managerd || true
    exit 1
}

# systemd needs its own writable control group, and unit restrictions need the
# system calls that Docker filters. The container has no access to the host.
docker run -d --name "$NAME" --cgroupns=private --tmpfs /run --tmpfs /run/lock \
    --cap-add SYS_ADMIN --cap-add SYS_PTRACE \
    --security-opt seccomp=unconfined --security-opt apparmor=unconfined \
    "$IMAGE" sh -c 'apt-get update -q && apt-get install -y -q systemd dbus &&
        mount -o remount,rw /sys/fs/cgroup && exec /lib/systemd/systemd' >/dev/null
for ((attempt = 0; attempt < 120; attempt++)); do
    inside systemctl is-active --quiet multi-user.target >/dev/null 2>&1 && break
    sleep 1
done
inside systemctl is-active --quiet dbus.service || inside systemctl start dbus.service
ok "systemd is running"

tar -c --exclude=.git --exclude='./build*' --exclude=./docs/screenshots . |
    docker exec -i "$NAME" sh -c 'mkdir /work && tar -x -C /work'
inside /work/scripts/install.sh --yes --no-tools --tray no --autostart no >/dev/null 2>&1 ||
    fail "installation"
inside systemctl is-enabled --quiet etc-managerd || fail "the service is not enabled"
inside systemctl is-active --quiet etc-managerd || fail "the service is not started"
ok "the service is enabled and started"

CLI=/usr/local/bin/etc-manager-cli
eventually inside "$CLI" status || fail "the service does not answer"
inside bash -c 'echo one >/etc/demo.conf'
eventually inside sh -c "$CLI log | grep demo.conf" || fail "the change is not recorded"
# "true" is last, because bash replaces itself with its last external command.
inside bash -c 'echo two >/etc/demo.conf; sleep 0.2; true'
eventually inside sh -c "$CLI log | grep 'Modify demo.conf'" || fail "the change is not recorded"
inside sh -c "$CLI log --limit 1 --json" | tr -d '\n ' | grep '"process":"bash"' >/dev/null ||
    { inside "$CLI" show "$(inside "$CLI" log --limit 1 | awk 'NR == 1 { print $1 }')"
        fail "the process is not identified"; }
ok "the change and its process are recorded"

ID="$(inside "$CLI" log --limit 1 | awk 'NR == 1 { print $1 }')"
inside "$CLI" revert "$ID" --yes >/dev/null || fail "revert"
[[ "$(inside cat /etc/demo.conf)" == one ]] || fail "the file was not reverted"
ok "the change is reverted"

inside systemctl stop etc-managerd
inside sh -c 'echo offline >/etc/demo.conf'
inside systemctl start etc-managerd
eventually inside sh -c "$CLI log --limit 1 --json | grep offline" || fail "offline change"
ok "a change made while the service was stopped is found"
# The message about the loopback device only concerns containers.
[[ -z "$(inside journalctl -q --no-pager -p warning -u etc-managerd | grep -v 'loopback network')" ]] || fail "warnings in the journal"
ok "the journal contains no warning"

inside /work/scripts/install.sh --yes --no-deps --tray no --autostart no >/dev/null 2>&1 ||
    fail "second installation"
eventually inside sh -c "$CLI log | grep 'Modify demo.conf'" || fail "the history was lost"
ok "an upgrade keeps the history"

inside /usr/local/share/etc-manager-linux/uninstall.sh --yes --keep-packages >/dev/null 2>&1 ||
    fail "removal"
[[ -z "$(inside systemctl list-unit-files -q 'etc-managerd*')" ]] || fail "the unit remains"
inside test ! -e /etc/.git || fail "the history remains"
ok "the removal stops and deletes the service"
