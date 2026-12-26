#!/usr/bin/env bash
# Installs, uses and removes Etc Manager as root in a disposable container. This
# is the only test that covers the identification of processes with fanotify, the
# system bus and polkit.
#
# Usage: tests/scripts/test_container.sh IMAGE [install.sh options...]
set -Eeuo pipefail

if [[ "${1:-}" != --inside ]]; then
    IMAGE="${1:?Usage: $0 IMAGE [install.sh options]}"
    shift
    cd "$(dirname "$0")/../.."
    # The sources are sent through a pipe: the Docker service cannot always read
    # the file system of the user (sshfs, NFS). SYS_ADMIN is needed by fanotify.
    tar -c --exclude=.git --exclude='./build*' --exclude=./docs/screenshots . |
        docker run --rm -i --cap-add SYS_ADMIN --cap-add SYS_PTRACE \
            "$IMAGE" bash -c '
                command -v tar >/dev/null || dnf install -y -q tar >/dev/null
                mkdir /work && tar -x -C /work && cd /work &&
                exec bash tests/scripts/test_container.sh --inside "$@"' _ "$@"
    exit
fi
shift
# shellcheck source=scripts/lib/common.sh
source scripts/lib/common.sh
trap 'printf "FAIL line %s\n" "$LINENO"; tail -n 20 /tmp/install.log /tmp/service.log 2>/dev/null' ERR

ok() { printf 'ok   %s\n' "$*"; }
cli() { /usr/local/bin/etc-manager-cli "$@"; }
eventually() {
    local attempt
    for ((attempt = 0; attempt < 60; attempt++)); do
        "$@" >/dev/null 2>&1 && return 0
        sleep 0.5
    done
    "$@"
}
logged() { cli log --json --limit 20 | tr -d '\n ' | grep -- "$1"; }
inventory() { # Files outside of the package manager.
    find /usr/local /etc/systemd/system /etc/init.d /usr/share/polkit-1/actions \
        /usr/share/dbus-1 /var/lib -name '*[Ee]tc*[Mm]anager*' 2>/dev/null | sort
    find /etc -maxdepth 1 -name '.git*'
}

detect_distribution
if [[ "$DISTRO_FAMILY" == gentoo && ! -d /var/db/repos/gentoo/dev-vcs ]]; then
    # The images have no package tree. Binary packages avoid hours of compilation.
    emerge-webrsync -q >/dev/null 2>&1
    getuto >/dev/null 2>&1 || true
    # Portage cannot create its namespaces in a container.
    export FEATURES="getbinpkg -ipc-sandbox -network-sandbox -pid-sandbox -mount-sandbox -sandbox -usersandbox"
fi
if [[ "$DISTRO_FAMILY" == fedora ]]; then
    # The default bus of Fedora only works with systemd.
    dnf install -y -q dbus-daemon dbus-tools >/dev/null 2>&1
fi
PACKAGES_BEFORE="$(list_installed_packages)"
scripts/install.sh --yes --tray no --autostart yes "$@" >/tmp/install.log 2>&1 </dev/null
grep '^Warning' /tmp/install.log || true
ok "installation on $DISTRO_NAME"
if [[ " $* " != *" --no-tools "* ]]; then
    for tool in meld kdiff3; do
        if command -v "$tool" >/dev/null; then ok "$tool is installed"; else echo "MISSING $tool"; fi
    done
fi
[[ "$(stat -c %a /etc/.git)" == 700 ]] && is_managed_repository /etc/.git
ok "the history of /etc is private"

mkdir -p /run/dbus
dbus-uuidgen --ensure
[[ -S /run/dbus/system_bus_socket ]] || dbus-daemon --system --fork
for polkitd in /usr/lib/polkit-1/polkitd /usr/libexec/polkitd /usr/libexec/polkit-1/polkitd; do
    if [[ -x "$polkitd" ]]; then
        "$polkitd" --no-debug >/tmp/polkit.log 2>&1 &
        break
    fi
done
/usr/local/sbin/etc-managerd >/tmp/service.log 2>&1 &
SERVICE=$!
eventually cli status
ok "the service answers on the system bus"

useradd -m alice
printf 'color = blue\n' >/etc/demo.conf
chown alice /etc/demo.conf
# This change can be grouped with those of useradd, so its title is not known.
eventually bash -c '/usr/local/bin/etc-manager-cli log demo.conf --json | grep "\"id\""'
su alice -s /bin/bash -c "sed -n w/dev/null /etc/demo.conf; printf 'color = red\n' >/etc/demo.conf"
eventually logged 'Modifydemo.conf'
cli show "$(cli log --limit 1 | awk 'NR == 1 { print $1 }')"
logged '"process":"bash"[^}]*"user":"alice"' >/dev/null
ok "the user and the process are identified"

ID="$(cli log --limit 1 | awk 'NR == 1 { print $1 }')"
if su alice -s /bin/bash -c "/usr/local/bin/etc-manager-cli revert $ID --yes" >/tmp/denied 2>&1; then
    echo "FAIL a regular user reverted a change without a password"
    exit 1
fi
grep -qx 'color = red' /etc/demo.conf
ok "a regular user cannot revert without a password"
cli revert "$ID" --yes >/dev/null
grep -qx 'color = blue' /etc/demo.conf
[[ "$(stat -c %U /etc/demo.conf)" == alice ]]
ok "root reverts the change and the owner is kept"

mkdir -p /srv/site
cli add /srv/site >/dev/null
echo hello >/srv/site/page
eventually bash -c '/usr/local/bin/etc-manager-cli log --directory /srv/site | grep "Add page"'
ok "another directory is monitored"

status=0
QT_QPA_PLATFORM=offscreen timeout 5 /usr/local/bin/etc-manager >/tmp/gui.log 2>&1 || status=$?
[[ "$status" == 124 ]] || { cat /tmp/gui.log; exit 1; }
ok "the interface starts"

kill "$SERVICE"
wait "$SERVICE"
ok "the service stops cleanly"

/usr/local/share/etc-manager-linux/uninstall.sh --yes >/tmp/uninstall.log 2>&1 </dev/null ||
    { cat /tmp/uninstall.log; exit 1; }
grep '^Warning' /tmp/uninstall.log || true
[[ -z "$(inventory)" ]] || { inventory; exit 1; }
[[ ! -e "$HOME/.config/autostart/etc-manager.desktop" ]]
ok "nothing remains after the removal"
grep -qx 'color = blue' /etc/demo.conf && [[ -e /srv/site/page ]]
ok "the monitored files are kept"
DIFFERENCE="$(LC_ALL=C comm -3 <(printf '%s\n' "$PACKAGES_BEFORE") <(list_installed_packages))"
[[ -z "$DIFFERENCE" ]] || { printf 'Packages that differ:\n%s\n' "$DIFFERENCE"; exit 1; }
ok "the packages are the same as before"
