# Single instance

Status: APPROVED (2026-12-09)

## What

STEP Complete runs as **one process per user**. Opening a model from the file manager (double
click, "Open with", a multi-selection, a drop on the desktop icon) or from a terminal while the
app is already running opens the model **in a new tab of the running window** and brings that
window to the front. Starting the app again with no file only brings the window to the front.

`StepComplete --new-instance [files...]` starts a separate window anyway (debugging, scripted
runs, comparing two builds).

## Why

On Windows and Linux every double click started a new process with its own window: the tabs
(docs/designs/multiple-files.md) were only reachable from File > Open and drag and drop. macOS
already behaved: LaunchServices hands documents to the running app as `QFileOpenEvent`s.

On Windows, Explorer starts one process per selected file (the verb is `"%1"`), all at once, so
opening ten files gave ten windows.

## Decisions

1. **Qt's `QLocalServer` / `QLocalSocket`** (Qt Network), not a third-party single-application
   library: no new dependency beyond a Qt module, the same code on every platform (a named pipe
   on Windows, a Unix domain socket elsewhere).
2. **One server name per user**: `StepComplete-<hash of the home folder>`, so two users on one
   machine (shared Windows hosts, multi-user Linux) each get their own window. The name is
   predictable, so another user must not be able to claim it first and receive our file paths:
   - **Linux:** the socket and its lock live in the user's private runtime folder
     (`XDG_RUNTIME_DIR`, mode 0700, via `QStandardPaths::RuntimeLocation`), not the shared `/tmp`.
     When there is no such folder (Qt refuses one the user does not own), every launch runs
     alone, as before this feature, rather than fall back to `/tmp`.
   - **macOS:** a bare name already lands in the per-user temp folder.
   - **Windows:** pipe names are machine-wide and Windows lets two servers listen on one name, so
     a launch checks that the process serving the pipe runs as the same user
     (`GetNamedPipeServerProcessId` and the process token) before it sends anything; otherwise it
     opens the files in its own window. It opens the pipe itself with `SECURITY_IDENTIFICATION`
     (Qt's own connect allows impersonation), so a server that is not ours can learn who
     connected but cannot act as that user. The lock is in the per-user `%TEMP%`.
   The running copy's server uses `QLocalServer::UserAccessOption`: other users cannot connect.
3. **Claiming is serialised by a `QLockFile`** in the temp folder. A launch first tries to hand
   over; only if nothing answers does it take the lock, look again, and listen. While another
   launch holds the lock it keeps trying to hand over every 20 ms (`QLockFile`'s own waiting backs
   off to seconds), so ten launches at once end with one running copy and nine that forward, in
   well under a second. A socket file left behind by a crashed copy (Unix) does not stop the
   claim: with `UserAccessOption`, Qt binds the socket under a temporary name and renames it over
   the path, replacing the stale file. If `listen` still fails with `AddressInUseError`, under the
   lock nothing else can be listening, so the name is removed and `listen` retried once; that
   retry is a fallback the stale-socket test does not reach.
4. **The running copy listens before it builds the window**, so a double click while it is still
   starting is not lost. Files that arrive before the window exists wait in the same queue as
   macOS file-open events (`StepApplication`).
5. **A launch that forwards exits before it creates the crash handler, the window or any OpenGL
   context**: handing over is quick and leaves no second window flashing up.
6. **Wire format**, versioned so an old and a new build that meet fail cleanly: a header line
   `STEPCOMPLETE 1`, then one line holding a JSON array of absolute paths (UTF-8). The running copy
   answers `OK`. Relative paths are resolved by the sending launch against its own working
   directory. A message over 1 MiB, or one with the wrong header, is dropped.
7. **A running copy that does not answer within 10 s** (frozen) does not lose the file: the new
   launch opens it in a window of its own, without listening. The running copy only answers once
   its event loop runs, after the window is built, so the wait covers a slow cold start. Only
   "no such server" (or, on Unix, a socket file left by a crash) counts as no running copy; a busy
   or slow one never makes a launch claim the name beside it.
8. **Bringing the window forward**: un-minimise, `raise()`, `activateWindow()`, and
   `QApplication::alert()` where the window manager refuses focus (X11 focus-stealing
   prevention). On Windows the forwarding launch calls `AllowSetForegroundWindow(ASFW_ANY)` first,
   since a background process may not take the foreground otherwise.
9. **A modal dialog in the running copy** (Preferences, a crash report) holds forwarded files back
   until it closes, so a model does not start loading behind it.
10. **No preference to turn it off**: one window is the intended behaviour; `--new-instance`
    covers the exceptions.
11. **Packaging stays as is.** The installer's `"%1"` verbs and the desktop file's `%F` work: the
    lock handles many launches at once. The AppImage must now bundle `libQt6Network` and the macOS
    DMG `QtNetwork.framework` (both used to prune them); vcpkg's `qtbase` needs its `network`
    feature.

## Code

- `src/app/SingleInstance.{h,cpp}` (`sc::app::SingleInstance`): `start(paths)` returns
  `Primary` (listening), `Forwarded` (handed over: exit) or `Alone` (could neither: run without
  listening); signal `filesReceived(QStringList)`, empty for "bring the window forward".
- `src/app/main.cpp`: the `--new-instance` option, `start()` right after parsing the command
  line, and the handler that opens forwarded files and raises the window.

## Tests

`app.single_instance` (Qt Test, no display): first start listens, second forwards; paths arrive
intact (spaces, non-ASCII) and absolute; an empty launch forwards an empty list; a stale socket
file is recovered (Unix); a server that never answers gives `Alone`; a malformed message is
dropped (wrong header, bad body, over 1 MiB, non-string entries), a message split across writes
still arrives, a wrong reply gives `Alone`, a held claim lock gives `Alone` without listening, the
Linux name is in a 0700 runtime folder; eight launches at once end with exactly one `Primary`.

Manual, per platform: double click with the app closed and open, multi-select + Enter, "Open
with", a drop on the desktop icon, a second launch while minimised, `--new-instance`.

## Out of scope

- Several windows inside the one process (a tab torn off into its own window).
- Forwarding other command-line options (`--software-gl` only applies to a new process).
