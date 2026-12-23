# AGENTS.md

Guidance for coding agents working on Trojitá, a Qt6 (Widgets) IMAP e-mail client in C++17. HTML mails are rendered by
litehtml.

## Build and test

Always build out of tree. `build/` is git-ignored.

```sh
git submodule update --init --recursive   # src/3rdparty/qlitehtml, and litehtml within
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug
cmake --build build
cd build && QT_QPA_PLATFORM=offscreen ctest --output-on-failure -j8
```

- `QT_QPA_PLATFORM=offscreen` is needed on headless machines: `test_Html_formatting` and `test_EmbeddedWebView` are GUI
  tests and abort without a display. The other tests are GUI-less.
- One test program: `ctest -R test_Imap_Idle --output-on-failure`, or run `./test_Imap_Idle` directly from the build
  directory. One test function: `./test_Imap_Idle testIdleRenewal`. List them with `-functions`.
- `TROJITA_IMAP_DEBUG=1 ./test_Imap_...` prints the IMAP traffic and task log (tests based on `LibMailboxSync` only).
- `Debug` also compiles in `ModelTest`. All build types use `-O2 -Wall`; do not introduce new warnings.

Required: Qt >= 6.4 (Core, Core5Compat, Gui, Network, Sql, Svg, SvgWidgets, Widgets). There is no Qt5 support.
Everything else is optional, and `AUTO` features are **silently disabled** when a dependency is missing, so check
CMake's feature summary. In particular, without mimetic and GpgME++ neither `src/Cryptography/GpgMe++.cpp` nor
`test_Cryptography_PGP` gets built. Pass `-DWITH_MIMETIC=ON -DWITH_GPGMEPP=ON` to turn these into hard requirements
(`-DWITH_CRYPTO_MESSAGES=ON` alone does not; it is still switched off when they are missing).

Known-good Ubuntu 26.04 package set (everything but the Akonadi plugin, whose Qt6 build has never been tested):

```
git g++ cmake ninja-build pkg-config ragel zlib1g-dev qt6-base-dev qt6-5compat-dev qt6-svg-dev qt6-tools-dev
qt6-tools-dev-tools qt6-l10n-tools qt6-wayland qt6-svg-plugins libqt6sql6-sqlite qtkeychain-qt6-dev libkf6sonnet-dev
libmimetic-dev libgpgmepp-dev libqgpgmeqt6-dev libgpgme-dev gnupg
```

`packaging/appimage.sh` turns a build tree into an AppImage; its header describes how.

## Source layout

There is a single top-level `CMakeLists.txt`. **Sources and tests are listed explicitly**, so new `.cpp`/`.ui` files must
be added there. Each directory in `src/` is mostly one static library:

| Directory | Purpose |
| --- | --- |
| `Imap/Parser` | Wire protocol: `Parser` sends commands and produces `Responses::*` objects |
| `Imap/Model` | `Model` (the core), its tree items (`MailboxTree`), proxy models, caches, `TaskFactory` |
| `Imap/Tasks` | One `ImapTask` subclass per IMAP activity |
| `Imap/Network` | `QNetworkAccessManager` serving message parts to the HTML viewer |
| `Streams` | Socket abstraction (TCP/TLS/process), compression, `FakeSocket` for tests |
| `MSA`, `qwwsmtpclient` | Message submission: SMTP, sendmail, IMAP; the latter is a bundled SMTP library |
| `Composer` | Composing, replying, quoting, `Submission` |
| `Cryptography` | `MessageModel` and `PartReplacer`s for decrypted/verified MIME parts |
| `UiUtils` | Toolkit-neutral presentation helpers, `PartWalker`/`PartVisitor` |
| `Gui` | The desktop application; `Window.cpp` is the main window, `main.cpp` the entry point |
| `3rdparty` | The qlitehtml submodule, and patches for litehtml |
| `Plugins` | Plugin interfaces and `PluginManager`; implementations in subdirectories |
| `Common`, `IPC`, `AppVersion` | Shared helpers and setting names; D-Bus single-instance support; version info |

