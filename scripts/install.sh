#!/usr/bin/env bash
# Installs Etc Manager: detects the system, installs the dependencies, builds
# and installs the program, creates the history of /etc, starts the monitoring
# service, then configures the tray icon. Every action is recorded in a journal
# that uninstall.sh uses to undo it.
set -Eeuo pipefail

SCRIPT_DIR="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
SOURCE_DIR="$(dirname -- "$SCRIPT_DIR")"
# shellcheck source=scripts/lib/common.sh
source "$SCRIPT_DIR/lib/common.sh"

usage() {
    cat <<'TEXT'
Usage: scripts/install.sh [options]

Options:
  --prefix DIR      Install in another directory than /usr/local
  --no-deps         Do not install any package
  --no-tools        Skip the comparison tools (meld and kdiff3)
  --tray yes|no     Start the tray icon at the end, without asking
  --autostart yes|no  Start the tray icon at login, without asking
  --with-tests      Build and run the tests before installing
  --yes             Accept the default answer to every question
  --dry-run         Show the commands without running them
  --detect          Show the detected system, then exit
  --help            Show this help
TEXT
}

PREFIX=/usr/local
WITH_DEPS=1
GROUPS_WANTED=(build runtime tools)
TRAY=ask
AUTOSTART=ask
WITH_TESTS=0
DETECT_ONLY=0
BUILD_DIR=""

parse_arguments() {
    while (($#)); do
        case "$1" in
            --prefix)
                [[ "${2:-}" == /?* && "$2" != *[[:space:]]* ]] ||
                    die "--prefix needs an absolute path without spaces."
                PREFIX="${2%/}"
                shift ;;
            --no-deps) WITH_DEPS=0 ;;
            --no-tools) GROUPS_WANTED=(build runtime) ;;
            --tray | --autostart)
                [[ "${2:-}" == yes || "${2:-}" == no ]] || die "$1 needs yes or no."
                if [[ "$1" == --tray ]]; then TRAY="$2"; else AUTOSTART="$2"; fi
                shift ;;
            --with-tests) WITH_TESTS=1 ;;
            --yes | -y) ASSUME_YES=1 ;;
            --dry-run) DRY_RUN=1 ;;
            --detect) DETECT_ONLY=1 ;;
            --help | -h)
                usage
                exit 0 ;;
            *) die "Unknown option: $1 (see --help)" ;;
        esac
        shift
    done
}

cleanup() {
    [[ -z "$BUILD_DIR" ]] || rm -rf -- "$BUILD_DIR"
}

on_error() {
    printf 'Error: the installation stopped (%s, line %s).\n' "$1" "$2" >&2
    printf 'Run scripts/uninstall.sh to undo the steps already done.\n' >&2
}

# RHEL, Rocky Linux and AlmaLinux provide Qt 6 headers in optional repositories.
enable_enterprise_repositories() {
    is_enterprise_linux || return 0
    if ! dnf -q repolist --enabled | grep -E '^(crb|codeready-builder)' >/dev/null; then
        info "Enabling the CodeReady Builder repository"
        if [[ "$DISTRO_ID" == rhel ]]; then
            as_root subscription-manager repos --enable \
                "codeready-builder-for-rhel-${DISTRO_VERSION%%.*}-$(uname -m)-rpms"
        else
            package_installed dnf-plugins-core || install_packages dnf-plugins-core
            as_root dnf config-manager --set-enabled crb
            record repository crb
        fi
    fi
    if ! package_installed epel-release; then
        info "Enabling the EPEL repository"
        if [[ "$DISTRO_ID" == rhel ]]; then
            install_packages "https://dl.fedoraproject.org/pub/epel/epel-release-latest-${DISTRO_VERSION%%.*}.noarch.rpm"
        else
            install_packages epel-release
        fi
    fi
}

# Qt needs these USE flags. The desktop profiles already enable them.
configure_portage() {
    [[ "$DISTRO_FAMILY" == gentoo ]] || return 0
    local directory=/etc/portage/package.use flags="dev-qt/qtbase dbus gui network widgets"
    [[ -e "$directory/$APP_ID" ]] && return 0
    if [[ -f "$directory" ]]; then
        warn "$directory is a file, so it was not modified. Check that it contains: $flags"
        return 0
    fi
    info "Setting USE flags in $directory/$APP_ID"
    if [[ "$DRY_RUN" == 1 ]]; then
        detail "[dry-run] $flags"
        return 0
    fi
    record file "$directory/$APP_ID"
    "${SUDO[@]}" mkdir -p "$directory"
    printf '%s\n' "$flags" | "${SUDO[@]}" tee "$directory/$APP_ID" >/dev/null
}

