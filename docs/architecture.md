# Architecture

## Processes

| Program | Rights | Role |
| --- | --- | --- |
| `etc-managerd` | root | Monitors the directories, writes the histories, restores files |
| `etc-manager` | user | Window and tray icon |
| `etc-manager-cli` | user | Command line client |

The clients never read the histories. They send requests to the service on the system bus, and polkit decides what each user may do. See [dbus-api.md](dbus-api.md).

## Layers

| Target | Directory | Content |
| --- | --- | --- |
| `etcmgr_core` | `src/core` | Monitoring, attribution, history, restoration |
| `etcmgr_bus` | `src/client`, `src/daemon` | Client port, D-Bus adapter, polkit |
| `etcmgr_gui` | `src/gui` | Window, pages, dialogs, tray icon |
| programs | `src/daemon`, `src/app`, `src/cli` | Entry points |

The core has no graphical dependency. The interface only knows the abstract class `ManagerClient`, so the tests use the service in the same process, without a bus.

## Path of a change

1. **Detection.** `InotifyWatcher` observes each subdirectory. `DirectoryMonitor` waits for two seconds without activity, and never more than thirty.
2. **Identification.** `FanotifyAttributionSource` receives the same event with the process number. A dedicated thread immediately reads `/proc`, because the process can end at any time. The result goes to `AttributionJournal`.
3. **Scan.** `TreeScanner` lists the files that differ. Detection is only a signal: the content on the disk is always the reference. A complete verification also runs every fifteen minutes and at startup.
4. **Recording.** `Recorder` groups the files by author and creates one revision per author through `GitRepository`.
5. **Notification.** The service emits a signal, and the clients update their timeline.

inotify and fanotify are complementary. Only fanotify gives the process, and only inotify works without its kernel options, for example in some containers. Without fanotify, changes are recorded without an author.

## Storage

The history is a regular Git repository, which `git log` can read. Git is used through its low-level commands, without hooks and without the configuration of the user.

- The author is stored in the trailers of the message (`Etc-Manager-User`, `Etc-Manager-Process` and others).
- Git does not store owners or complete permissions. They are kept in `.etc-manager-metadata`, a file that exists only in the repository.
- A repository created by Etc Manager contains `etcmanager.managed = true`. A repository without this marker is never modified or deleted.

## Restoration

A restoration is a list of steps, `RestorePlan`, displayed before it is executed. For each file, the current state is saved, then the new content is written in a temporary file and renamed. If a step fails, the previous ones are undone.

The service writes as root in directories that other users may control. Every path is therefore opened with `openat2` and the options `RESOLVE_BENEATH` and `RESOLVE_NO_SYMLINKS`: a symbolic link cannot redirect a write outside of the monitored directory.

## Design patterns

| Pattern | Class | Reason |
| --- | --- | --- |
| Repository | `GitRepository` | Single access point to the history |
| Facade | `ManagerService` | One interface over monitoring, history and restoration |
| Command | `RestorePlan` | An operation can be previewed, then executed |
| Memento | `FileState` | Return to the earlier state after a failure |
| Strategy | `IAttributionSource`, `IAuthorizer` | fanotify or nothing, polkit or tests |
| Null Object | `NullAttributionSource` | Monitoring without identification |
| Adapter | `BusService`, `DbusClient` | D-Bus stays outside of the core |
| Mediator | `AppContext` | Pages share a state without knowing each other |
| Observer | Qt signals | Clients follow the service |
| Dependency Injection | `IProcessRunner` | Tests replace the external programs |

## Errors

Functions that can fail return `Result<T>`, an alias of `std::expected<T, Error>`. Exceptions are not used for expected failures. Each error has a code, a message for the user and technical details.

## Security

- The histories are readable only by root, and every file created by the service is private.
- A file that is not readable by every user, now or in an earlier revision, needs the `view-sensitive` permission.
- Programs are started with an argument list, never through a shell.
- The service rejects system directories such as `/proc`, `/dev` or `/`, and paths that contain `..`.
- Text that comes from other processes is cleaned before it is stored or displayed.
- The systemd unit removes network access and the capabilities that are not used.
- For Meld and KDiff3, copies are written in a private temporary directory, which is deleted when the tool closes.