Keep non-GUI libraries free of `Gui` dependencies.

## Architecture essentials

- **`Imap::Mailbox::Model`** is a `QAbstractItemModel` of the whole server: mailboxes, message lists, messages, MIME
  parts. Data load lazily and asynchronously: asking for `data()` or `rowCount()` may start network activity and return
  an incomplete result, with `dataChanged()` or row insertion following later. The GUI uses roles from
  `Imap/Model/ItemRoles.h`.
- The GUI sees stacks of proxy models (`MsgListModel`, `ThreadingMsgListModel`, `PrettyMsgListModel`,
  `Cryptography::MessageModel`, ...). Never cast an index's `internalPointer()` without knowing which model it belongs
  to; use `Model::realTreeItem()` to get through IMAP proxies. Keep `QPersistentModelIndex`, not `QModelIndex`, across
  event loop iterations, and check `isValid()`.
- **Tasks** do all the IMAP work. A response is offered to the connection's active tasks in order until one handles it,
  and otherwise falls back to `Model::handle*()`. An unhandled tagged response throws and kills the connection.
- `KeepMailboxOpenTask` maintains a selected mailbox and `ObtainSynchronizedMailboxTask` synchronizes it (incl. CONDSTORE
  and QRESYNC). These are the most delicate parts of the code; message sequence numbers shift on EXPUNGE, so identify
  messages by UID.
- **HTML mails:** `HtmlDocument` (no widgets, no network) parses, lays out and paints HTML via litehtml, and extracts its
  text. `EmbeddedWebView` is the widget: it fetches everything through the `QNetworkAccessManager` which it was given, and
  parses the document again when more resources arrive. There is no DOM and no JavaScript; quotes in plaintext mails are
  toggled via links with an internal scheme (`UiUtils::quoteToggleScheme()`), and the HTML is generated again.
- Server data are untrusted. Malformed input should raise an `Imap::ImapException` subclass (`Imap/Exceptions.h`), not
  trip a `Q_ASSERT`.

### Writing an ImapTask

`NoopTask` and `CreateMailboxTask` are good short templates.

1. In the constructor, get a connection from `model->m_taskFactory` (`createGetAnyConnectionTask()`, or via
   `findTaskResponsibleFor()` if a mailbox is needed) and call `conn->addDependentTask(this)`.
2. `perform()`: set `parser = conn->parser`, call `markAsActiveTask()`, then `IMAP_TASK_CHECK_ABORT_DIE;`, and only then
   send commands, storing the returned tags.
3. `handleStateHelper()`: return `false` for empty or foreign tags, `true` for your own. Finish with exactly one of
   `_completed()` or `_failed()`. Check `_dead` before sending any follow-up command; after `die()`, a task must not
   touch the parser.
4. Implement `needsMailbox()` and `taskData()`, add a `create...` method to `TaskFactory`, and a
   `friend class` line to `Model.h` if the task needs the model's private API (most do).
5. Emit signals on the model through `EMIT_LATER` (`Common/InvokeMethod.h`) to avoid re-entrancy.

### Things which must stay in sync

- **RFC 5322 parser:** edit `Rfc5322HeaderParser.cpp` or `rfc5322.rl`, never `Rfc5322HeaderParser.generated.cpp`. Builds
  without Ragel use the committed generated file, so run `./regenerate-ragel.sh` from `src/Imap/Parser` and commit both.
- **SQLite cache:** changing tables *or the serialized blobs* requires bumping the version and adding a migration step in
  `SQLCache::open()`. Do not change `streamVersion` or `accessingThresholdDate`.
- **Settings:** define keys in `Common/SettingsNames.{h,cpp}`, not as inline strings. Renaming one loses users' settings.
- **Optional features:** guard code with the `TROJITA_HAVE_*` macros from `configure.cmake.h`, and keep builds without
  the feature working.
- **Plugins:** `name()` is a persistent, untranslated identifier; `description()` is translatable. Declare plugins with
  `trojita_add_plugin()`; they must work both as static and shared ones.