install_dependencies() {
    if [[ "$WITH_DEPS" == 0 ]]; then
        info "Skipping the packages (--no-deps)"
        return 0
    fi
    if [[ "$DISTRO_FAMILY" == unknown ]]; then
        warn "This distribution is not supported by the automatic installation of packages."
        detail "Install Git, polkit, a C++23 compiler, CMake 3.22 and Qt 6.2 (Widgets, DBus, Svg),"
        detail "then run this script again with --no-deps."
        exit 1
    fi

    local before after
    before="$(list_installed_packages)"
    info "Searching for packages"
    enable_enterprise_repositories
    configure_portage
    refresh_packages
    resolve_packages "${GROUPS_WANTED[@]}"
    local entry
    for entry in "${PACKAGES_UNAVAILABLE[@]}"; do
        warn "Not available in the repositories: $entry"
    done
    if ((${#PACKAGES_MISSING[@]} == 0)); then
        detail "Every available dependency is already installed."
    else
        detail "To install: ${PACKAGES_MISSING[*]}"
        ask "Install these ${#PACKAGES_MISSING[@]} packages?" y || die "Cancelled."
        install_packages "${PACKAGES_MISSING[@]}"
    fi
    if [[ "$DRY_RUN" == 0 ]]; then
        after="$(list_installed_packages)"
        local -a added
        mapfile -t added < <(LC_ALL=C comm -13 <(printf '%s\n' "$before") <(printf '%s\n' "$after"))
        record package "${added[@]}"
    fi
}

check_build_requirements() {
    detect_build_environment
    [[ "$DRY_RUN" == 1 ]] && return 0
    command -v git >/dev/null || die "Git is required."
    [[ -n "$CXX_COMPILER" ]] || die "No compiler supports C++23. GCC 12 or later is required."
    version_at_least "$CMAKE_VERSION" 3.22 ||
        die "CMake 3.22 or later is required (found: ${CMAKE_VERSION:-none})."
    version_at_least "$QT_VERSION" 6.2 ||
        die "Qt 6.2 or later is required (found: ${QT_VERSION:-none})."
    local free
    free="$(df -Pm "${TMPDIR:-/tmp}" | awk 'NR == 2 { print $4 }')"
    ((free > 300)) || die "The build needs 300 MB in ${TMPDIR:-/tmp} (available: $free MB)."
}

build_and_install() {
    info "Building with ${CXX_COMPILER:-the default compiler}, $BUILD_JOBS jobs"
    BUILD_DIR="$(mktemp -d)"
    local tests=OFF
    [[ "$WITH_TESTS" == 1 ]] && tests=ON
    run cmake -S "$SOURCE_DIR" -B "$BUILD_DIR" -G "$BUILD_GENERATOR" \
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX="$PREFIX" \
        ${CXX_COMPILER:+-DCMAKE_CXX_COMPILER="$CXX_COMPILER"} \
        -DETCMGR_BUILD_TESTS="$tests" -DETCMGR_INIT="$INIT_SYSTEM"
    run cmake --build "$BUILD_DIR" --parallel "$BUILD_JOBS"
    if [[ "$WITH_TESTS" == 1 ]]; then
        run ctest --test-dir "$BUILD_DIR" --parallel "$BUILD_JOBS" --output-on-failure
    fi

    info "Installing in $PREFIX"
    local share="$PREFIX/share/$APP_ID"
    # The sources can be on a file system that root cannot read, such as sshfs or
    # NFS. The user therefore prepares every file in the build directory, and
    # administrator rights are only used to copy from there.
    local stage="$BUILD_DIR/stage" file
    run env DESTDIR="$stage" cmake --install "$BUILD_DIR"
    run install -Dm755 "$SCRIPT_DIR/uninstall.sh" "$stage$share/uninstall.sh"
    run install -Dm644 "$SCRIPT_DIR/lib/common.sh" "$stage$share/lib/common.sh"
    if [[ "$DRY_RUN" == 1 ]]; then
        detail "[dry-run] copy the prepared files to $PREFIX"
    else
        local -a files
        mapfile -t files < <(cd "$stage" && find . -type f | sed 's/^\.//')
        # Record before copying: an interrupted copy can then be undone too.
        record prefix "$PREFIX"
        record file "${files[@]}"
        stop_service
        for file in "${files[@]}"; do
            "${SUDO[@]}" install -D -m "$(stat -c %a "$stage$file")" "$stage$file" "$file"
        done
    fi

    if command -v update-desktop-database >/dev/null; then
        run "${SUDO[@]}" update-desktop-database -q "$PREFIX/share/applications" || true
    fi
    if command -v gtk-update-icon-cache >/dev/null && [[ -e "$PREFIX/share/icons/hicolor/index.theme" ]]; then
        run "${SUDO[@]}" gtk-update-icon-cache -qtf "$PREFIX/share/icons/hicolor" || true
    fi
}

# An upgrade replaces the program while no other instance writes in the histories.
stop_service() {
    [[ "$INIT_RUNNING" == 1 ]] || return 0
    if [[ "$INIT_SYSTEM" == systemd ]] && systemctl is-active --quiet etc-managerd.service; then
        as_root systemctl stop etc-managerd.service
    elif [[ "$INIT_SYSTEM" == openrc && -e /etc/init.d/etc-managerd ]]; then
        as_root rc-service --ifstarted etc-managerd stop
    fi
}

# Creates the Git repository of /etc with a first snapshot.
create_history() {
    info "Creating the history of /etc"
    if [[ -e /etc/.git && "$DRY_RUN" == 0 ]] && ! is_managed_repository /etc/.git; then
        detail "/etc/.git already exists and does not belong to Etc Manager. It is not modified:"
        detail "the history is stored in /var/lib/$APP_ID instead."
    fi
    as_root "$PREFIX/sbin/etc-managerd" --initialize
}

start_service() {
    case "$INIT_SYSTEM" in
        systemd)
            info "Enabling the monitoring service"
            record service etc-managerd.service
            if [[ "$INIT_RUNNING" == 1 ]]; then
                as_root systemctl daemon-reload
                reload_bus
                as_root systemctl enable --now etc-managerd.service
            else
                as_root systemctl enable etc-managerd.service
            fi ;;
        openrc)
            info "Enabling the monitoring service"
            record openrc etc-managerd
            if ! rc-update show default | grep -w dbus >/dev/null; then
                as_root rc-update add dbus default
                record openrc dbus
            fi
            as_root rc-update add etc-managerd default
            if [[ "$INIT_RUNNING" == 1 ]]; then
                as_root rc-service --ifstopped dbus start
                reload_bus
                as_root rc-service etc-managerd start
            fi ;;
        *)
            warn "No service manager was found. Start $PREFIX/sbin/etc-managerd as root at boot." ;;
    esac
    [[ "$INIT_SYSTEM" == none || "$INIT_RUNNING" == 1 ]] ||
        detail "$INIT_SYSTEM is not running here: the monitoring starts at the next boot."
}

