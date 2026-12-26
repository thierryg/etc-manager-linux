#!/usr/bin/env bash
# Undoes the actions of install.sh, which are recorded in a journal. The files of
# the monitored directories are never modified.
set -Eeuo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
# shellcheck source=scripts/lib/common.sh
source "$SCRIPT_DIR/lib/common.sh"

usage() {
    cat <<'TEXT'
Usage: uninstall.sh [options]

Options:
  --keep-history    Keep the histories and the configuration of the service
  --keep-packages   Keep the packages added by the installation
  --yes             Do not ask for a confirmation
  --dry-run         Show the commands without running them
  --help            Show this help
TEXT
}

readonly HISTORY_DIR="/var/lib/$APP_ID" CONFIG_DIR="/etc/$APP_ID"
KEEP_PACKAGES=0
KEEP_HISTORY=0

parse_arguments() {
    while (($#)); do
        case "$1" in
            --keep-history) KEEP_HISTORY=1 ;;
            --keep-packages) KEEP_PACKAGES=1 ;;
            --yes | -y) ASSUME_YES=1 ;;
            --dry-run) DRY_RUN=1 ;;
            --help | -h)
                usage
                exit 0 ;;
            *) die "Unknown option: $1 (see --help)" ;;
        esac
        shift
    done
}

# is_safe_path PATH PREFIX: the journal must not lead outside of the prefix. The
# system services only read fixed directories, so these files are listed here.
is_safe_path() {
    [[ "$1" != *"/../"* && "$1" != *"/.." ]] || return 1
    case "$1" in
        "$2"/* | \
            /etc/systemd/system/etc-managerd.service | \
            /etc/init.d/etc-managerd | \
            /etc/portage/package.use/etc-manager-linux | \
            /usr/share/dbus-1/system.d/io.github.thierryg.EtcManager1.conf | \
            /usr/share/dbus-1/system-services/io.github.thierryg.EtcManager1.service | \
            /usr/share/polkit-1/actions/io.github.thierryg.etcmanager.policy) return 0 ;;
        *) return 1 ;;
    esac
}

stop_program() {
    local prefix="$1" pid
    while IFS= read -r pid; do
        # Only this installation is concerned, not a development build.
        if [[ "$(readlink "/proc/$pid/exe" 2>/dev/null)" == "$prefix/bin/etc-manager"* ]]; then
            info "Stopping Etc Manager"
            run kill "$pid" || true
        fi
    done < <(pgrep -u "$(id -u)" -x etc-manager 2>/dev/null || true)
}

remove_files() {
    local prefix="$1" file directory
    info "Removing the files"
    while IFS= read -r file; do
        if ! is_safe_path "$file" "$prefix"; then
            warn "Ignoring an unexpected path: $file"
            continue
        fi
        [[ -e "$file" || -L "$file" ]] && run "${SUDO[@]}" rm -f -- "$file"
        # Only the directories named after the application are ours.
        directory="$(dirname -- "$file")"
        while [[ "$directory" == *"/$APP_ID"* ]]; do
            run "${SUDO[@]}" rmdir -- "$directory" 2>/dev/null || break
            directory="$(dirname -- "$directory")"
        done
    done < <(recorded file)
    if ! compgen -G "$prefix/share/applications/*.desktop" >/dev/null; then
        # The cache was created by the installation and nothing uses it anymore.
        run "${SUDO[@]}" rm -f -- "$prefix/share/applications/mimeinfo.cache"
    elif command -v update-desktop-database >/dev/null; then
        run "${SUDO[@]}" update-desktop-database -q "$prefix/share/applications" 2>/dev/null || true
    fi
}

remove_integration() {
    local file service
    # The settings page can create the same entry after the installation.
    file="${XDG_CONFIG_HOME:-$HOME/.config}/autostart/etc-manager.desktop"
    if [[ -e "$file" ]]; then
        info "Disabling the start at login"
        run rm -f -- "$file"
    fi
    while IFS= read -r service; do
        info "Disabling $service"
        if [[ "$INIT_RUNNING" == 1 ]]; then
            as_root systemctl disable --now "$service" || true
        else
            as_root systemctl disable "$service" || true
        fi
    done < <(recorded service)
    while IFS= read -r service; do
        info "Disabling $service at boot"
        # Other programs of the current session can use D-Bus.
        if [[ "$service" == etc-managerd && "$INIT_RUNNING" == 1 ]]; then
            as_root rc-service --ifstarted "$service" stop || true
        fi
        as_root rc-update del "$service" default || true
    done < <(recorded openrc)
}

# Must run before the removal of the packages, because it uses Git.
remove_histories() {
    if [[ "$KEEP_HISTORY" == 0 ]] &&
        ! ask "Delete the histories recorded by Etc Manager? This cannot be undone." y; then
        KEEP_HISTORY=1
    fi
    if [[ "$KEEP_HISTORY" == 1 ]]; then
        info "Keeping the histories: a new installation will continue them"
        return 0
    fi
    info "Deleting the histories and the configuration"
    if "${SUDO[@]}" test -d /etc/.git; then
        # A repository created by somebody else is never deleted.
        if is_managed_repository /etc/.git; then
            as_root rm -rf -- /etc/.git
        else
            detail "/etc/.git does not belong to Etc Manager: it is kept."
        fi
    fi
    as_root rm -rf -- "$HISTORY_DIR" "$CONFIG_DIR"
}

remove_recorded_packages() {
    local -a packages=() installed=()
    local package
    mapfile -t packages < <(recorded package)
    ((${#packages[@]})) || return 0
    if [[ "$KEEP_PACKAGES" == 1 ]]; then
        info "Keeping the ${#packages[@]} packages added by the installation"
        return 0
    fi
    mapfile -t installed < <(LC_ALL=C comm -12 <(printf '%s\n' "${packages[@]}" | LC_ALL=C sort -u) \
        <(list_installed_packages))
    ((${#installed[@]})) || return 0
    info "Packages added by the installation:"
    for package in "${installed[@]}"; do
        detail "$package"
    done
    if ask "Remove these ${#installed[@]} packages?" y; then
        remove_packages "${installed[@]}" ||
            warn "The packages were kept, because other software uses them."
    fi
}

disable_repositories() {
    local repository
    while IFS= read -r repository; do
        info "Disabling the $repository repository"
        as_root dnf config-manager --set-disabled "$repository" || true
    done < <(recorded repository)
}

remove_preferences() {
    run rm -rf -- "${XDG_CONFIG_HOME:-$HOME/.config}/$APP_ID"
}

main() {
    parse_arguments "$@"
    detect_distribution
    detect_init
    setup_privileges
    set_journal
    [[ -r "$JOURNAL" ]] || die "No installation was found (missing journal: $JOURNAL)."
    local prefix
    prefix="$(recorded prefix | tail -n 1)"
    if [[ -n "$prefix" ]]; then
        info "Removing Etc Manager from $prefix"
    else
        info "Undoing an incomplete installation"
        prefix=/nonexistent
    fi
    ask "Continue?" y || die "Cancelled."

    stop_program "$prefix"
    remove_integration
    remove_histories
    remove_recorded_packages
    disable_repositories
    remove_files "$prefix"
    remove_preferences
    if [[ "$INIT_SYSTEM" == systemd && "$INIT_RUNNING" == 1 ]]; then
        as_root systemctl daemon-reload
    fi
    reload_bus
    run "${SUDO[@]}" rm -f -- "$JOURNAL"
    run "${SUDO[@]}" rmdir -- "$STATE_DIR" 2>/dev/null || true
    info "Etc Manager was removed. The files of /etc were not modified."
}

main "$@"
exit 0
