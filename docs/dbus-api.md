# D-Bus interface

| Property | Value |
| --- | --- |
| Bus | system |
| Name and interface | `io.github.thierryg.EtcManager1` |
| Object | `/io/github/thierryg/EtcManager1` |

## Method

`Execute(s request, s arguments) → (s result)`

Arguments and result are JSON. A failure is a D-Bus error with a code and a message.

| Request | Arguments | Permission |
| --- | --- | --- |
| `status` | | view |
| `log` | `filter` | view |
| `revision` | `id` | view |
| `compare` | `from`, `to` | view |
| `statistics` | `days` | view |
| `diff` | `from`, `to`, `path` | view, or view-sensitive for a protected file |
| `versions`, `patch` | `from`, `to`, `paths` | view, or view-sensitive for a protected file |
| `preview-revert`, `preview-restore` | `id`, `paths` | view, or view-sensitive for a protected file |
| `revert`, `restore` | `id`, `paths` | modify |
| `snapshot` | `note` | modify |
| `tag`, `untag` | `id`, `name` | modify |
| `add-directory` | `path`, `name` | configure |
| `remove-directory` | `deleteHistory` | configure |
| `configure` | `settings` | configure |

Every request except `status`, `add-directory` and `configure` also takes `directory`: the identifier or the path of a monitored directory. An empty `paths` means every file, and an empty `from` means before the first revision.

```bash
busctl call io.github.thierryg.EtcManager1 /io/github/thierryg/EtcManager1 \
  io.github.thierryg.EtcManager1 Execute ss log '{"directory":"etc","filter":{"limit":5}}'
```

## Signals

| Signal | Emitted when |
| --- | --- |
| `RevisionRecorded(s directory, s revision)` | A revision was created |
| `StateChanged()` | Directories, settings, tags or the monitoring state changed |

## Permissions

The polkit actions start with `io.github.thierryg.etcmanager.`

| Action | Default for the active session |
| --- | --- |
| `view` | Allowed |
| `view-sensitive` | Administrator password |
| `modify` | Administrator password |
| `configure` | Administrator password |

Remote and inactive sessions always need the password. Administrators can change these rules in `/etc/polkit-1/rules.d`. For example, to let the group `ops` revert changes:

```js
polkit.addRule(function (action, subject) {
    if (action.id === "io.github.thierryg.etcmanager.modify" && subject.isInGroup("ops"))
        return polkit.Result.YES;
});
```
