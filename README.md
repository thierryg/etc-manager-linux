# Etc Manager

Etc Manager records every change made in `/etc` and answers four questions: **what** changed, **when**, **who** did it and **with which program**. Any change can then be reverted, compared or saved as a patch. It is written in C++23 with Qt 6 and stores its history in Git.

![Timeline](docs/screenshots/timeline.png)

A small service monitors `/etc` and its subdirectories from the start of the computer. The desktop application, its tray icon and a command line client display the history and act on it.

## Install

```bash
git clone https://github.com/thierryg/etc-manager-linux.git
cd etc-manager-linux
scripts/install.sh
```

Run the script as a regular user: it calls `sudo` when needed. It performs these steps:

1. Detects the distribution, the desktop environment, the service manager, the C++ compiler, CMake and Qt.
2. Shows the missing packages, including Meld and KDiff3, and installs them after your confirmation.
3. Builds the programs in a temporary directory and installs them in `/usr/local`.
4. Creates the Git repository of `/etc` with a first snapshot.
5. Enables and starts the monitoring service with systemd or OpenRC.
6. Asks whether to start the tray icon now, and whether to start it at each login.

| Option | Effect |
| --- | --- |
| `--detect` | Show the detected system, then exit |
| `--dry-run` | Show the commands without running them |
| `--prefix DIR` | Install in another directory |
| `--no-deps` | Do not install any package |
| `--no-tools` | Skip Meld and KDiff3 |
| `--tray yes\|no`, `--autostart yes\|no` | Answer the tray questions in advance |
| `--with-tests` | Build and run the tests before installing |
| `--yes` | Accept the default answers |

### Supported distributions

| Family | Package manager | Distributions |
| --- | --- | --- |
| Debian | apt | Debian 12+, Ubuntu 22.04+, Linux Mint 21+ |
| Fedora | dnf | Fedora, RHEL, Rocky Linux, AlmaLinux 9+ |
| Gentoo | emerge | Gentoo, with OpenRC or systemd |

[docs/installation.md](docs/installation.md) gives the details of each family and lists what was tested. On another distribution, install Git, polkit, GCC 12 or later, CMake 3.22 and Qt 6.2 (Widgets, DBus and Svg), then run `scripts/install.sh --no-deps`.

### Uninstall

```bash
/usr/local/share/etc-manager-linux/uninstall.sh
```

The installer records each action in a journal. The uninstaller reads it to remove the service, the files, the login entry and the packages that were added. It also deletes the histories, after a confirmation. Use `--keep-history` to keep them. The files of `/etc` are never modified.

## Features

### Who changed what

Each revision shows the user, the program, its command line, the programs that started it, and the exact lines. The user is the person who logged in, even when the change was made through `sudo`.

![Overview](docs/screenshots/overview.png)

The overview summarizes the last 30 days. Click on a user, a program, a file or a day to open the matching part of the timeline.

### Revert and restore

- **Revert** undoes one change and keeps the later ones.
- **Restore** puts a file, or the whole directory, back to a chosen moment.

The exact effect is displayed first. The current state is recorded before the operation, so a revert can be reverted too. Permissions and owners are restored with the content.

![Preview of a revert](docs/screenshots/revert.png)

### Compare and export

Select two revisions with Ctrl to compare them. A revision, a comparison or a single file can be saved as a patch for `git apply` or `patch`, or opened in **Meld** or **KDiff3**.

![Comparison of two revisions](docs/screenshots/compare.png)

### Protected files

The content of files such as `/etc/shadow` is displayed only after the password of an administrator. Reverting a change, or modifying what is monitored, requires it too.

![Protected file](docs/screenshots/protected.png)

### Other directories

Any directory can be monitored in addition to `/etc`, for example `/usr/local/etc` or the configuration of a website. Its history is stored outside of it.

![Directories](docs/screenshots/directories.png)

### Also included

- Search and filters by user, program, file and date.
- Tags, to name a moment such as `before-upgrade`, and manual snapshots with a note.
- Changes made while the service was stopped are found when it starts.
- Notifications, light and dark themes, and a layout that adapts to narrow windows.

<details>
<summary>More screenshots</summary>

| | |
| --- | --- |
| ![Dark theme](docs/screenshots/timeline-dark.png) | ![Dark overview](docs/screenshots/overview-dark.png) |
| ![Settings](docs/screenshots/settings.png) | ![Service stopped](docs/screenshots/service-stopped.png) |
| ![Narrow timeline](docs/screenshots/timeline-narrow.png) | ![Narrow overview](docs/screenshots/overview-narrow.png) |
| ![About](docs/screenshots/about.png) | |

</details>

## Command line

```bash
etc-manager-cli log                       # Timeline
etc-manager-cli log ssh/sshd_config       # History of one file
etc-manager-cli show 93ec6bc6c9           # Author, program and files
etc-manager-cli patch 93ec6bc6c9          # Exact lines
etc-manager-cli revert 93ec6bc6c9         # Preview, then add --yes to apply
etc-manager-cli watch                     # Changes as they happen
```

`etc-manager-cli --help` lists the other commands. `--json` prints data for scripts. The exit code is 0 on success, 1 on failure and 2 for an invalid command.

## Files

| Path | Content |
| --- | --- |
| `/etc/.git` | History of `/etc`, readable only by root |
| `/var/lib/etc-manager-linux/` | Histories of the other directories |
| `/etc/etc-manager-linux/config.json` | Settings of the service |
| `/var/lib/etc-manager-install/journal` | Actions of the installer |
| `~/.config/etc-manager-linux/` | Preferences of the interface |

If `/etc/.git` already exists, for example because of etckeeper, it is not modified. The history is then stored in `/var/lib/etc-manager-linux/`.

> [!WARNING]
> The history of `/etc` contains secrets: password hashes, private keys, network passwords. Etc Manager keeps it readable only by root. Do not push it to a remote server.

## Limits

- Changes made within two seconds are recorded together, with one revision per author. This delay can be changed.
- A program that ends immediately can be identified only by its process number. The user is then unknown.
- A shell that replaces itself with another program immediately after a change can be reported under the name of that program. The user is still correct.
- A program that writes through a memory mapping or a service such as systemd is reported under the name of that service.
- Files larger than 10 MB and the patterns listed in the settings are ignored.

## Development

```bash
make            # Build
make test       # Run every test
make container  # Installation cycle in a container
make help       # List the other targets
```

- [docs/architecture.md](docs/architecture.md): structure of the code, design patterns and security.
- [docs/dbus-api.md](docs/dbus-api.md): interface of the service.
- [docs/development.md](docs/development.md): build options, tests and conventions.
- [CHANGELOG.md](CHANGELOG.md): history of the versions.

## License

[MIT](LICENSE). Copyright (c) 2026 Thierry GAYET.
