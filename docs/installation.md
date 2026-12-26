# Installation details

## What is detected

`scripts/install.sh --detect` shows the result without changing anything.

| Characteristic | Source | Use |
| --- | --- | --- |
| Distribution, version, family | `/etc/os-release` (`ID`, `ID_LIKE`) | Package manager and package names |
| Desktop and session | `XDG_*` variables, running processes | Tray icon questions and GNOME extension notice |
| Service manager | `/run/systemd/system`, `/run/openrc` | systemd or OpenRC service |
| Processor, memory | `nproc`, `/proc/meminfo` | Number of parallel jobs (1.5 GB per job) |
| C++ compiler | Compilation of a program that uses `<expected>` | Choice of the compiler, installation of a newer one |
| CMake, Qt, Ninja | Version commands | Verification before the build |
| Disk space | `df` | The build needs 300 MB in the temporary directory |

## Specific to some distributions

- **RHEL, Rocky Linux, AlmaLinux**: enables the CodeReady Builder and EPEL repositories. Version 9 uses `gcc-toolset`.
- **Ubuntu 22.04 and Debian 12**: use `g++-12` or later, next to the default compiler if necessary.
- **Gentoo**: writes the necessary USE flags in `/etc/portage/package.use/etc-manager-linux`.
- **Sources on sshfs or NFS**: root often cannot read them, so your user prepares the files and root only copies them.
- **GNOME**: displays tray icons only with the [AppIndicator extension](https://extensions.gnome.org/extension/615/appindicator-support/).

## System files

D-Bus, polkit and the service managers only read fixed directories. These files are therefore installed there, whatever the prefix:

| File | Purpose |
| --- | --- |
| `/etc/systemd/system/etc-managerd.service` or `/etc/init.d/etc-managerd` | Service |
| `/usr/share/dbus-1/system.d/io.github.thierryg.EtcManager1.conf` | Access to the bus |
| `/usr/share/dbus-1/system-services/io.github.thierryg.EtcManager1.service` | Start on demand (systemd) |
| `/usr/share/polkit-1/actions/io.github.thierryg.etcmanager.policy` | Permissions |

## Existing repository in /etc

If `/etc/.git` exists and was not created by Etc Manager, it is never modified, and the uninstaller never deletes it. The history is stored in `/var/lib/etc-manager-linux/repositories/` instead.

## Upgrade

Run `scripts/install.sh` again. The service is stopped during the copy, and the histories continue.

## Journal

The journal is `/var/lib/etc-manager-install/journal`. Each action is recorded as soon as possible, so an interrupted installation can also be undone. During the removal, paths outside of the prefix and of the list above are ignored.

Packages are removed only when no other software depends on them.

## Tested distributions

`tests/scripts/test_container.sh` runs a complete cycle as root in a container: dependencies, build, installation, identification of a process, refusal of a regular user by polkit, revert, additional directory, start of the interface and removal. The list of installed packages was identical before and after.

| Distribution | Full cycle | Meld and KDiff3 |
| --- | --- | --- |
| Debian 12 | Yes | Installed |
| Ubuntu 22.04 | Yes | Not included in the test |
| Ubuntu 24.04 | Yes | Installed |
| Linux Mint 22 | Yes | Not included in the test |
| Fedora | Yes | Installed |
| Rocky Linux 9 | Yes | Installed |
| Gentoo (OpenRC) | Yes | Not included in the test |
| RHEL, AlmaLinux | No | Same packages as Rocky Linux |

`tests/scripts/test_systemd.sh` verifies the service with a real systemd on Debian 12: start, restrictions of the unit, changes made while the service is stopped, upgrade and removal.

Containers have no desktop session, so the tray icon, the notifications and the password dialog are not covered.