- **litehtml:** never modify the submodule. `cmake/TrojitaLiteHtml.cmake` copies it to the build directory and applies
  `src/3rdparty/patches/litehtml-layout-complexity.patch`. When updating the submodule, refresh the patch and run
  `test_EmbeddedWebView` with ASan: the patch is what prevents nested tables from an exponential layout time.

### Security and privacy

- `MsgPartNetAccessManager` is the policy gate for HTML mail: remote content is blocked until the user allows it. Do not
  bypass it or add schemes to it casually.
- HTML mails are hostile. `HtmlDocument` limits nesting and the amount of layout work, and `EmbeddedWebView` falls back to
  plain text when these are exceeded. Keep the limits, and only let http(s) and mailto links out to the desktop.
- Escape message-derived text before putting it into rich-text labels or HTML.
- Never log passwords.

## Tests

QtTest-based, in `tests/{Imap,Composer,Cryptography,Misc}`. Each has `test_Foo.h` and `test_Foo.cpp` and is registered by
`trojita_test(<dir> <Foo>)` in `CMakeLists.txt`; new test functions must be declared in the header under `private slots:`.
Use `QTEST_GUILESS_MAIN` unless widgets are really needed.

Most IMAP tests inherit from `LibMailboxSync` (`tests/Utils`) and script a conversation over a fake socket, without any
network access. The general pattern:

```cpp
helperSyncBNoMessages();           // open and synchronize mailbox B
// ...trigger an action on the model here, then:
cClient(t.mk("NOOP\r\n"));         // expect exactly this from the client; mk() makes the next tag
cServer(t.last("OK done\r\n"));    // server's reply using the same tag
cEmpty();                          // nothing else was sent
justKeepTask();                    // no leftover tasks
```

Any model error fails the test unless it is announced via `ExpectSingleErrorHere`. Changes to the parser, the tasks or
synchronization should come with a test, including one for the failing/malformed case where relevant.

## Code style

There is no formatter config; match the surrounding code and don't reformat unrelated lines.

- 4 spaces, no tabs, lines up to roughly 120-130 columns. Function and class braces go on their own line, control
  statements keep theirs on the same line.
- Members are `m_camelCase` in newer code (older classes vary). Header guards, not `#pragma once`. Includes are relative
  to `src/`, e.g. `"Imap/Model/Model.h"`.
- Document with Doxygen `/** @short ... */`. New files need the GPL header used by their neighbours.
- `QT_NO_CAST_FROM_ASCII` is on for most libraries: use `QStringLiteral`, `QLatin1String` or an explicit `fromUtf8()`.
- `QT_USE_QSTRINGBUILDER` is on: **never** use `auto` for the result of a `+` on strings. This has caused a real bug in
  SMTP authentication.
- Prefer `override`, `nullptr` and pointer-to-member `connect()` in new code. APIs deprecated before Qt 6.4 are
  unavailable.
- In Qt6, `QList` and `QHash` move their items: do not keep references or iterators across an insertion or `erase()`.
  `QVariant`s only compare equal when their types match (numbers aside).
- `QDataStream`: `size()` is 64-bit now, cast it before streaming so that the on-disk formats stay the same.
- User-visible strings go through `tr()`; protocol strings, setting keys and log messages don't.

## Commits and contributing

- Patches go to [KDE's GitLab](https://invent.kde.org/pim/trojita) as merge requests, **not** GitHub pull requests. Bugs
  are tracked at [bugs.kde.org](https://bugs.kde.org/enter_bug.cgi?product=trojita).
- Keep commits small and explain the *why* in the body. Use a `BUG: <number>` line for fixes of KDE bugs.
- Do not edit `po/`: KDE's bots sync it (the `GIT_SILENT` commits). To see real history, use
  `git log --invert-grep --grep=GIT_SILENT --grep=SVN_SILENT`.

## Further reading

`Mainpage.dox` (overview), `docs/masters/architecture.tex` (design), `docs/proposed-extensions/` (IMAP drafts),
`README.localization` (dated, still mentions qmake).