configure_tray() {
    local program="$PREFIX/bin/etc-manager"
    if [[ "$DRY_RUN" == 0 ]] && pgrep -u "$(id -u)" -x etc-manager >/dev/null 2>&1; then
        warn "An earlier version is still running. Quit it (Ctrl+Q) to use the new one."
    fi
    if [[ "$DESKTOP_NAME" == none && "$TRAY" == ask && "$AUTOSTART" == ask ]]; then
        detail "No desktop session: the tray icon can be enabled later in the settings."
        return 0
    fi
    if [[ "$DESKTOP_NAME" == GNOME ]] && command -v gnome-extensions >/dev/null &&
        ! gnome-extensions list --enabled 2>/dev/null | grep appindicator >/dev/null; then
        warn "GNOME displays tray icons only with the AppIndicator extension:"
        detail "https://extensions.gnome.org/extension/615/appindicator-support/"
    fi

    # Decide first and act afterwards, so that both questions come together.
    if [[ "$TRAY" == ask ]]; then
        if ask "Add Etc Manager to the system tray now?" y; then TRAY=yes; else TRAY=no; fi
    fi
    if [[ "$AUTOSTART" == ask ]]; then
        if ask "Start the tray icon each time you log in?" y; then AUTOSTART=yes; else AUTOSTART=no; fi
    fi
    if [[ "$AUTOSTART" == yes ]]; then
        local file="${XDG_CONFIG_HOME:-$HOME/.config}/autostart/etc-manager.desktop"
        info "Enabling the tray icon at login"
        if [[ "$DRY_RUN" == 0 ]]; then
            mkdir -p "$(dirname "$file")"
            cat >"$file" <<ENTRY
[Desktop Entry]
Type=Application
Name=Etc Manager
Comment=History of the system configuration (tray icon)
Exec="$program" --tray
Icon=etc-manager
Terminal=false
X-GNOME-Autostart-enabled=true
ENTRY
        fi
        record autostart "$file"
    fi
    if [[ "$TRAY" == yes ]]; then
        if [[ "$SESSION_TYPE" == none ]]; then
            warn "No graphical session is available, so the tray icon was not started."
        else
            info "Starting the tray icon"
            if [[ "$DRY_RUN" == 0 ]]; then
                setsid "$program" --tray >/dev/null 2>&1 </dev/null &
            fi
        fi
    fi
}

main() {
    parse_arguments "$@"
    trap cleanup EXIT
    detect_distribution
    detect_desktop
    detect_init
    detect_build_environment
    print_detection
    [[ "$DETECT_ONLY" == 1 ]] && return 0

    trap 'on_error "${BASH_SOURCE[0]##*/}" "$LINENO"' ERR
    setup_privileges
    set_journal
    install_dependencies
    check_build_requirements
    build_and_install
    create_history
    start_service
    configure_tray

    info "Etc Manager is installed"
    detail "Start it from the application menu, or run: $PREFIX/bin/etc-manager"
    detail "To remove it, run: $PREFIX/share/$APP_ID/uninstall.sh"
}

main "$@"
