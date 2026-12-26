# Development

## Requirements

GCC 12 or later (for `<expected>`), CMake 3.22, Qt 6.2 and Git. GoogleTest is taken from the system when it is installed, and downloaded otherwise.

`cmake/SelectCompiler.cmake` selects a more recent compiler when the default one is too old, for example `g++-12` on Ubuntu 22.04.

## CMake options

| Option | Default | Purpose |
| --- | --- | --- |
| `ETCMGR_BUILD_TESTS` | `ON` | Build the tests |
| `ETCMGR_WARNINGS_AS_ERRORS` | `OFF` | Treat the compiler warnings as errors |
| `ETCMGR_SANITIZERS` | `OFF` | AddressSanitizer and UndefinedBehaviorSanitizer |
| `ETCMGR_COVERAGE` | `OFF` | Instrument the code for `make coverage` |
| `ETCMGR_INIT` | `systemd` | Service manager: `systemd`, `openrc` or `none` |

## Tests

| Location | Scope |
| --- | --- |
| `tests/unit` | Core and service, with GoogleTest and GoogleMock |
| `tests/gui` | Windows and dialogs, on the offscreen platform |
| `tests/scripts/test_cli.sh` | Service and command line client on a private bus |
| `tests/scripts/test_scripts.sh` | Installation scripts, with a simulated system |
| `tests/scripts/test_container.sh` | Installation, use as root and removal in a container |

The first four run with `make test`. They use temporary directories: the real `/etc` is never read or modified. The identification of processes needs root, so it is skipped there and covered by the container test:

```bash
make container IMAGE=fedora:latest
```

`make screenshots` regenerates the images of the README with sample data.

## Run without installing

The service accepts a private bus and other directories, so root is not needed:

```bash
dbus-run-session bash
build/src/etc-managerd --session-bus --directory /tmp/demo/etc \
  --config /tmp/demo/config.json --state /tmp/demo/state &
build/src/etc-manager --session-bus
```

Processes are not identified in this mode.

## Supporting a distribution

Edit `scripts/lib/common.sh`: `detect_distribution` for the family, `package_list` for the names of the packages, and the functions that call the package manager. Then add the family to `tests/scripts/test_scripts.sh` and run the container test.

## Conventions

- `make format` applies `.clang-format`, and `make lint` checks the shell scripts.
- Functions that can fail return `Result<T>`.
- Comments explain a reason or a constraint, not what the code already says.
- Each corrected defect comes with a test.
