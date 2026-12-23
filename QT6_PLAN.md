# Port Trojitá to Qt6

**Goal:** `trojita-qt6` builds on Qt 6 only (C++17), with all tests passing and message display at least as safe as today. HTML mail is displayed by litehtml, through Qt's `qlitehtml` widget, instead of QtWebKit.

**Approach:** replace the renderer first, while still on Qt5, then switch to Qt6. `qlitehtml` builds on both, so the two risky changes land separately and the old and new builds can be compared side by side.

**Status (2026-12-23):** all steps are done, the results are on the `qt6` branch. Not tested: the Akonadi plugin, Windows and macOS builds.

## Decisions
- **HTML renderer (decided):** litehtml first. QtWebEngine is the fallback if step 2 fails.
- **Licence (decided):** `qlitehtml` is GPLv3 with a Qt exception, so the combined program becomes GPLv3. Trojitá's own files keep their licence.
- **Bundling (decided):** add `qlitehtml` as one git submodule pinned to a fixed version. It brings Qt's litehtml fork as a nested submodule.
- **CI (decided):** none for now. The repo only has KDE's GitLab config, which does not run on GitHub.
- **Qt5 support (suggested):** drop it at step 5.
- **Old charsets (suggested):** keep `QTextCodec` through Qt's Core5Compat module, so legacy mail encodings still decode.

## Steps
1. **Prepare on Qt5.** Move to C++17 and replace `QStringRef`, `QDesktopWidget`, `QVariant::Type` and similar removed APIs.
2. **Try litehtml in a throwaway prototype,** then stop and review the results with you:
   - render 20–30 real mails you choose next to today's WebKit view, including Arabic or Hebrew ones; they stay on this machine and out of git
   - expand and collapse quoted text in plain-text mail, which today relies on checkbox CSS that litehtml lacks
   - fit the widget to its content height inside the outer scroll area, including very long mails
   - re-render when images arrive late, without flicker or losing the selection
   - check speed, memory use and malformed HTML, with memory-error checking (ASan) switched on
   - **Pass:** you find the mails readable, nothing crashes, and sizing works without large changes to `qlitehtml`
3. **Replace WebKit in the message view, still on Qt5** (`EmbeddedWebView`, `SimplePartWidget`, `FindBar`, `MessageSourceWidget`, `MessageHeadersWidget`, the start page):
   - decode each HTML part to text ourselves, and wrap image parts in a small HTML page, because `qlitehtml` takes a string and not a URL
   - load images and stylesheets through `MsgPartNetAccessManager`, so it stays the single place that blocks remote content
   - answer the widget's synchronous requests from a per-message cache, fetch what is missing, then re-render
   - turn the quote toggles in `PlainTextFormatter` into links and regenerate the HTML on click
   - quote replies from the original text for plain-text mail, and from our own HTML-to-text conversion for HTML mail
   - redo link clicks, colour schemes, zoom, context menu, image saving and error pages
   - search one match at a time; "highlight all" is dropped unless you want it rebuilt
4. **Remove the last WebKit uses.** Rewrite `test_Html_formatting`, drop the WebKit includes from `test_Composer_responses`, and remove the unbuilt `src/QmlSupport` with its helper in `MsgPartNetAccessManager`.
5. **Switch CMake to Qt6.** Update the Qt, Sonnet, QtKeychain and QGpgME packages and the translation tools. Leave Akonadi off at first.
6. **Port the non-GUI libraries.** Get the parser, model, tasks, SMTP, composer and crypto building, with their tests passing.
7. **Replace the network watcher.** `QNetworkSession` is gone, so `SystemNetworkWatcher` moves to `QNetworkInformation`. If no backend is available it assumes we are online, as now.
8. **Port the GUI** to Qt6.
9. **Finish up.** Port the Akonadi plugin if its Qt6 packages are available, and update packaging and `AGENTS.md`.

## Checks
- Steps 1–4: build and run every test in the Debian 12 container (Qt 5.15) after each step.
- Steps 5–9: the same in an Ubuntu 26.04 container (Qt 6.10). Until step 8, that covers only the parts already ported.
- Add tests that remote images, stylesheets, redirects and unknown URL schemes are blocked by default, and that one message cannot load another's parts.
- Open an SQLite cache and a saved draft written by the original build, to prove the stored formats still work.
- Try the real app by hand after steps 4 and 8: plain, HTML, signed and encrypted mail, reply, search, zoom, and going offline and back.

## Known limits
- litehtml's CSS support is partial, so some mails will look wrong. An "Open in browser" action could help later, but it bypasses remote-content blocking and would need a warning.
- litehtml parses untrusted HTML inside the Trojitá process, as QtWebKit does today. WebEngine would isolate it in a separate process.

## Working method
- Work on a `qt6` branch in `lab517io/trojita-qt6`, with small commits per step. Nothing is pushed to `origin`.
