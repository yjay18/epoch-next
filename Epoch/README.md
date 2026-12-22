# Epoch Next source guide

See the [build and test instructions](../README.md#build-and-test), [maintainer checks](MAINTAINING.md) and [privacy and limits](../PRIVACY.md).

On macOS the release build produces `Build/release/bin/Ladybird.app`. The install step stages `bundle/Ladybird.app`. The [release script](release.sh) copies that bundle to `Epoch Next.app` before signing and making the disk image.

On Linux (`-DLADYBIRD_BUILD_QT=ON`), Epoch Next uses XDG directories, FreeDesktop Secret Service (`Qt6::DBus`) for secrets when available, pure-Rust PDF attachment extraction, and `Ctrl+` shortcuts while hiding macOS-only voice, Text Lens OCR, Sparkle, and Epoch Browser link features. See [the Linux port guide](LINUX.md) for the complete platform inventory, build flags, `.AppImage`/`.tar.gz` packaging (`release-linux.sh`), and manual CI workflow.

Epoch Next's Rust core owns storage, policy, planning, search, data analysis and audio processing. Native C++ connects these features to Ladybird, paints Qt controls and handles view lifetimes. Objective-C++ connects to macOS services. Ladybird renders the bundled HTML, styles, interaction scripts and WebGL artwork. There is no Electron, Node or separate Epoch Next service in the shipped app.

Start with **Cmd+K** for actions, `/guide` for the live command list and `/tour` for a short practice session using sample pages.

- `Identity.cmake`: name, data folder and app identifier, in one place. Defines the release feed, its verification key and the Epoch Next report server.
- `Resources.cmake`: Epoch Next's packaged pages, scripts, WebGL2 home designs (`themes/`), local fonts, and `bangs.LICENSE`.
- `Core/`: the Rust crate `epoch_core` (atomic storage service in `storage.rs` with owner-only permissions, fsync, `.bad` quarantine and rolling backups; settings store in `epoch-settings.json` including `home`, Notes store in `notes.rs` under profile `docs/` and image container filtering in `notes_image.rs`, address-bar resolver in `bar.rs` with embedded `bangs.json` and `bangs.LICENSE`, quiet-launch gate, home URL helpers, message dispatcher and Rust-to-page event emitter) and `LibEpoch`.
- `Epoch.cpp`: the C++ door into `Core/`, generic `epoch:call`/`epoch:reply` message dispatcher, and open-page `epoch:event` broadcaster.
- `EpochPage.cpp` registers Epoch Next’s application pages. Settings and Notes use the native dispatcher and event broadcaster. The guide and tour use separate read-only handlers. This file also syncs Home with the new-tab setting, opens the Notes Markdown export picker and trims menus for minimal start.
- `BrandColors.h`, `FrameTheme.h`, `FrameTheme.cpp`: Epoch Next's dark/light frame palettes, default orange accent, compact bar metrics, bundled font loader (`Geist`, `Geist Mono`, `Doto`), active-tab accent painter, and appended Qt chrome stylesheets.
- `FrameIcons.h`, `FrameIcons.cpp`: the Aperture E toolbar mark on a light plate.
- `Pages/`: Epoch Next's pages and styles (`ladybird.css`, `epoch-bridge.js` generic `window.epoch` RPC/event adapter over `ladybird.sendMessage`, `epoch.html`, `epoch-settings.html`, `newtab.html` scene dispatcher defaulting bare `about:newtab` to Nebula with `about:newtab?design=road` for the road and `about:newtab?design=<id>` for other designs, `road.css`, `road.js`, `cars/`, `themes/`, and local `fonts/`, `welcome.html`, `welcome.css`, `welcome.js`).
- `Tests/TestEpochBar.cpp`: an offscreen Qt test of address-bar bangs, site keywords, slash commands, and first-row suggestions.
- `Tests/TestEpochBridge.cpp`: a windowless test of `epoch-bridge.js`, `Epoch::dispatch_page_message`, unknown-method error replies, Rust-pushed event broadcast/unsubscribe across multiple open Epoch Next pages, and atomic storage persistence with rolling backups across a fresh store.
- `Tests/TestEpochFrame.cpp`: an offscreen Qt regression test (and dark/light screenshot generator) for Epoch Next's frame palette, accent, bundled fonts, compact bar geometry, and branding.
- `Pages/notes.html`, `notes-bridge.js`, `notes-theme.css`, `notes-panel.css`, `docs*`, `motion.*` and `chat-markdown.*`: the Notes workspace, reached via `/notes`, and the compact side Notes panel (`?panel=1`, toggled via `/notes panel`, the Notes toolbar button or **Cmd+Shift+J**), with the scoped bridge, owner edit locks (`docs:lock`), native clipboard copy, pins, tags, wiki links, backlinks, Trash, templates, find and replace, focus mode, Markdown export (including drawing-only note image bundles) and pasted or dropped images. When Chat creates, edits or moves a note (`doc_create`, `doc_update`, `doc_move`, `doc_read`, `doc_list`), non-matching owner notes ask for inline approval, active editor locks are refused and every AI change carries Keep/Undo controls backed by Note revisions. `NotesDock.cpp` docks the side panel beside the current tab (at least 480 px page width, coexisting with Chat when wide enough, hidden in private windows, Focus and Presentation).
- `Pages/draw.html`, `draw-bridge.js`, `draw-core.js`, `draw-kits.js`, `draw.js`, `draw.css` and `panel-presets.js` provide the shared canvas at `about:draw`, reached with `/draw`. It includes built-in sticker and template kits, rich formatted text (headings, lists, tick boxes, inline styles and links), element links, Mermaid flowchart export and Chat drawing actions. `Core/src/drawings.rs` stores scenes, the library and Draw UI preferences under profile `docs/drawings/`. Drawings share Notes' image store, file picker and change events. The Qt page adapter writes text and PNG to the clipboard.
- `Tests/TestEpochDraw.cpp` exercises the canvas and file export in the windowless harness. Set `EPOCH_DRAW_SCREENSHOT_DIR` to capture the test states.
- `Tests/TestEpochNotes.cpp`: windowless autosave, conflict recovery, reload, change events, organisation controls, Markdown export and image paste, with optional dark/light screenshots.
- `Tests/TestEpochPage.cpp`: a windowless test of `about:epoch`.
- `Tests/TestEpochSettingsPage.cpp`: a windowless test of `about:epoch-settings` writing `epoch-settings.json` and previewing and repeating an Electron import.
- `Tests/TestHomeDesigns.cpp`: a windowless test of bare `about:newtab` (Nebula default) and `about:newtab?design=<id>` mounting designs without loading road code, home URL classification, and releasing the WebGL2 renderer when hidden.
- `Tests/TestNewTabPage.cpp`: a windowless test of `about:newtab?design=road`.
- `Icons/make-icon.py`, `Icons/app-browser.png`: run `python3 Epoch/Icons/make-icon.py` with Pillow to regenerate the macOS 26 layers, flat icon set, regular and private icons and 48×48 favicon.

## Native tools

Press **⌘K** on Mac or **Ctrl+K** elsewhere, click the four shapes beside the address bar or use `/tools`. Type words from the name, description or slash command and choose a category. Arrow keys move the selection, Return opens it and Escape closes the palette. Searches stay local. A command with an argument, such as `/volume 45` or `/do When does the tide turn?`, keeps its argument for that invocation.

Star up to six tools with the button or **⌘D** inside the palette. With the palette open, **⌘1** through **⌘6** launch those favorites in order. Private windows ignore favorites. The current tab, split and Chat state are checked at launch. `Core/src/bar/tools.rs` shares the address bar registry and stores only favorite command names in `favorite-tools.json`. `ToolPalette.cpp` uses Qt directly and needs no renderer or web page.

The address bar also accepts `/new`, `/new window`, `/incognito`, `/close`, `/reload`, `/tasks`, `/find`, `/location`, `/copy link`, `/zoom in`, `/zoom out`, `/zoom reset` and `/import`. Closing through a command leaves pinned tabs alone.

## Field guide and quick tour

Open `/guide` or `/help` for the illustrated field guide. Both commands keep the current page open and reuse the guide tab. Press **/** to search by task, command, alias or keyboard shortcut. Try “free memory”, “vinyl” or “Cmd K”. Seven walkthroughs cover Spaces, comparing articles, charts, music, Reader, Chat and favorites.

`Core/src/bar/tools/guide.rs` builds the reference from the compiled command inventory, without reading history or stored favorites. The guide shows Chat setup instructions even when Chat is off. Private windows see a filtered command list. Only approved local pages get direct links. `TestEpochPage` checks the version handshake, local search, paging, private scope, narrow layout and live color changes. Every documented command spelling is tested against the resolver.

Welcome offers **Take the tour** beside the usual **Start browsing** action. Reopen the guide with `/tour` or from Epoch Next settings. It runs command matching, Reader extraction, highlight anchoring and local passage ranking against a bundled example adapted from Epoch Browser's window garden. The guide has one stateless Rust call and no profile data, tab access, provider calls or persistent progress. A private window can try the samples but has no setup links. Opening Chat from the last chapter leaves the existing opt-in and approval controls in place.

`TestEpochTour` follows both first-run choices in WebContent, tries a real text selection and an empty comparison result, and checks private mode and narrow layouts.

## Looks

Open `/looks` or choose Looks in Epoch Next settings. Classic, Instrument, Smoked, Ink and Phosphor use the original Epoch Browser token files. Preview light, dark or the browser setting, choose an accent and a tint, then apply to the frame and regular Epoch Next pages. Use browser default restores Ladybird's appearance settings. Undo reverses the last saved change in this session. Private frames keep their violet chrome, increased contrast takes precedence and an explicit Reader paper choice stays independent.

Choose **Time** to switch on a local schedule. The first two entries turn on light at 07:00 and dark at 19:00. Each of up to eight times can follow the selected look or use a separate look. Preview any row with its window button, then choose **Show now** to check the current rule. Apply saves the whole schedule together. Removing an imported look returns its entries to the selected look.

`Core/src/looks/schedule.rs` chooses the most recent local time even across midnight. A single native timer wakes at the next change or intervening clock offset transition. It is inactive with a fixed look or a single rule. The Mac app also checks on wake and on clock or timezone changes. `TestEpochSchedule` crosses a real minute boundary in two windowless Qt windows, checks the compositor colors and verifies both original page processes stay loaded.

Rust validates six-digit sRGB tokens, checks foreground contrast against tinted surfaces, derives both palettes and atomically saves the profile collection. Up to 24 local looks can import colors from a pasted `tokens.json` of at most 32 KiB. Only named color fields and the light/dark mode maps are read. There is no plugin execution, font loading or CSS injection. `LooksBridge` checks user activation and Rust checks the collection revision on every mutation. Qt caches the resulting colors for painting. Website styles stay independent.

`TestEpochLooks` drives preview, activation denial, import, persistence, undo, removal and the narrow layout. `TestEpochWindow` checks applied Qt colors, control geometry and restoration. On the fixed offscreen Mac test layout, `EPOCH_LOOK_CLICK_TEST=1` exercises genuine clicks on the page, and `EPOCH_LOOK_PAGE_TEST=1` records the other pages under Ink with `EPOCH_SCREENSHOT_DIR`.

## Home gallery and performance

Open `/start` to browse the 17 Dotted designs and Road. Kinetic has five shapes. **Still** renders the selected scene without the launch or idle animation. Existing tabs retain their scene and motion preference. The gallery loads static previews only while open. To recapture them set `EPOCH_SCREENSHOT_DIR` to an empty scratch directory and run `EPOCH_HOME_PREVIEWS=1 ctest --test-dir Build/release -V -R '^TestHomeDesigns$'`. The fixture draws the packaged scenes in one 416 × 234 Ladybird viewport.

**Shuffle** deals a fresh Dotted design for each new tab. Home and new windows reuse the last pick for 30 minutes. Rust keeps separate regular and private bags in memory, draws every design once before repeating, and never saves the sequence. A fresh launch starts a new cycle. `Home.cpp` resolves the choice before a renderer loads, keeping `about:newtab` free of a privileged bridge. The importer recognizes City, pinned Kinetic shapes and unpinned Shuffle. It leaves custom external new-tab URLs alone. `TestEpochHome` exercises real tabs and the location bar in isolated Qt windows.

The shared theme host paces transitions at a 15 ms minimum interval and sleeps 42 ms between ambient draws. Input and the clock's minute pulse wake it immediately. Hidden tabs dispose of the canvas and cancel both the ambient and minute timers. Reduced motion draws on demand. The Road design also sleeps while parked. These limits matter in particular when Ladybird supplies animation callbacks without display synchronization.

Run `EPOCH_HOME_BENCH=1 ctest --test-dir Build/release -V -R '^TestHomeDesigns$'` with a disposable headless profile for the opt-in Nebula benchmark. It counts actual instanced WebGL submissions over two idle samples and a hidden sample, checks reactivation and reports Ladybird's WebContent process statistics. These figures exclude the compositor, GPU service and UI, and do not estimate total laptop power.

## Inspect a page

- `/eyedropper` freezes the current web view. Move the pointer or use the arrow keys to inspect a pixel. Hold Shift with an arrow to move ten pixels. Space or Shift-click chooses a reference for a contrast check. Tab cycles HEX, RGB and HSL. Click or press Return to copy the value.
- `/ruler` measures a rectangle. Drag in either direction, or use Space to set a corner and the arrows to move the other corner. The panel shows CSS pixels and backing pixels separately. Return copies the CSS dimensions. Escape closes either tool without writing the clipboard.
- `/screenshot` opens Ladybird’s own selector for a region, the visible area or the full page.
- Right-click a letter and choose **Identify font**. Ladybird looks up the glyph in the loaded font cascade. Epoch Next copies the font shorthand and displays the family, size, weight, line height and color. Choose **Copy style** to include letter spacing and text color. A font used for another character on the same line can differ.
- On the Mac, use `/ocr` or `/text lens` to read part of a page. Right-clicking an image and choosing **Read text from image** selects its visible rectangle. Drag to adjust the area and press Return. Click a box in the review to select its text. Amber boxes indicate lower confidence. Edit before choosing **Copy text** or **Save to Notes**. Escape cancels. Recognition can misread punctuation, numbers and complex layouts.
- The text lens gives macOS Vision only the selected pixels, up to four megapixels. Rust sorts the recognized lines and maps them to text positions. The image stays in memory. An explicit save creates a plain quotation with the site host in the title. Font identification and the lens are unavailable in private windows, on sensitive pages and during camera or microphone use.
- `Inspector.cpp` uses one compositor frame. It reads no other window and creates no file. The frame is released on dismissal, resize, a tab change or navigation. `Core/src/inspect.rs` receives just the selected colors or coordinates, reuses the Looks contrast calculation and accounts for device scale and browser zoom.

### Live tiles

Use `/tile` on a regular web page, drag a rectangle and press Return. Space sets a corner for keyboard selection. The tile follows the selected **area of the viewport**, including changes when you scroll. Its controls pause updates or return to the source tab. Running the command again raises that tab’s existing tile. You can have eight tiles. Navigation, closing the source, resizing it or changing its scale can close a tile.

The normal source page stays active while the tile is visible. Pausing or minimizing releases the image and the frame subscription. No extra page load, screen recording, site script, clipboard access or saved image is involved. At pin time the browser excludes private tabs, pages using a camera or microphone, sensitive addresses and visible password or payment fields in the main document. A tile is a live image of the region. It can show content that appears later, including a different part of a page after you scroll.

Rust turns the selection into a bounded rectangle and caps refreshes at ten per second and roughly four million pixels per second. The minimum size is 40 × 30 CSS pixels. A crop can contain up to 4,194,304 device pixels. Only a new frame can schedule a read after the initial sample. A tile with a pending read coalesces additional changes. The compositor checks dimensions and reads that rectangle directly into a shareable bitmap for the native window.

`TestEpochTile` drives the inspector and floating window against a local chart. It checks edge pixels, frame size changes, invalid rectangles, source requests, idle readbacks, background animation, pause, minimize and source changes.

### Picture in Picture

Use `/pip` in a regular web tab. Pick a visible video from the native menu to float it above other windows. Choose **Return to tab** to put it back. The picker lists up to 24 eligible top-level videos, with the current floating video first, followed by playing videos and then larger paused videos. It ignores embedded frames, disabled players and tabs using the camera or microphone.

`Core/src/video.rs` issues short-lived choices for a single document and consumes the menu on selection. The Hub checks the view, address, document and visibility again. `VideoElements.cpp` links into LibWeb to use the same video policy, user gesture and player as Ladybird's media controls. It checks the element and its media source again before requesting a window. No media address goes to the menu. Closing the menu leaves every video in place.

### Print and save PDF

Use **Cmd+P**, `/print` or `/pdf` on a regular web page, an open Reader article, a note or a drawing. Choose A4 or US Letter, portrait or landscape, and optional headers and page numbers. Step through the sheets or choose **Fit width** for a closer look. **Print** opens the macOS print panel. **Save as PDF** asks for a filename. Closing the preview writes nothing.

- **Article text** uses the visible main document. Text stays selectable. The header shows the source host and leaves out the address path and query. Reader can include or hide saved highlights.
- **Full page image** uses the current page’s screen layout. It can include loaded form values and frames visible on the page. It does not apply a site’s print stylesheet. The renderer refuses visible password and payment fields in the main document and images larger than 24 megapixels. Check the preview before saving or sharing.
- **Notes** uses the current editor contents, including unsaved edits. Headings, lists, quotes, code, emphasis and supported local images are preserved. Remote images are omitted. Use Markdown export when you need the original source.
- **Draw** prints the canvas on one sheet. For selected shapes, use **Export** and choose **PDF** and **Selection**. Set the paper, background and scale before opening the preview.

`Core/src/paper` prepares the text and image plans, balances lines and headings across sheets, looks for low-ink cuts in page images and saves PDFs atomically. Qt uses the same shaped lines and page plan for the preview and the PDF. The full-page renderer uses Ladybird’s own screenshot path in memory. A new navigation or a different active tab cancels the preview. Limits include 200 pages and 64 MiB per file. Private tabs and presentation mode are excluded.

`TestEpochPaper` checks the native preview, file picker and saved pages using PDFKit, with synthetic sites in a temporary profile. It does not print on a device. `TestEpochDraw` checks whole-document and selected-shape output.

## Presentation mode

Start `/present` in a regular window before you share it. The window shows just the checked page, its site and presentation controls. It hides the tab strip, address, bookmarks, second split pane, Chat dock and Notes dock. **Pause** covers the entire page area. Moving to a different tab or navigating puts the cover back. **Show page** requests a fresh check. **End** restores the browser controls and layout. The mode is local to that window and ends when the window closes.

Rust binds a five-second reveal ticket to the current view, process and address and screens sensitive addresses and titles. The renderer checks visible password and payment fields in the top-level document. The browser also watches for sensitive input focus. The cover stays in place on an unsuccessful check and on internal pages. These checks cannot identify all private content, especially content added later or inside frames. Pause before opening personal material.

This is a manual display mode. It does not start, detect or stop screen sharing. Share the specific window in your conferencing app. Other windows, dialogs and operating system notices remain independent. While any window is presenting, the browser holds up to 20 new site notifications for this instance. Rust keeps their IDs, handles replacement and cancellation, and releases the remaining notifications after the last presentation. Their native content stays in memory. An oversized notice or a full queue reports a failed delivery.

`TestEpochPresentation` checks the cover, stale replies, sensitive input focus, switching tabs, private access, existing Chat attachments, split restoration and shutdown. Its notification checks use a recording backend without delivering OS notices.

## Reading and research

Type `/` in the address bar to see available commands. For instance, type `/rea` and use the arrow keys to choose Reader mode, Reading list or Save to reading list. Commands are matched locally in Rust and bypass search suggestions and adaptive history. Unrecognized paths keep Ladybird's usual handling.

In a regular window, select words on a page and right-click. **Highlight** marks that passage on future visits. **Copy Link to Highlight** uses Ladybird's native text-fragment link, including the selected words. **Save highlight in Reader** keeps an annotation with the offline copy. These actions have separate lifetimes.

- Right-click a marked passage for **Remove highlight**. **Clear page highlights** removes every mark at the current address. Clearing history also clears the corresponding page marks. Offline Reader annotations remain in the library.
- The Rust matcher runs in WebContent. It uses the rendered top-level text, normalizes whitespace and compares a full SHA-256 digest plus short context fingerprints on each side. Tied matches stay unpainted. The profile stores fingerprints, IDs and times in `page-highlights.json` without rolling backups. These hashes are not encryption. A person with the file could test a guess. Import converts eligible Epoch Browser marks to the same format.
- Unmarked addresses bypass the renderer. The native paint hook passes only verified text slots and UTF-16 offsets to Ladybird's text-fragment painter. It leaves the DOM, site highlight registry, Find and active selection alone. No script is injected. Only saved addresses can receive one delayed retry. The limits are 1,000 characters per passage, 32 passages per page, 5,000 per profile and 512 KiB of rendered text. Private windows, editable fields, sensitive documents, and frames are excluded.

Use `/reader` on a regular web page for a temporary, text-only reading view. Save with `/reading save` or the page menu. `/reading list` and `/highlights` open the profile library. Select text in Reader to keep a passage. Use the note button to save the article to Notes, or the menu to collect just its highlights.

- `Article.h` reads the main document in WebContent, skips forms, editable subtrees, shadow trees and frames, and bounds the traversal. `BrowserTools.cpp` ties the capture to the initiating view and its URL. Only regular HTTP(S) pages without embedded credentials qualify. A URL navigation alone never triggers capture.
- `Core/src/reading.rs` chooses the main article, normalizes text, anchors quotes, searches the library and writes to Notes. A preview is held in memory (last 12). The first save or highlight persists the copy. Up to 200 articles, 256 KiB apiece and 10 MiB overall. Per-article atomic files in `reading/` avoid a full library rewrite. Scroll position and typography use separate small files. The Electron importer reads `reading-list.json` and skips existing URLs.
- The dedicated Reader bridge accepts a narrow set of methods and denies private access. Web content is displayed as inert text. `TestEpochReading` covers the renderer adapter and WebUI separately, including private denial, cross-page calls, selection, theme, search, a narrow viewport and saving highlights to Notes. Set `EPOCH_SCREENSHOT_DIR` to an existing directory to collect captures.

On macOS, `/read aloud` speaks the current page in Reader. Use `/listen` or **Listen to unread** for an oldest-first queue of the unread copies saved when you start. The headphones button reads a single article. The player follows each passage, supports stepping, pause, speed and skip, and stops when the Reader document closes. Resuming or changing speed restarts the current short passage. Only a queued article played all the way through is marked read.

- `Core/src/reading/listen.rs` owns the queue and one in-memory session per profile. It splits one article at a time, tracks UTF-16 ranges, and checks the owner and completion token before advancing. An explicit browser command issues a single-use ticket valid for 20 seconds. Restoring an old tab or typing a URL cannot start playback.
- `SpeechBridge.cpp` accepts player controls and forwards one passage at a time to the macOS system voice in `Speech.mm`. It never accepts source text or completion events from a page. The synth is allocated on first use. Tests render PCM to memory and use a fake output for WebUI control and teardown checks.

### Page outline

On a web page in a regular tab, use `/outline` to jump between visible headings. The native menu shows the current section and **Where you stopped** if you have moved away from a saved position. Epoch Next remembers the vertical offset locally when switching tabs or starting a navigation from the browser. The last 1,000 marks live only in memory and disappear when you remove history.

- `HeadingReader.h` reads up to 60 visible H1–H3 elements in the top-level document. It skips forms, editable regions and hidden descendants. Choosing a heading rechecks its document ID, address, node ID and text before scrolling. No site script is injected.
- Position reports contain the offset and viewport metadata without headings or a DOM walk. `Core/src/outline.rs` chooses the section, label, indentation and resume target. The Hub and UI reject private views and changed addresses. `TestEpochReading` exercises a replaced heading and document. `TestEpochWindow` exercises the menu, tab switch and resume through the Hub.

## Recall

Type `/recall` and a search term, or open **Recall** in Epoch Next tools. Try `/recall where did I read about kelp?`. The terms stay in the local address bar and the native search window. Use the arrow keys and Return, or select a source to narrow results.

- Search the current window's tab titles and site names, recent history, Notes, saved reading, Draw text, Spaces and enabled Chat transcripts. Opening search builds a temporary index of existing content. Closing it releases the index. Search does not open sleeping tabs, fetch pages, query a provider or require an API key.
- Results cover up to 512 tabs and 1,500 recent visits. The local file scan has budgets of 48 MiB read and 12 MiB of text. Very large libraries may have partial results. The Rust worker ranks whole words with BM25 and highlights matching text. A tab, visit and archive entry with the same address share one result unless filtered. Activating a tab rechecks its address and window.
- **Page archive** is optional and off by default. On a persistent macOS profile, enable it explicitly and unlock it with Keychain after each restart. After 20 seconds of uninterrupted foreground reading, the browser checks a regular HTTP(S) page's address and title, asks for the bounded article, and checks tab, process, address and policy again. It skips recognized sensitive pages, private windows and active camera and microphone tabs. Other personal text can still be saved.
- The archive stores up to 16,000 bytes of article text per page, 2,000 pages or 32 MiB total. The default retention is 90 days. Set 30, 90 or 365 days and exclude domains including their subdomains. Expired and excluded entries are pruned on unlock and as the archive is used. **Pause** stops new saves after applying changes. **Lock now** drops the decrypted archive. Filter by archived pages to forget a result. **Erase archive** deletes saved page records separately from clearing browsing history.
- `Core/src/recall/` owns ranking, capture policy, disk access, retention and authenticated encryption. A device-local Keychain item holds a random 256-bit secret. Each page and the settings use XChaCha20-Poly1305 with a fresh nonce and authenticated profile and record identifiers. Filenames are opaque. The encrypted archive is separate from original Notes, history, reading and other local files, which keep their existing storage formats.
- `TestEpochWindow` uses temporary data and a synthetic archive key. Set `EPOCH_RECALL_DWELL=1` for the real 20-second foreground path under Qt offscreen. `EPOCH_RECALL_BENCH=1 cargo test --release -p epoch_core query_cost_on_a_full_archive -- --nocapture` measures ranking and excerpts over 2,000 synthetic pages in memory.

## Dashboards

Open `/dash`, `/work`, `/personal` or `/studio`. Use **Edit layout** to name a board, switch the landscape and reorder or hide widgets. Tasks, quick links and a focus timer belong to that board. Hiding a widget keeps its contents. Recent Notes, unread articles and saved Spaces reflect the current profile. A quick note goes into the same library as `/notes`. The Road design's parked view links to live boards and libraries without acquiring a profile bridge.

Type `/dash new Reading desk` to choose a scene and widgets before saving. `/reading-desk` and `/dash Reading desk` return to that board. Personal shortcuts appear in the address bar and in **Edit layout**. A board called Chat gets `/chat-2` so it can't take over `/chat`. The three built-in shortcuts keep their original names. Suggestions stay in regular windows and a proposed name travels in memory behind a one-use ticket for up to a minute.

The curved arrow beside **Edit layout** restores an earlier name, scene and widget order. Each board remembers up to ten layout changes across restarts. Undo keeps current task edits, quick links, readings and timer state. If another board has taken the old name, choose a different name for that board first.

- `Core/src/dashboard.rs` validates the catalog and its links, detects stale edits by revision and atomically saves up to twelve boards. A running timer stores its deadline. It needs no worker thread, open tab or system notification. The visible timer redraws once per second.
- `DashboardBridge.cpp` denies private windows and requires a fresh native activation for changes. It forwards library invalidations without their data. Widgets fetch bounded summaries only when visible.
- `TestEpochDashboard` uses Ladybird to exercise the editor, timer, task list, quick notes, library changes, unsafe links, narrow windows and an edit conflict.

### Browser widgets

Use **Edit layout** to add **Other tabs**, **Recently visited**, **Bookmarks**, **Downloads** and **Chat usage**. Other tabs shows this window's web pages, including sleeping ones. Selecting a row wakes just that tab. A bookmark or visit opens in an existing matching tab when possible. Downloads shows filenames and progress. Select a transfer to open Ladybird's download manager. Chat usage shows today's UTC request count, the last seven days and estimated costs from your saved rates. A reservation is separate from completed spending. Unpriced requests are counted.

The board stores the widget order alone. The Rust projection selects up to eight rows from a bounded snapshot of each active source. The UI receives display labels and short-lived process-local keys. Activating a row checks the current browser data again before choosing a destination. Private downloads, file paths, raw tab IDs and destination URLs stay out of the page. Local dates avoid polling to update relative times. Hidden boards clear the lists and refresh on return.

`TestEpochBrowserCards` opens real tabs and deferred tabs in a disposable profile. It uses Ladybird's history and bookmark stores and injected download status events. It checks row clicks, invalidation after edits, tab reordering, private windows and network requests. `TestEpochDashboard` also covers hidden boards, window focus recovery and spending estimates.

### Habits and focus history

Use `/focus` for the running timer or the Work timer. The sliders beside any board's timer open that board's settings. Choose 5 to 240 minutes and **Save** for later or **Start focus** now. One timer runs per profile. An optional list of site names covers matching regular tabs and subdomains in every window of that profile. A covered tab keeps its address, form and scroll position. The site can still load, play audio and communicate with its server. **Allow 5 minutes** uncovers that site across the profile until the earlier of the break deadline or session end.

Site pauses, holding notifications and hiding Chat panels are opt-in. The browser holds at most 20 site notifications using the same queue as presentation mode. They resume after both finish. **Review tabs to put to sleep** always opens the usual selection dialog. Pausing the timer suspends these effects, and resuming it clears earlier site allowances. There is no background polling. Rust records the session and grants and Qt schedules one wake-up at the next deadline.

Use **Edit layout** to add Habits. Track up to eight habits per board and check off any of the past seven local calendar dates. Select a habit name for twelve weeks of check-ins, current and best streaks and a four-week count. Today's unmarked box keeps yesterday's streak alive until midnight. Each habit remembers up to 400 days.

The Focus sessions row fills in when a timer completes. You can also open **Focus history** directly from the timer. Closing Epoch Next or hiding the dashboard leaves a running timer on its original deadline. Rust counts completed sessions by their end date, including during shutdown. Resetting a partly finished timer records whole minutes separately. Pausing and resuming adds no extra session. The dashboard reads the current result without writing until the next timer action.

### World clocks and countdowns

Use **Edit layout** to add either card. World clocks keeps local time first and lets you pin five more cities. **Compare times** previews a date and time across those cities. **Find shared half-hour** looks ahead eight days for the next 30 minutes entirely inside 09:00–17:00 on a weekday for everyone. Choose **Count down** to turn a future time into a named countdown. Each board keeps up to six. Removing a city or changing your computer’s time zone leaves the saved instant unchanged.

Rust uses the system time-zone database. Skipped times are rejected, and a repeated hour offers a choice between occurrences. All clocks and countdowns on a visible board share a minute-boundary update. The hidden page stops its timer. Set `EPOCH_CLOCK_BOUNDARY=1` when running `TestEpochDashboard` directly for a 61-second visible interval, a 61-second hidden interval and a return check.

### Watch a page value

On a regular web page, use `/watch East Pier`. Point at a reading or use Tab to move among choices. Click or press Enter, then check the source, exact text, label, dashboard and interval before saving. Esc cancels. Selecting a replacement on the same board and page starts a fresh history and resets the alert. **History and alerts** on the dashboard lets you pause, change the interval, remove the watch or pick a rule. The default flags changes. Numeric thresholds fire when a reading crosses the threshold. Text rules can flag a word appearing or disappearing. Alerts stay on the board until acknowledged.

Automatic checks run in the current profile while a regular window is open. They read one already loaded tab at that exact address. They never reload it, wake sleeping tabs, fetch the address or send readings to a provider. The default interval is 30 minutes. Choose 5, 15, 30, 60, 360 or 1,440 minutes, or check manually. A closed or ambiguous source, changed unit, sensitive field or missing target leaves the last good reading in place. To repair a watch, reopen the page and use `/watch` again. The profile stores the source address, label, rule, hashed element hints and up to 48 changed values with times in ordinary dashboard storage. Limits are six watches per board and sixteen per profile.

`Watch/Elements.cpp` and `Extractor/src/watch.rs` run inside WebContent. The picker receives rectangles and short-lived choices. Only a selected reading and its locator cross back to the browser. The browser checks that choice again on confirmation. Rust in `Core/src/dashboard/watch` validates units, schedules a single check at a time, rejects stale responses and computes the change, graph and alert. `TestEpochWatch` exercises the native picker, a value split across several elements, manual updates, stale review, ambiguous sources and private denial. Set `EPOCH_WATCH_TIMER_TEST=1` when running the window test directly with `EPOCH_WATCH_TEST=1` for the five-minute clock check.

### Capture inbox

`/capture` saves the current title and link without extracting the page. Select text on a web page and choose **Save selection to inbox** to keep a passage with its source. Use `/inbox` to search across boards, write a thought, add a task to the current board or copy a capture into Notes. `/new doc` opens a blank note. To see the latest four items on a dashboard, add **Inbox** in **Edit layout**.

`Core/src/dashboard/inbox.rs` limits the inbox to 50 items, 12,000 UTF-16 code units per capture and 1 MiB per profile. It rejects duplicate content, sensitive addresses and stale delete requests. It replaces the local JSON file atomically without a backup. A single removal can be undone for two minutes or until the next change, whichever comes first. The inbox uses the same ordinary profile storage as dashboards. Private windows have no access. Only the native menu and location bar can supply a page title and address for a selection. Text entered in the dashboard is plain text or a checked standalone web link.

Dashboard switches use a fragment so a page opened by a board link can retain the current board without reloading. The native switcher distinguishes an open inbox from its underlying dashboard.

## Files and Lab

Open `/files` in a regular window. Try **Coastal trips** or import a copy of a CSV, TSV or JSON file. Use `/lab line sum Trips by Month` to prepare a calculation and choose the table after the page opens. The request travels on a one-use ticket for up to a minute. It stays out of the address and history. You can also pick the calculation, column and grouping directly.

- Sort a table by clicking a heading. Click again to reverse the sort, then once more to return to file order. Open a row to see complete cells. Filtering changes both the table and the calculation.
- Lab supports count, sum, average, median, minimum and maximum. Missing numbers are skipped and counted. Numeric columns require consistent units. Bars show the twelve highest groups. Lines follow the first twelve groups in file order. The total covers every matching group. The optional prefix `line` selects a line chart.
- Choose **Pin to dashboard** to save a calculation. The chart and its source share one atomic record. If the file loses a column or changes units, the last matching result stays visible with a warning. A dashboard receives the summary and a link, without raw rows or the filter expression. Open the link to edit the calculation. The file menu lists its pins.
- Files supports plain text, Markdown, logs, JSON, delimited tables and local PNG, JPEG, GIF and WebP images. Import copies the file and strips image metadata. Export writes a separate copy to the location you choose. File names and folders are labels inside the profile. Stale edits offer **Save copy**. Moving a file to Trash also hides its charts. Permanent deletion requires the file name.

`Core/src/lab/` runs bounded calculations in one Rust worker per active profile. It starts on demand, sends at most forty rows per page and releases the parsed table after 45 seconds idle. The workspace holds 128 files or 32 MiB including Trash, up to 2 MiB per file. A table may contain 50,000 rows, 64 columns and 250,000 cells. JSON tables use an array of objects. Data stays local. Files does not run shell commands, Python or JavaScript jobs, evaluate formulas or send data to a model.

`LabBridge.cpp` accepts a fixed set of actions in the regular Files document. A fresh activation authorizes each change. Only `Files.cpp` supplies file chooser paths. `TestEpochFilePicker` measures a 50,000-row import through Qt and the compositor, verifies the export and pins a chart. `TestEpochFiles` and `TestEpochDashboard` check conflicts, literal cell text, responsive layouts and live updates. Set `EPOCH_LAB_BENCH=1` when running the Rust test `query_cost_on_a_full_table` for worker timings.

## First launch after the rename

On macOS, `UI/Qt/main.cpp` calls `Port.mm` before the Hub starts. When `EpochNext` is absent, it stages the `DotNext` tree from Application Support and the corresponding Preferences tree for bookmarks and settings. It checks each profile’s startup lock and Hub PID, skips links and runtime files, and uses file clones when available. It copies missing Keychain accounts, then publishes Preferences and finally the data folder. The original stays untouched. Temporary and custom paths skip this step. `TestEpochPort` uses temporary roots and an in-memory Keychain.

The field guide and settings use `about:epoch` and `about:epoch-settings`. Old bookmarks for `about:dot` and `about:dot-settings` still load the same sources. Keep the authenticated record context and the saved layout hash stable across renames.

## Profiles

Select the initials in the toolbar or type `/profiles`. Use `/profile new Field Lab` to name and color a profile before creating it. `/profile Field Lab` opens that identity. A partial name filters the list. Each profile gets a separate Ladybird process group, sign-ins, site storage, history, bookmarks, Notes, dashboards, Chat settings and provider key slots. Spaces within it share those sign-ins. Switching back to a running profile brings its regular window forward. A profile switch passes only `--profile` and an opaque identifier to the same executable.

**At startup** defaults to the original profile. Pick a specific identity or **Last used profile** to change what an ordinary launch opens. Explicit profile arguments, external links, private launches, temporary windows, WebDriver and headless tests bypass the preference. The switcher is unavailable in private windows, disposable profiles and custom profile directories. **Edit** changes the name and color without moving files. **Hide profile** is reversible from **Hidden**. The original and current profiles stay visible. Hiding keeps windows open and leaves the data in place.

`Core/src/profiles.rs` stores a bounded directory of names, colors, identifiers and startup choices in `EpochNext/epoch-profiles.json` alongside the Profiles folder. It holds a nonblocking file lock across each checked write and rejects stale edits, symlinks, malformed registries and path-like identifiers. The first regular profile needs no registry write. Up to 32 entries can be stored, including hidden profiles. Native controls in `Profiles/` never route profile details through a renderer. The browser does not enumerate, migrate or delete profile folders.

## Temporary windows

Use `/temporary` in a regular window to open a separate private session. Its private tabs can share site data with one another. Each invocation starts a fresh instance of the same native browser with its own temporary profile. This keeps it separate even from private windows that are already open. The browser does not pass along the source address or any profile or debugging flags.

Close all windows in this instance to end the session and remove its temporary profile. Downloads you saved stay on disk. A crash or force quit can interrupt cleanup. The browser only labels the start page as isolated when the native launch options and the private view agree.

`TestEpochTemporary` keeps an ordinary private session open while starting and closing two fresh instances with the same arguments. It checks cookies and local storage across windows and sessions, the initial address bar focus, the last-window shutdown and temporary directory removal. The launcher itself is substituted by the test controller so no visible window opens.

## Saving passwords

When you sign in on an HTTPS or loopback site in a regular window, Epoch Next offers **Save password**, **Not now**, and **Never for this site**, or **Update password** when an existing login for that exact origin and username changes. Submissions in private or temporary windows, presentations, Ghost and agent-controlled tabs, subframes, and internal schemes (`about:`, `file:`, `data:`) are never captured, and saved passwords live in an XChaCha20-Poly1305 vault written through `storage::Store` under a random 256-bit key in the macOS Keychain item `"Epoch Next Safe Storage"`. Press ⌘\ or run `/fill` to choose from both Epoch Next and linked Epoch Browser logins for the exact origin through the same guarded `login:` fill path. Open `/passwords` (`about:passwords`) to search entries, delete logins or excluded sites, and temporarily reveal a password after macOS device-owner authentication (`LocalAuthentication`); `PasswordsBridge` requires user activation, re-masks revealed secrets after a short timeout, and keeps page scripts, Chat, Ghost tabs, and agent mode blocked from reading saved passwords. `Core/src/passwords.rs`, `TestEpochPasswords`, and `TestEpochPasswordsWindow` cover encryption, policy, prompt interactions, filling, and the management page using offscreen fixture seams instead of the Keychain or system auth dialog.

## Epoch Browser logins and hand-off

The link is off by default. Turn on **Fill logins saved in Epoch Browser** in Epoch Next settings, then press ⌘\ or type `/fill` (or `/login`) on a sign-in page. A menu lists the usernames saved for that exact origin and the pick fills the username and password fields of the top-level page. No passwords are imported. The selected page can read the filled values. `Core/src/companion.rs` reads Epoch Browser's `vault.bin` live and read-only with the key macOS releases for "Epoch Browser Safe Storage", re-checks the profile lock on every read and forgets the key when the switch goes off.

A password leaves the Rust core only in the fill for the page it was asked for. The Hub binds it to that document and refuses private windows, Ghost task views, frames and non-http(s) pages. Pages never reach the `link:` methods; only Epoch Next settings can, and turning the switch on needs a click. The two settings keys are written natively and left out of the page snapshot.

`epoch_core` unit tests cover decryption, row rules, origin matching, locks, refresh and the off switch. `TestEpochLogins` fills synthetic pages in an offscreen window and checks the refusals. `TestEpochSettingsPage` covers the settings section with a wrong and a right secret. All three use a synthetic vault through `EPOCH_IMPORT_FROM` and `EPOCH_LINK_SECRET` and never reach the Keychain.

Type `/electron` to continue the current page in Epoch Browser, or right-click a link for **Open link in Epoch Browser**. `Handoff.mm` asks macOS for the app by its bundle ID and passes only the address. The item is hidden when Epoch Browser is not installed, and private windows and addresses with embedded credentials stay here.

## Tabs and Spaces

**Shift-click** a web link or choose **Peek at link** from its context menu. Use Back and Forward inside the preview. Press **Escape** to dismiss it or **Cmd+Return** to open the live page as a tab. Moving the view keeps its form, scroll position and history. The preview shares the current window's browsing session and closes when its source tab changes.

To keep your open tabs when moving from Epoch Browser, quit the original browser and choose **Import** in Epoch Next settings. Select the profile and turn on the option to save open web tabs as Spaces. That option starts off. The preview shows counts only. Import saves a copy of each eligible window layout and never navigates to those addresses. Open a Space when you want to resume it.

- `Core/src/spaces/electron.rs` reads the saved session and Space names on the import worker. It keeps pins, active tabs, group colors, folds and split ratios when their members survive filtering. Private, temporary, non-web and recognized sensitive pages stay out. It separates large sets into parts of up to 128 tabs, keeping split pairs together. The import summary reports skipped tabs and storage limits.
- Importing the same saved layout twice preserves the first copy and any edits made here. A changed layout becomes another Space. The original profile stays untouched. This option transfers links and layout, never cookies, open forms or signed-in sessions.

With vertical tabs, the address sits above the tab list. Collapse the sidebar to return it to the toolbar. Press **Cmd+T** (Ctrl+T outside macOS) or click **+** to open the floating address bar. Press Return to open an address or search in a new tab. Type part of a tab's title or address and use the arrow keys and Return, or click it, to switch without opening a new tab. Escape dismisses the picker. With horizontal tabs, New tab opens Home immediately.

Tap **Control+Tab** to switch between the two most recently used tabs. Hold Control to see the list. Tab and Shift+Tab move in either direction. Release Control to choose, or press Escape to cancel. After three seconds without a key press the highlighted tab opens. The list belongs to one window and uses only the existing titles and icons. Passing over sleeping tabs makes no network requests. **Cmd+Shift+C** copies the current web link on Mac. **Cmd+Shift+I** and **F12** still open the developer tools.

The layers button beside the tabs opens the Space switcher. It puts the current Space first, followed by open Spaces and saved ones. A filled dot marks an open window. Click the Space name to return to Home. On narrow windows, use **Go to Home** in the menu. `/home` returns to the most recently used Home tab. `/dash` reuses the most recent dashboard in this window. Commands for a particular board reuse its tab and preserve edits on other boards. The switcher stays out of private windows.

Use the **+** beside the Spaces heading or `/space new Field notes` to create a blank Space. Review the name and color and press Return to save. A blank Space opens on Home without copying the current window’s tabs. To add pages, use **Edit** and **Use this window**. From the Space’s own window, `/space rename Research` opens the same editor with the new name filled in. Use the plural `/spaces New York` for names beginning with “New” or “Rename”.

Changing the name or color keeps the window connected. Replacing the saved layout or deleting the Space leaves that window’s tabs open and independent. If the browser restores the session, it recognizes the saved Space by its current revision. The session record contains no copy of the Space’s name or page list. A command passes an opaque, single-use ticket to the editor. It expires after one minute and never contains a typed name.

Type `/tabs harbour` to search titles, sites and group names in this window. Use `/tabs #4` to go straight to the fourth tab, including a tab in a folded group. `/split ferry` pairs a single match or lets you choose. Sleeping tabs stay asleep until selected. In a regular window, `/space coast` switches to a saved Space with that name. Partial names open the picker. `/history ferry` and `/bookmarks ferry` search this profile on this device. These commands also work from **Cmd+K**. The search terms stay out of navigation addresses and remote suggestions.

Open the browser menu and choose **Epoch Next tools**, or type `/spaces`. **Save this window** previews the regular web tabs in the same window, including unloaded tabs. Choose the tabs to keep, the starting page, a name and a color. **Open space** creates a window in this profile. Only the starting page and its visible split partner need WebContent views. Opening the same revision again switches to its live window. Editing or deleting a space leaves all windows alone.

Use **Split with** in the tab menu to choose a partner or `/split` to pair with a recent free web tab. Click a pane or its site address to focus it, or use `/other`. Drag the divider to adjust the ratio, double-click it to center, and use `/swap` or `/unsplit` to rearrange. The split temporarily collapses in a narrow window and during page fullscreen. The tabs remain independent in the strip. Saving a Space preserves pairs and their widths if both tabs qualify. With **Restore previous session** enabled, the browser also restores splits and groups on a normal restart.

Spaces are explicit snapshots. To refresh one, open it in the appropriate window, choose **Edit**, then **Use this window** and **Replace tabs**. Saved spaces share the profile’s cookies and history. They contain addresses, titles, pin state, the starting index and split layouts. Private windows, non-web pages, embedded credentials and recognized sign-in tokens are excluded. Review addresses before saving. `/collect` sends the current window’s distinct web links to a new note without loading a single background page. The links do not include page excerpts.

- `Core/src/spaces.rs` validates and deduplicates entries, orders pinned tabs, checks revisions before editing, and atomically saves up to 32 spaces of 128 tabs each in `spaces.json`. The catalog is bounded to 2 MiB. Previews last up to ten minutes in memory and expire when the page closes. The page can select indices in the native preview. It cannot provide destinations to open or save.
- `SpacesBridge.cpp` scopes actions to the Spaces document and consumes native user activation. `Spaces.cpp` checks the owning WebUI view with the Hub before reading tab titles or addresses. `TestEpochWindow` checks the owner across tabs and windows, restored order, pin state, deferred view creation and request counts. `TestEpochSpaces` covers the page and bridge.
- `Core/src/split.rs` chooses eligible partners, resolves pair changes, and computes widths. `SplitView.cpp` attaches to the existing tab stack. Pane headers identify origins, the native toolbar follows focus and permission prompts belong to the current tab.
- `/tabs`, `/next tab`, `/previous tab`, `/new tab`, `/pin`, `/unpin`, `/mute`, `/unmute`, `/duplicate`, `/reopen`, `/bookmark` and `/sidebar` use the browser’s native tab and window actions.

### Tab groups and memory

Use **Cmd+click** to pick tabs alongside the current tab. **Shift+click** picks a range from the current tab. A split comes along as a pair. **Esc** or an ordinary click clears the selection. Drag the selected tabs together within the pinned or regular section, or onto another regular window. This also works in the vertical sidebar.

Right-click a picked tab to group the set, save unbookmarked pages in one folder, adjust mute or pin state, move the set or close unpinned tabs. A sleeping tab can be muted before its first load. Private windows keep their selections local and omit grouping, bookmarking and window transfers. Moving the active tab leaves the closest available loaded tab in the source window when possible.

- `Core/src/split/selection.rs` computes membership, survivor choice, drag order and destination layout from indices and flags. `Selection/` checks the native tab identities and current addresses before acting. `TestEpochTabSelection` exercises both strip orientations, deferred pages, split moves, stale actions, prompt cancellation and private controls.

`/close others` and `/close right` preview a checkable list without waking background tabs. Rust keeps pinned tabs and the current split, treats other complete splits as single choices and excludes pairs crossing the boundary. The native dialog checks the tab identities, addresses and plan again. In a regular window, choosing **Stay** in an unsaved-changes prompt or failing to save the closed set keeps the entire selection open.

**Cmd+Shift+T** or `/reopen` brings the whole selection back in one step. The set takes one place in Recently Closed, even for more than 25 tabs. Untouched Home pages and blanks stay out of the list. Epoch Next inserts the returning tabs around surviving neighbors, keeps any newer pins and restores groups and splits. It loads the first returning page and its visible split partner. Reopening an entire saved window also leaves its background tabs asleep. A newer single close comes back before the earlier set. Private tabs follow the usual private window behavior.

- `Core/src/layout/batch.rs` computes the insertion order using 64-bit session keys. The saved layout holds only tab keys, positions, group labels and colors, fold state and split relationships. Ladybird owns the single copy of each URL and its history. `ClosedTabsStore.cpp` uses the session database transaction for both the closed tabs and their layout. Clearing the closed history also removes the layout.
- `TestEpochClosedTabs` exercises both answers to a live page prompt, interrupted writes in both directions, retry, duplicate addresses and interleaved tab placement. `TestEpochRestart` closes 30 sleeping tabs, reopens them in the next process and verifies the recovered state on a third launch. The session-store suite tests both memory and disk and blocks per-tab updates during a whole-window reopen.

`/move window` moves the live tab or both split panes into a new regular window without reloading. `/ungroup` dissolves the current tab's group.

`/site`, `/translate`, `/open file`, `/fullscreen`, `/screenshot page` and `/devtools` use the corresponding Ladybird menus or actions. Developer tools remain off until enabled in the menu. `/block` toggles per-site content blocking in a regular window and reloads the page. If blocking is off globally it opens the blocking settings. `/start` goes to the Home picker in Epoch Next settings.

`TestEpochTabActions` uses real renderers in a disposable, offscreen test browser. It checks stale decisions, keeping a selected tab, a reverse-order split move, render process view IDs, requests, site toggles and private-window exclusions.

Use `/group` or the tab’s **Tab group** menu to name and color a group. Click its badge to fold it or use `/expand groups`. `/organize` gathers ungrouped tabs by site and leaves existing groups and pins alone. Spaces save the groups, their order, colors and folded state. Tabs that are playing audio or using a microphone or camera keep their indicators visible.

Use `/sleep` to review background tabs, or `/duplicates` to select extra copies of the same address. Query strings and fragments matter. Deselect any tabs you want to keep loaded. Sleeping keeps each tab in place and reloads it when you return. In-page state can be lost when a page reloads.

- `Core/src/groups.rs` computes membership, order and fold state. `TabGroups.cpp` applies it to the native strip and `TabRows.h` maps visible rows back to real tabs in both orientations. Groups belong to a regular window. Both saved Spaces and restored windows keep their names, colors and folded state.
- `Core/src/sleep.rs` chooses a loaded keeper for each set of duplicates. `TabSleep.cpp` excludes the focused tab and both sides of splits, and rechecks the approved views and addresses. `TabSleepHub.cpp` uses Ladybird’s inactivity rules to protect pinned tabs, edits the engine detected, active or recent media, capture and other busy pages. The Hub checks eligibility again when saving history. There is no Epoch Next background timer.

### Performance

Use `/performance` or `/limiter` in a regular window. The two gauges show the footprint of this browser instance and CPU usage, where 100% is one CPU core. The five categories cover page renderers, the browser, graphics, network and media. Process totals include private windows. Loaded and sleeping counts cover regular tabs. The panel collects a sample every two seconds while visible and discards its short history on close.

**Sleep inactive tabs** uses Ladybird's own idle setting. The separate **Soft memory target** starts off. Enabling it checks memory every 30 seconds. When the total stays over target and a background tab stays eligible for a full minute, Epoch Next can put one tab to sleep. It prefers an unshared renderer with a large footprint and makes at most one attempt per minute. A missing reading, gap or presentation interrupts the decision. There is no guaranteed ceiling.

- `Core/src/performance/` works on resource totals, view IDs and recent activity. It receives no titles or addresses. `performance.json` holds just the chosen target and a revision. The memory check stops with the last regular window.
- `Performance/Monitor.cpp` uses the browser's process snapshots and checks tab eligibility again in the Hub just before sleeping. Active pages, pins, splits, edited forms and private tabs stay out. A sleeping tab will reload on return and can lose in-page state.
- `TestEpochPerformance` checks the native readings, defaults, stale changes, private mode, review and disabled timers. Run the windowless test binary directly with `EPOCH_PERFORMANCE_TEST=1 EPOCH_PERFORMANCE_TIMED=1` for the longer test. It adds a synthetic memory reading to real process and tab data, then checks the result in the browser.

### Snooze a tab

Choose **Snooze tab** from a tab’s menu or type `/snooze`. Pick three hours from now, this evening at 19:00 (offered before 17:00), tomorrow at 09:00, next Monday at 09:00 or a custom local time. `/snoozed` lets you open a tab early, change its time or remove the reminder.

The browser saves the link, title, time and Space identifier in the regular profile. It closes the tab only after the save succeeds and any leave-page prompt is approved. Snoozing the last tab leaves local Home open. When a tab is due, it returns to its Space if that window is open, otherwise to a regular window. Selecting the returned tab loads it. If the browser was closed, the next launch checks overdue reminders. A matching tab in the destination window serves as the return.

The queue holds up to 500 reminders or 1 MiB. A single native timer waits for the next due reminder. Private, pinned and split tabs stay out of the queue, as do pages with unsaved form edits, sensitive inputs, active media or a form submission that would have to be replayed. A deferred link can be snoozed without waking it.

### Session restore

Ladybird's own session store decides which windows and tabs return. `Core/src/layout.rs` remaps stable session tab IDs to the current strip, including duplicates. A moved or missing tab cannot steal the split of another tab at its former position. The layout stores group names, colors, fold state, paired tab IDs and widths. It contains no copy of addresses, page bodies or tab titles.

- `SessionLayout.cpp` coalesces changes over 240 ms and flushes before a window closes. `StoredLayouts.cpp` uses the existing Sessions database and deletes records with their windows. A pins-only exit clears all layouts. Private windows never create a layout.
- On launch, only the active tab and a visible split partner load in each restored window. Background pins keep their places and wait for activation. Reopening a closed window restores its layout. Reopening an individual tab does not reconstruct a group. Saved Spaces remain independent snapshots.
- `TestEpochWindow` checks the final edit on immediate close and reopens four tabs with identical addresses. The Qt SessionStore suite covers write failure, cleanup, pins and recovery. `TestEpochRestart` uses a throwaway profile and counts loopback requests across three fresh offscreen processes, including waking a pin on the second restart.

### Tab trail

Use `/trail` or hold or right-click Back and choose **Show Tab Trail**. Going back and following a different link leaves the earlier branch available. Filter by title, site or path. The orange line leads to the current page. Open a row on the live history path to traverse to it, retaining Forward. A row outside the live history path reopens as a fresh web navigation.

- `Core/src/trail.rs` tracks visits by Ladybird's Navigation API keys and sanitized addresses, coalescing reloads and fragments. The normal session reports supply the visits without polling. Selecting an entry checks a fresh history snapshot before using a step.
- Each regular tab can hold up to 300 stops, with up to 4,096 stops in 256 tabs per profile. No trail file is written. Closing a tab drops its trail. Removing history, even a single entry, clears all of these temporary diagrams. Private windows, submitted forms with POST resources, local files, credentialed URLs and recognized token links are excluded.
- `Tests/TrailChecks.h` follows a real two-step Back, creates a new branch, tests filtering and Forward, then reopens the other branch at the same history step.

## Compare tabs

You can also select two to four loaded web tabs in the strip and choose **Compare** from the selection menu. The picker opens with those tabs checked. The offer lasts 15 seconds and belongs to that one Compare tab. Nothing reads the pages until you press **Compare** in the picker.

`/compare` opens a local comparison in a separate tab. **Choose tabs** lists eligible, loaded pages from this window. Pick two to four, optionally enter search words, then compare. You can refine the search without loading the pages again. Open a source to follow its text fragment where supported. Hash routes keep their original fragments. Save the selected quotations and linked citations to Notes, or choose **Review in Chat** if Chat is enabled. That opens a draft. The one-message provider and model approval still applies. Only the checked passages and their site names enter the attachment.

- `Compare.cpp` uses the WebUI owner, view IDs, titles and addresses to verify the selection before and after each read. Captures are sequential with a six-second per-tab timeout. Moving away cancels an unfinished comparison. A late reply cannot advance another read.
- `Core/src/compare.rs` checks the same address and private-field rules as Chat. It keeps at most four in-memory workspaces, with up to 128 KiB per page. Closing, clearing or ten minutes of inactivity expires a comparison. No text goes to disk until you save or send it.
- `Core/src/compare/passages.rs` ranks direct quotes for coverage of distinct words, returns at most four passages per page and marks matching words at UTF-16 offsets. This is a word search. Absence of a match does not establish that the source lacks the information.
- `TestEpochCompare` covers the page, interrupted reads, consent boundaries and handoff using fixture tabs. `TestEpochWindow` checks the native view selection and renderer capture with two loaded pages and 46 deferred neighbours.

## Research

Type `/do` or `/rehearse` followed by a question, or open **Research** in the Epoch Next tools menu. Both commands start with an editable plan. Select loaded tabs from this window, add public HTTPS links, and review the exact addresses and order before running it. The question stays out of the address and suggestions. No account is needed.

Epoch Next reads one source at a time, with a check-in after four steps. It can read up to eight sources, with a twelve-attempt ceiling including interruptions. Pause, resume or stop to keep the passages found so far. The receipt lists skipped sources. Following a reference requires a new review. The evidence is verbatim text ranked locally, with matching words marked and unmatched samples labeled separately. The source link includes a text fragment where possible.

Choose **Save routine** in the receipt of a successful, uninterrupted run. Open `/routines` or `/schedules` to review it again. Choose reminder days and a local time, pause reminders or skip a due check. The due count appears in Research and the Epoch Next tools menu. A reminder never starts a read. Each open-tab step needs a single eligible tab at the saved address in the current window. Web links are listed separately for approval. Editing the plan creates an independent brief.

`Core/src/research/routines.rs` saves up to 32 tested plans in `routines.json` in the local profile. The name, question, source addresses, source kinds, reminder and check history are plain data. Only SHA-256 fingerprints of the displayed passages are retained for comparison. The report shows whether those passages changed since the last successful run. Other changes on the page may go unnoticed. Skips, interruptions, deleted plans and stale revisions cannot replace a prior result. The calendar follows local wall time, moves spring gaps forward and counts a repeated autumn hour once.

- `Core/src/research.rs` holds the plan, per-document authority, expiring draft, revocable step tickets and brief in memory. An idle session expires after 15 minutes. A draft can be opened once within a minute. `ResearchBridge.cpp` accepts a limited set of actions, checks activation, and keeps native view IDs, tickets and the Chat attachment token off the page.
- `Research.cpp` binds open-tab reads to the active regular window and rechecks the exact view, address and title. Only the research variant of `Article.h` collects visible link targets. Reading list and ordinary Chat captures omit those targets.
- `ResearchRequest.cpp` and `ResearchHub.cpp` request an approved HTTPS document through Ladybird’s RequestServer. The site sees the request. The browser sends no credentials or referrer, follows no redirects and caps HTML at 1 MiB. `Extractor/` uses Ladybird’s Rust HTML tokenizer inside the owning sandboxed WebContent process. It never navigates the document or runs its scripts. The static reader supports UTF-8 HTML. For dynamic sites, open the page and select that tab.
- Explicit **Save to Notes** stores only selected quotes and citations. **Review in Chat** creates an unsent draft when Chat is enabled. Its one-message approval still applies. No source text is automatically sent to a provider. Research is unavailable in private windows.

## Ghost tabs

Open `/ghosts` in a regular window. For a head start, type `/ghost https://example.org/ opening hours`, or use `/do ghost` with a topic. Add up to eight public HTTPS pages, including the current page if eligible. Choose **Review steps** to check the destinations. A task creates its own muted Ladybird view when you first approve a step. No provider or account is required.

The page is live. Sites see visits and may run scripts, load other resources and redirect. The session starts without your sign-ins and is separate from other tasks and private windows. The page can use its own temporary cookies and storage until you end the task. Avoid signing in or entering sensitive information.

- **Actions** offers visible headings, links, collapsed details and empty search fields from the main document. The next review shows what will happen. A search site can receive text as soon as Epoch Next types it. The controller never submits a form. For a link, Epoch Next verifies the live destination and navigates to it directly. It pauses if the document changes or the read encounters sensitive fields.
- **Take control** or `/take over` gives you the same page. **Hand back for review** offers a fresh read. `/pause` cancels outstanding steps. The site itself may keep updating. **Hide** keeps the task accessible through the little ghost in the toolbar. Presentation mode hides the desk and pauses live steps.
- **Findings** groups passages and unmatched samples by page. **Save note** keeps the passages with their source links. **Review in Chat** creates an unsent draft when Chat is enabled. **Activity** shows completed steps. **End task** or closing the window discards temporary state. Saved notes and separately approved Chat drafts remain.

`Core/src/ghost.rs` limits each approval to four steps and each task to 24 attempted steps. Approvals expire in two minutes. An idle task closes after 15 minutes. A profile can have four concurrent tasks, one per window. The Rust controller accepts opaque choices from a bounded snapshot. It issues a single typed instruction and validates the issuing view, step ticket and result. Pages and providers have no interface to issue commands. `Ghost/Driver.cpp` and `Ghost/Desk.cpp` handle Qt presentation and cancellation. `Ghost/Elements.cpp` resolves the selected control again in WebContent (and also serves Chat’s `/do` agent mode in-process over hidden Ghost views with no socket). `TestEpochGhost` exercises isolation, changed links, user takeover and the full desk with real loopback documents.

### Outside tools

On macOS, with Chat enabled, open `/agents` or `/mcp` in a regular window with an empty Ghost desk. Opening the panel does not start a server. Select **Create one-time connection** to invite one local MCP client. Set the client to use stdio and copy the command into the client you trust. It uses the system program `/usr/bin/nc`, the argument `-U` and the generated Unix socket path. The browser never launches an agent or edits client configuration.

The client name is self-reported. Any process running as you could try to connect first. Only accept a request you expected. A client may send anything you explicitly share to a remote service. **Disconnect** cuts access and keeps the page for you. Taking control, turning Chat off, starting a presentation, closing the desk or changing profiles also ends access. Reconnecting requires a new invitation.

| Tool | Available scope |
| --- | --- |
| `ghost_open`, `ghost_navigate` | One isolated page per connection. Review every public HTTPS destination. Completion reports an opaque ID and status. |
| `ghost_list` | Only this connection’s ID. No browser tabs, history, saved routines or other tasks. |
| `ghost_read` | The most recent approved snapshot’s excerpts, address, title and up to 32 control labels. **Share once** sends only the text in the preview. |
| `ghost_click`, `ghost_type` | Propose a supported, uniquely named control from the latest shared snapshot. Epoch Next verifies the actual element again. A new read is required after each action. |
| `ghost_close`, `request_takeover` | Ask you to discard the page or take control. The client cannot access a page after you take over. |

`Core/src/ghost/agent/` implements the [MCP handshake](https://modelcontextprotocol.io/specification/2025-11-25/basic/lifecycle), [tool messages](https://modelcontextprotocol.io/specification/2025-11-25/server/tools) and bounded line-delimited JSON-RPC. An owner-only socket accepts one same-user client and unlinks the path immediately. The connection expires after 15 minutes. A proposal expires after 90 seconds. There is no TCP port, saved token, login tool, raw screenshot tool or arbitrary script execution. `Ghost/Link.cpp` uses Qt descriptor notifications and single-shot deadlines. The client cannot supply page IDs, review tokens, permissions or commands to the renderer. `TestEpochLocalTool` uses a local fixture client and ephemeral pages.

## Tab audio

- Open `/player` or `/now playing` for the floating player. A playing tab also offers **Show in media player** and the expanded vertical sidebar has a compact player. The picker switches between tracks in this window. Selecting a source does not switch tabs. The arrow visits its tab.
- Play and pause, previous and next, the timeline and ten-second skips depend on what the page exposes through Media Session. The volume and mute controls belong to the selected tab. No artwork is downloaded. Private windows, addresses with credentials and tabs using a camera or microphone are excluded.
- `Core/src/player.rs` validates the track and its advertised actions. The Hub checks the live source a second time before dispatch. A change of track invalidates an old command. Closing a selected tab disables its controls until another source is chosen. A hidden panel stops polling and a sidebar with nothing to play sleeps until the audio state changes.
- `TestEpochPlayer` runs the offscreen Qt app with a temporary profile, two loopback pages and the real Hub. It requires the audio service to use a discard-only device before starting either generated track. The test covers source selection, mute, seeking while paused, a page-provided next-track handler and closing a source.

- Choose **Tab Volume** from a tab’s menu, type `/volume` for the slider or `/volume 30%` to set a level directly. It stays with the tab across reloads, navigation and sleep. Reset with `/volume 100`. The control is independent of mute. It lives in memory and works in private windows.
- Ladybird applies the level to each playback group hosting the tab, including Web Audio and embedded documents. `Core/src/audio.rs` applies a five-millisecond full-scale ramp in the group's existing mixer buffer. Unchanged 100% playback skips the gain pass entirely. This leaves site controls alone. `TestEpochAudio` checks the resulting level with real Web Audio and HTML media, including a zero-volume reload. The mixer test also verifies isolation between two playback groups.

- On a playing tab, use `/viz`, `/visualize tunnel` or the waveform button in the media player. A silent tab opens the picker and Motion preview. Option-Command-V uses the current playing tab or the most recently visited audible tab in the window. Left and right change designs, up and down change palettes, Space freezes the animation and F enters full screen. Calm reduces motion, suppresses beat accents and caps the drawing rate at about 15 Hz. The normal target is 30 Hz.
- `/viz pip vinyl` or **Float visualizer** opens a 24 Hz mini player pinned to one source. Click the artwork to visit that tab or the return icon to move the scene and lyrics back into a full tab. Escape closes the mini window. Only one player uses the live meter at once. Minimizing releases it. Switching sources, closing or navigating the playing tab drops its cues. Design names supplied in a command apply to that launch. The address stays `about:visualizer`.
- `TestEpochFloating` uses the silent Qt audio fixture with two simultaneous players. It checks full and floating handoff in both directions, a competing player, active-tab changes, the media player and keyboard shortcut, mute, replacement, navigation, minimizing and private exclusion.
- `Core/src/visualizer` owns the appearance, one-use tab choices, beat detection, tempo and frequency envelopes. Only design, palette, intensity and Calm go to `visualizer.json`. The ten original Epoch Next scene renderers in `Pages/visualizer/` share one bounded WebGL 2 surface. Designs load on demand, the initial screen draws once and hidden pages release their scene and stop requesting levels.
- The owner opts into one loaded tab playing audio. The Hub checks the displayed top-level page, private state, mute, camera and microphone before making a request and again before returning the result. A cross-process embedded player can belong to a different playback group and may yield no levels.
- Only the audio service has the samples. A selected group gets one 2,048-sample rolling mono window. Rust downmixes in place, then computes 64 frequency bands, seven summary bands and RMS outside the mixer lock. Only 72 bytes of levels leave the service per request. A stop, revoked playback group, mute or 400 ms without another request clears the probe.
- `TestEpochAudio` runs an actual Web Audio oscillator into the headless audio device and checks two frequencies and mute. `TestPlaybackStreamMixer` compares the output with and without a subscription, isolates two groups and checks expiration. Set `EPOCH_AUDIO_BENCH=1` for the opt-in Rust analysis benchmark.
- `TestEpochVisualizer` checks the real page with fixture levels, including pixel reads from all ten WebGL scenes, hidden and late replies, source selection, access controls and an appearance-only reload. `TestEpochWindow` checks the native command preserves the source and reuses the visualizer tab.
- With a tab selected, **Synced lyrics** accepts pasted LRC, including multiple timestamps, inline word timing and file offsets. It follows the selected tab’s media clock across changes to rate and seeks. Earlier and Later adjust it by 250 ms. Tabs without a timeline keep their artwork but show no timed text. There is no song lookup or upload. Disconnecting or changing the source drops the lyrics.
- The Hub supplies playback position only while lyrics are active. Rust selects a changed cue by binary search. Neither the clock nor media metadata travels to the page. `TestEpochAudio` also follows a seek on a generated WAV in a real HTML audio element.

### Site captions and local subtitles

Use `/captions`, `/subtitles` or the **CC** button in the player for a floating caption window. Choose a language the site has already loaded, or pick a UTF-8 WebVTT or SRT file up to 2 MiB. The file stays local. The minus and plus buttons adjust timing in quarter seconds up to 15 seconds either way. Click the offset to reset it. **A−** and **A+** adjust the type size.

**Recent** searches the last 120 displayed lines. Double-click a line or press Return to jump to it, keeping the previous play or pause state. Clear the search to save all recent lines to a note. Switching tracks, closing the window or replacing the media drops the temporary history. Nothing is transcribed, no microphones are opened and the site keeps its own subtitle settings.

The picker checks up to eight top-level media elements and the first twelve tracks on each. It skips disabled tracks, metadata, frames and custom players that only paint subtitles into HTML. Private tabs, sensitive pages and active camera or microphone use are excluded. Rust reads active cues through Ladybird's own bindings, chooses the next sample time and parses the local file. After the initial scan each sample looks up the chosen element by ID. The window stops requesting data when minimized.

`TestEpochCaptions` uses the silent media fixture. It checks two languages, hidden and disabled tracks, overlapping lines, search and seek, timing, a real file selection, Notes and shutdown when the player changes.

## Chat

Open `/chat` and enable Chat for this profile. Choose a provider and add an API key if required, or pick Ollama (`127.0.0.1:11434`). Chat loads the provider’s chat-capable models automatically when a key is added, or when Chat settings or the composer model menu open for Ollama or a provider with a saved key. Recommended models appear first, followed by the rest A–Z, with **Other model…** as an unlisted fallback. Network requests start on **Send** and, for those model-list fetches, request only the model list. The browser does not install or start a model. Use `/models` or **Chat settings…** in the model menu to change settings or turn Chat off, and `/usage` to check usage.

While Chat is off, searches on Google, Bing, DuckDuckGo and Brave Search open their AI-free pages. Google shows its Web results.

Use the **Chat** toolbar button, **Cmd+Shift+E** (**Ctrl+Shift+E** on other platforms) or `/panel` for a second Ladybird view beside a web page. On windows narrower than 810 px or during Focus it opens a tab or stays hidden. Private windows and presentation mode hide the button and have no chat access. Use `/ask`, `/tldr` or the selection menu to review a page excerpt. **Yes** authorizes just that attachment for one message to the selected provider and model. **Send** is separate. Only quoted text or a bounded article excerpt is shared. Normal conversation history includes the text of earlier questions and replies, which may quote the source. It never automatically reattaches the raw excerpt. Starting a new chat is required to switch providers.

- `Core/src/chat.rs` owns the profile's settings (default 8,192 reply tokens, max 32,000, stored under `replyTokens`), 100 local threads of up to 384 KiB each, Notes export, tool loops capped at 12 model turns and a single active request. Ordinary turns and `/do` agent turns expose `read_page`, Notes tools (`doc_create`, `doc_update`, `doc_move`, `doc_read`, `doc_list`) and drawing tools (`board_read`, `board_edit` in `Core/src/chat/board_tools.rs`), while `/do <task>` adds in-process Ghost-tab and signed-in-tab agent tools (`open`, `navigate`, `read`, `click`, `type`, `submit`, `close`, `request_takeover`) enforced in `Core/src/chat/agent.rs` and `ChatAgent.cpp` (per-tab Yes cards, max four click/type steps per card with typed text previewed, separate cards for form submits and action-word button labels such as Send/Buy/Delete even inside a batch, cross-site/takeover lapse, sensitive-field refusal, Focus/Presentation pauses and a live banner with **Take control** and **Stop**). Drawing tools handle plain text only, protect locked elements, validate through `Core/src/drawings.rs` and are unavailable in private or temporary windows; the front `/draw` board beside Chat runs directly without a prompt, while any other drawing asks once per turn with an inline Yes card (**No** is final for that turn). Model edits save immediately with a persistent draft under `docs/drawings/drafts/` that offers **Keep** and merge-preserving **Undo** on both `/draw` (`draw:draft`) and the Chat reply (`chat:keepBoard`/`chat:undoBoard`); drafts are also kept when a reply is stopped or fails. The last eight unsent page attachments expire after ten minutes in memory. Turning Chat off cancels requests, clears attachments and closes the panel. It retains saved chats and keys. Private windows have no chat access.
- `Core/src/provider.rs` defines the eleven preset destinations, request formats, model lists and bounded streaming decoders (including OpenAI Responses API events, OpenAI-compatible `tool_calls` with Gemini `extra_content` thought signatures, and Anthropic `tool_use` deltas). OpenAI chat uses `/responses`; Gemini image generation uses the `/v1beta/interactions` API with `x-goog-api-key` and `Api-Revision: 2026-05-20`; Command Code (`CommandCode-Session-Id`) and OpenCode (`x-opencode-session`) send opaque per-conversation or per-run session IDs on non-model requests. `ProviderUI.cpp`, `ProviderHub.cpp` and `ProviderRequest.cpp` use Ladybird's own RequestServer with no ambient cookies or cache. The page cannot supply a URL or see a credential. `Keychain.mm` uses macOS Keychain with a separate random namespace per profile. Keys are unavailable to temporary profiles.
- `Core/src/usage.rs` tracks reported tokens and requests by UTC day. The optional USD guard uses the per-million rates you enter. It reserves estimated cost before sending a request. Unconfirmed charges remain reserved through the day. Check provider billing for actual charges.
- `TestEpochWindow` (`TestEpochChatAgent`, `TestEpochChatBoard`) exercises the side Chat panel, `read_page` on billing pages, Ghost `/do` tasks, signed-in tab approvals/submits/cross-site lapse/Focus pause, Notes tools and drawing tools (front-board live edits, owner strokes preserved across Chat Undo, `/draw` Keep syncing Chat and Yes-card declines) with a loopback fixture. `TestEpochChat` exercises the page and bridge with simulated activations, keys and provider events. `TestEpochProvider` runs the transport against a loopback streaming server. No test needs an API key.

With Chat enabled, type `/ask How does this work?` on a page. The question stays in memory as an editable draft alongside the preview. Neither the question nor the article text is part of the chat URL. The arrow beside **Attach page** moves the live view out of the panel into a tab. Its document, selection, pending approval and any reply in progress stay with it. You can close the source tab afterwards. `TestEpochChatDock` checks this with an unsent question, the original renderer and a single source request.

For a question on its own, focus the address bar and click the leading icon or press **Cmd+Shift+K**. The **Ask** label means that plain text opens an unsent draft in a fresh Chat tab. Review it and press **Send** when ready. Addresses and slash commands still work. Switching modes clears the input. The preference belongs to the profile and is reset when you turn Chat off. Private windows keep the normal address bar.

Ask bypasses search suggestions and adaptive history. `Core/src/chat/bar.rs` holds up to four one-use drafts in memory for 60 seconds. Only an opaque ticket goes in the new tab's fragment. Chat clears it after opening the draft. A tab parked during editing keeps its original mode. If Chat is disabled or another window changes the mode, a pending question stays local.

`Core/src/page_context.rs` splits eligibility into `Allowed`, `NeedsApproval` (sign-in, account or billing paths/titles that prompt every turn in Chat) and `Refused` (bank/payment sites and credential URLs kept hidden everywhere). For whole-page attachments and `read_page` captures, the renderer also flags visible password inputs and payment or one-time-code autocomplete hints in the main DOM. A selection attachment contains only the selection. These checks are heuristics. Always check the preview before sending.

### Pick sources for Chat

Click **@** in a tab or panel to choose up to six loaded tabs, Notes or articles from the Reading list. Search by title, site or tab group. Click a row or press Return to select it in order. **Review text** prepares a single preview. Check the contents, provider and model, then choose **Attach once**. **Send** is separate. Typing an @ name in a message grants no access.

The picker lists eligible tabs in this window and a bounded set of recent local documents. It leaves sleeping tabs asleep. A Rust worker reads the local files, checks for changes and divides 24 KiB of text between the selections. The preview adds source numbers, types and applicable host names. It omits paths, note titles and media. Links and personal details in the text itself can still appear. Cancel or remove the attachment to discard it.

### Text, picture and PDF attachments

Use the paperclip in Chat to pick a UTF-8 text file up to 512 KiB (`.txt`, `.md`, `.markdown`, `.csv`, `.tsv`, `.json`, `.log`, `.rst`), a picture up to 5 MB (`.png`, `.jpg`, `.jpeg`, `.gif`, `.webp`) or a `.pdf`. Pictures are stripped of metadata through `notes_image::strip_with_limit` and shown as a thumbnail in the one-message approval card before anything is sent. On macOS, `ChatPdf.mm` extracts PDF text with PDFKit and applies the same 24 KiB review, page-limit notice and one-message consent as text files.

The native picker supplies the path directly to Rust. The Chat document gets a display name and preview. The request includes the approved excerpt or metadata-free image and omits filenames and paths; saved turns omit raw attachments. Closing the document releases its local file snapshot.

### Generating images

Use `/image <description>` (or the image button in the composer) with OpenAI (`/images/generations`) or Google Gemini (`/v1beta/interactions`); other providers hide the option. Chat prefers the provider's default image model (`gpt-image-2.6-flare` or `gemini-3.1-flash-image`, matching with or without Gemini's `models/` prefix) when listed, otherwise the newest image-capable model from the provider's model list, with an override in Chat settings, and tracks a fixed cost estimate against the daily request and spending limits. Generated images are stripped of metadata, stored bounded under the profile (`chat/images/`), and shown inline with **Save** and **Copy**.

### Memories

Open **Memories** in the composer or type `/memory`. On a persistent macOS profile, open with Keychain and write up to 100 details of 240 characters each. Use the edit or remove buttons, or erase all after confirmation. The editor warns against credentials and blocks common secret formats. Never enter sensitive data.

Select the details for a single question and choose **Use once**. The editor names the provider and model. The selection expires after ten minutes and is restricted to that Chat document, conversation, provider and model. Switching settings or disabling Chat revokes it. Page text has its own separate approval. Saved questions omit the attached details. Provider replies can quote them and are part of the chat history.

Rust handles the editor, validation, one-use approval and authenticated encryption in `Core/src/chat/memory.rs`. Memories have their own Keychain service, key, file and encryption context, independent of Recall. Recall never searches the memories file. Only a user action in a regular Chat document can open the editor. Providers have no memory-writing tool.

### Restyle

Use `/restyle <how it should look>` in Chat on an ordinary `http`/`https` tab to generate a per-origin Author stylesheet. The first restyle on a site in a conversation asks confirmation via a Yes card naming the host; **No** is final for that site in the chat. After **Yes**, `Restyle/Elements.cpp` collects only a bounded structural outline (`tag`, `id`, `class`, landmark `role`, main colours and font sizes — never page text, form values or URLs past the host), `Core/src/restyle/validate.rs` rejects resource loads, scripts and escapes, and the validated CSS applies first as an in-memory draft with **Keep** and **Undo** controls (`Core/src/restyle.rs`).

**Keep** stores up to 100 origins in `site-styles.json` (`0600`) and applies saved looks before first paint through `RestyleHub.cpp` and `ContentScripts.cpp`, clearing on cross-origin navigation, sensitive page routes (`page_context::classify`) and pages containing or receiving password, OTP or payment fields (`DocumentCheck.h` / `Element.cpp`). Open the address bar’s site settings menu for **Restyle** On/Off and **Remove restyle**, or run `/restyle off` in Chat; private and temporary windows hide Restyle and neither apply nor save styles.

### Voice chat and dictation

On macOS, press **Cmd+Shift+L**, choose **Dictate** in **Epoch Next tools** or type `/dictate` to speak into the focused text field of a regular web page through the `type:` page-tool path; `DocumentCheck.h` and `Core/src/voice.rs` refuse private windows, presentations, sensitive routes and password, one-time-code or payment fields before opening the microphone. `VoiceMac.mm` runs on-device `SFSpeechRecognizer` recognition (`requiresOnDeviceRecognition = YES`) with `AVAudioEngine`, stops on a second press, **Escape** or two seconds of silence, releases the microphone immediately and hides controls without explanation when on-device recognition is unavailable or permission is denied. In Chat, the composer microphone asks a question directly (keeping empty or very short drafts in the composer before sending), and the **Speak replies** switch in Chat settings reads Markdown-stripped answers aloud through `Speech.mm` (`Stop` or sending a new question halts playback); `TestEpochChat` and `TestEpochVoice` exercise both paths using fake recogniser and voice seams.

### Content blocking and AI-marked content

The content blocker includes EasyList, EasyPrivacy, uBlock filters, uBlock privacy, uBlock unbreak, uBlock quick fixes, uBlock badware risks, Peter Lowe's list and URLhaus enabled by default (`Settings.cpp`), with bounded same-origin HTTPS `!#include` expansion (`ContentBlockerIncludes.cpp`). Turn on **Hide AI-marked content** under **Content blocking** in Settings (disabled while blocking is off; site exceptions apply) to combine three non-ML signals in regular and private windows:

- **AI site lists (`Core/src/ai_marked.rs`)**: ships a bundled 1,648-site list (`Core/data/ai-sites.txt`) applied only on Google, Bing and DuckDuckGo image result pages, plus your own **AI sites** list applied across all search results. Right-click any link while enabled and choose **Mark site as AI** (`ContextMenus.cpp`) to unwrap search redirects (`unwrap_url`) and record its registrable domain (`AiMarked.cpp`).
- **Platform labels**: blurs YouTube watch and Shorts players carrying YouTube's altered-content disclosure link (`answer/15447836`, distinct from auto-dubbing) and hides/blurs Pixiv AI-labeled tag cards and artwork figures.
- **Image metadata (`Rust/src/html/ai_image_tag.rs`)**: inspects the first 512 KiB of already-loaded `http`/`https` raster images in WebContent (`SharedResourceRequest.cpp`) with no extra network requests for IPTC `rainedAlgorithmicMedia`, Stable Diffusion `parameters` (`Steps:` and `Sampler:`), ComfyUI `prompt`/`workflow` JSON (`class_type`), NovelAI `Software` (PNG chunks, EXIF, XMP) and `invokeai_metadata`. The verdict lives on `DecodedImageData` and drives hiding or `blur(32px)` on images rendered at `200×200` CSS px or larger.

`Pages/ai-marked-page.js` runs in an isolated `WrapperWorld` realm (`epoch-ai-marked/0`, without extension APIs) and injects rules via `CSS::CascadeOrigin::User` so page scripts cannot tamper with or override hiding. `epoch_core`, `libweb_rust`, `TestLibWebView`, `TestEpochAiMarked` and `TestEpochAiMarkedMenu` cover parsing, redirects, 512 KiB image checks, platform rules, tamper resistance, settings UI and link menu syncing.

## Hooks in Ladybird's files

When rebasing, verify the following integration points against the new upstream code. Implementations and additional build targets live under `Epoch/`.

| File | Hook |
| --- | --- |
| `CMakeLists.txt` | `add_subdirectory(Epoch/Core)` after `AK`, and `add_subdirectory(Epoch)` after `UI` |
| `Cargo.toml` | workspace members `Epoch/Core` and `Epoch/Extractor` |
| `Meta/CMake/cmake_options.cmake` | includes `Identity.cmake` last |
| `Libraries/LibWebView/CMakeLists.txt` | links `LibEpoch` |
| `Libraries/LibWebView/{Application,BrowsingSession,CanonicalNavigable,CanonicalTraversable,PermissionManager,ViewImplementation,WebContentPage}` | Keep a task's temporary browsing session across process changes and frames. Restrict its permissions, downloads, clipboard and extra windows. |
| `Libraries/LibWebView/CanonicalNavigable.cpp` | `Epoch::no_ai_search_url(...)` rewrites top-level GET search navigations to AI-free pages while Chat is off. |
| `Services/Hub/{HubServer.ipc,ConnectionFromUI.cpp,View}`, `UI/Qt/{RemoteView,WebContentView,WindowToolbar}` | Create the dedicated task view without an opener, gate page tools and host the live task button. |
| `Libraries/LibWebView/HistoryStore.h`, `HistoryStore.cpp` | `HistoryStorage.cpp` uses the ordinary history scoring functions and prepared statements for imported visits and compact recent-page queries. Keep the tests in the history suite. |
| `Libraries/LibWebView/{Application,BrowserProcess}.cpp`, `UI/Qt/{Application,ApplicationIcon,main,WindowToolbar}` | Managed profile selection, last-used startup, named toolbar button, temporary window lifecycle and focus-only handover |
| `Libraries/LibWeb/Bindings/Rust/src/lib.rs`, `LibWebView/MediaSessionCoordinator.{h,cpp}`, `LibWebView/HelperProcess.cpp` | Read site cues in WebContent, target actions at the selected media session and use silent output for browser tests |
| `Libraries/LibWeb/DOM/Document.cpp`, `LibWeb/Painting/PaintingRustBridge.cpp` | Add matching text ranges to the existing painting pass and release ranges on document teardown |
| `Libraries/LibWeb/Page/EventHandler.cpp`, `Libraries/LibWebView/WebContentPage.cpp`, `Services/Hub/{ConnectionFromUI.cpp,HubClient.ipc}`, `UI/Qt/{HubConnection.h,ContextMenus.cpp,Tab.h,BrowserWindow.h}` | Route Shift-click through the normal native link gesture check and adopt a live Peek or Chat view in a tab |
| `UI/Qt/SessionStore.{h,cpp}`, `Application.cpp`, `BrowserWindow.cpp`, `Tests/UI/Qt/TestSessionStore.cpp` | Store layout records with their windows, flush on exit and restore after session tabs are in place |
| `UI/Qt/Application.cpp`, `BrowserWindow.cpp`, `Tab.cpp` | Stop the Recall worker at shutdown and reset foreground reading time on tab and page changes |
| `Libraries/LibWebView/Profile.cpp`, `Application.cpp`, `CrashReportStore.cpp`, `Libraries/LibDevTools/FirefoxClient.cpp`, `Tests/LibWebView/TestProfile.cpp` | data folder from `EPOCH_DATA_DIRECTORY_NAME` |
| `Tests/LibWebView/test-webdriver-default-browser.py` | expected strings name Epoch Next |
| `Libraries/LibWebView/Application.h`, `Application.cpp`, `ViewImplementation.cpp` | `Epoch::init(...)`, startup `Epoch::synced_new_tab_url(...)`, quiet-launch gate on automatic filter-list/update jobs, `did_finish_page_load(...)` release on first http/https load |
| `Libraries/LibWebView/Omnibox.cpp` | `Epoch::resolve_bar_input(...)` at the start of `url_for_omnibox_destination(...)` |
| `Libraries/LibWebView/Autocomplete.cpp` | Command labels, `Epoch::resolve_bar_input(...)` in `make_verbatim_autocomplete_suggestion(...)` and skipping remote suggestions for resolved bar inputs |
| `UI/Qt/SuggestionProvider.{cpp,h}` | Local slash command suggestions and private window filtering before any bookmark, history or search lookup |
| `UI/Qt/LocationEdit.{cpp,h}`, `Tab.cpp`, `SuggestionProvider.{cpp,h}` | Keep Ask mode fixed during each edit, offer local rows and route questions to fresh Chat drafts |
| `Libraries/LibWebView/Settings.cpp` | `ui.toolbar.show_feedback_button` default from `Epoch::show_feedback_button_by_default()` |
| `Libraries/LibWebView/ReportSubmission.cpp` | sends reports to Epoch Next |
| `UI/Qt/BookmarkStore.{cpp,h}` | No default bookmarks. Reuse the import transaction for a named folder of selected tabs. |
| `UI/Qt/Application.cpp`, `RemoteDownloads.h`, `HubConnection.h` | Provide process snapshots for Performance, observe download activity for enabled dashboard cards and end worker lifetimes at shutdown |
| `UI/Qt/TabBar.{cpp,h}`, `BrowserWindow.{cpp,h}`, `Tab.cpp` | Install the selection and recent-tab handlers, preserve deferred mute and volume, and let a transfer insert a background tab without selecting it |
| `UI/Qt/{Tab,Application,ApplicationActions,BookmarksBar}.cpp` | Resolve the Home shuffle placeholder on arrival, keep regular and private choices independent, recognize the actual new-tab URL |
| `UI/Qt/Application.cpp` | `Epoch::init(data_directory)`, `register_epoch_pages()`, and `QCoreApplication::setApplicationName(BROWSER_NAME)` |
| `UI/Qt/ApplicationActions.cpp` | `adjust_epoch_help_menu(*m_help_menu)` hides Send Feedback |
| `UI/Qt/BrandColors.h` | redirects to `Epoch/BrandColors.h` |
| `UI/Qt/Theme.{h,cpp}`, `SystemAppearance.{h,cpp}` | browser palette, cached Epoch Next Looks colors and notification of palette changes |
| `UI/Qt/ChromeStyle.h`, `ChromeStyle.cpp` | compact radii, `Epoch::active_tab_surface`, `Epoch::title_font`, `Epoch::install_frame_fonts`, and appended Epoch Next QSS stylesheets |
| `UI/Qt/ChromeLayout.h`, `WindowToolbar.cpp` | compact bar height, margins and button size from `Epoch::FrameMetrics`, the tool palette, the Chat panel button and the trail item on Back |
| `UI/Qt/Application.cpp`, `HistoryPage.cpp`, `RemoteView.cpp`, `Tab.cpp` | Update the in-memory trail from existing session reports. Drop visits at tab close or history removal. |
| `UI/Qt/Tab.cpp`, `TabBar.cpp`, `Services/Hub/HubServer.ipc`, `ConnectionFromUI.h`, `Libraries/LibWebView/{ViewImplementation,WebContentClient}.{cpp,h}` | Retain tab volume through sleep, forward it to every hosting playback group and apply it before authorizing playback. |
| `UI/Qt/LadybirdButton.cpp` | `Epoch::paint_logomark` |
| `UI/Qt/TabBar.{cpp,h}` | compact strip height, scrolling 112–196 px tabs, flat-bottom active tab path, `Epoch::paint_active_tab_accent`, split and group lifecycle, folded rows and badge hit testing |
| `UI/Qt/LocationEdit.cpp` | `Epoch::apply_location_edit_font(*this)` applies bundled `Geist Mono`, and `Epoch::is_home_url(...)` keeps the bar empty on Epoch Next home design URLs |
| `UI/Qt/SessionStore.cpp` | `Epoch::is_home_url(...)` treats Epoch Next home design URLs as new tabs |
| `Base/res/ladybird/about-pages/settings.html` | `Epoch Next` sidebar link opening `about:epoch-settings` |
| `Base/res/ladybird/about-pages/settings.html`, `settings/startup.js`, `settings/privacy.js`, `settings/services.js`, `downloads.html`, `version.html` (also the inline Aperture E mark), `crashes.html`, `certificate.html`, `Libraries/LibWebView/WebUI/SettingsUI.cpp` | user-visible "Ladybird" wording replaced with "Epoch Next" (C++ uses `BROWSER_NAME`) |
| `UI/cmake/ResourceFiles.cmake` | includes `Epoch/Resources.cmake` (replaces `app-browser.png`, `ladybird.css`, `newtab.html` and `welcome.*`, ships `notes.html`, `draw.html` and their dependencies, `epoch.html`, `epoch-bridge.js`, `epoch-settings.html`, `road.css`, `road.js`, `cars/`, `themes/` and `fonts/`) |
| `UI/Info.plist` | names follow `LADYBIRD_BROWSER_NAME`, and `NSSpeechRecognitionUsageDescription` covers on-device dictation |
| `UI/Icons/macos/`, `UI/Icons/ladybird.png`, `UI/Icons/ladybird-private.png` | Epoch Next's icon, files replaced |
| `Cargo.lock` | `epoch_core` entry including existing workspace crates serde, url and uuid |
| `Libraries/LibWebCommon/WebView/PageInfo.h`, `Services/WebContent/ConnectionFromClient.{cpp,h}`, `WebContentServer.ipc`, `Libraries/LibWebView/ViewImplementation.{cpp,h}` | EpochArticle, EpochReferences and inert EpochSource requests in the renderer |
| `Services/Hub/HubServer.ipc`, `ConnectionFromUI.h`, `UI/Qt/HubConnection.h` | Address-checked reads for the owning Research page |
| `Services/Hub/HubServer.ipc`, `ConnectionFromUI.h` | `PageToolHub.cpp` and `PageRead.h` bind article and page-tool replies to the original view, document, address and privacy state |
| `UI/Qt/RemoteView.h`, `RemoteView.cpp` | `ViewRequests.cpp` shares the existing request ID and cancellation path for article reads, page tools and snapshots |
| `Services/Hub/HubServer.ipc`, `ConnectionFromUI.h`, `Services/WebContent/ConnectionFromClient.cpp`, `Libraries/LibWebCommon/WebView/PageInfo.h` | `PageToolHub.cpp` and `PageTools.h` route outline, sensitive form checks and Picture in Picture through a guarded request for the current document |
| `UI/Qt/RemoteView.{cpp,h}`, `Services/Hub/{HubServer.ipc,ConnectionFromUI.h}`, `Libraries/LibWebView/WebContentPage.h`, `Services/WebContent/{ConnectionFromClient.h,WebContentServer.ipc}` | `Paper/` requests a bounded image of the current document by compositor screenshot ID and cancels expired requests. |
| `Libraries/LibWeb/DOM/Document.cpp`, `Painting/PaintingRustBridge.cpp`, `Rust/src/painting/host/paint.rs` | Clear obsolete marks and pass matched ranges to the text-fragment painter. |
| `Libraries/LibWebView/Utilities.cpp`, `UI/Qt/BookmarkStore.cpp` | Replace preference files atomically and report bookmark save failures. |
| `UI/Qt/BrowserWindow.cpp`, `Tab.cpp`, `Services/Hub/HubServer.ipc`, `ConnectionFromUI.h`, `Services/WebContent/ConnectionFromClient.cpp` | In-memory reading positions and renderer-validated outline actions |
| `UI/Qt/ContextMenus.cpp`, `Tab.{cpp,h}` | Epoch Next menu actions, explicit omnibox commands, split and group menus, pin handling and focused-tab prompt eligibility |
| `UI/Qt/BrowserWindow.{cpp,h}` | Epoch Next tools menu, optional saved label for a deferred tab, split focus and fullscreen hooks, group media indicator changes |
| `Services/Hub/HubServer.ipc`, `ConnectionFromUI.h` | Review and request sleep for specific background tabs |
| `Libraries/LibWebView/WebUI.cpp` | Untitled aliases still open but stay out of address bar suggestions and the page list. |
| `Libraries/LibWebView/WebUI/ApplicationWebUI.{cpp,h}`, `Services/Hub/HubServer.ipc`, `ConnectionFromUI.{cpp,h}` | WebUI owner ID for the current-window checks in Spaces and Canvas |
| `UI/Qt/Application.h` | UI-side temporary profile check for import and Keychain |
| `UI/Qt/WebContentViewAccessibility.mm`, `MacWindow.mm` | Avoid treating an offscreen widget handle as an AppKit view during tests |
| `UI/Qt/{TabBar,Tab,BrowserWindow,WebContentView}.cpp`, `HubConnection.cpp`, `Application.h` | Cover a presentation before a tab switch or on sensitive input, hide browser controls and hold site notifications |
| `UI/Qt/WebContentView.cpp`, `RemoteView.{h,cpp}`, `Services/Hub/{HubServer.ipc,ConnectionFromUI.h}` | Subscribe a visible tile to its existing view, reserve the Chat panel and Dictate shortcuts, and forward a scoped crop request |
| `Libraries/LibWebView/{Application,CompositorPresentationClient}.{cpp,h}`, `Services/Compositor/{CompositorPresentationServer.ipc,ConnectionFromPresentation.*,CompositorState.*}` | Optional exact-frame subrectangle on the compositor snapshot path |
| `Services/Hub/HubServer.ipc`, `HubClient.ipc`, `ConnectionFromUI.h`, `UI/Qt/HubConnection.{h,cpp}` | Stream a provider request by preset ID using existing request cancellation and completion |
| `Services/AudioServer/PlaybackStreamMixer.{h,cpp}`, `Tabs.{h,cpp}`, `ControlConnection.{h,cpp}`, `AudioServerControl*.ipc` | Read one authorized playback group on demand, leaving the mix intact |
| `Libraries/LibWebView/AudioServerControlClient.{h,cpp}`, `WebContentClient.{h,cpp}`, `Services/Hub/Hub{Server,Client}.ipc`, `ConnectionFromUI.h`, `UI/Qt/HubConnection.h` | Route and cancel a bounded level request through the playback control channel |
| `Libraries/LibWeb/WebExtensions/ContentScripts.cpp`, `DOM/{Document,Element}.cpp`, `Libraries/LibWebView/ExtensionContentScripts.cpp`, `Services/Hub/{HubServer.ipc,ConnectionFromUI.h}`, `UI/Qt/{SiteSettingsPopover.{h,cpp},Tab.{h,cpp},Application.cpp}` | Inject, sync, gate on sensitive controls, and expose per-origin Restyle preferences (`Restyle/`, `Restyle.{h,cpp}`, `RestyleHub.{h,cpp}`) |
| `Libraries/LibWeb/{DOM/Node.cpp,HTML/FormControlInfrastructure.cpp,Page/Page.h}`, `Services/WebContent/{WebContentClient.ipc,PageClient.{h,cpp}}`, `Libraries/LibWebView/WebContentPage.{h,cpp}`, `Services/Hub/{HubClient.ipc,ConnectionFromUI.cpp}`, `UI/Qt/HubConnection.h` | Observe eligible top-level password form submissions and zero-wipe credentials along the WebContent to Hub to UI prompt path (`Logins/`) |
| `Libraries/LibWebView/{Settings.{h,cpp},Application.cpp,WebUI/SettingsUI.{h,cpp}}`, `Base/res/ladybird/about-pages/{settings.html,settings/blocking.js}` | Default uBlock/URLhaus filter lists, same-origin `!#include` expansion, and the **Hide AI-marked content** switch + **AI sites** list |
| `Libraries/LibWeb/{DOM/Document.{h,cpp},HTML/{DecodedImageData.{h,cpp},SharedResourceRequest.cpp},Page/Page.{h,cpp},WebExtensions/ContentScripts.cpp,Rust/src/html/{ai_image_tag.rs,decoded_image.rs},Bindings/Rust/src/{html/decoded_image_data.rs,web_extensions/extension_api.rs}}`, `Services/WebContent/{WebContentServer.ipc,ConnectionFromClient.{h,cpp}}`, `Libraries/LibWebView/{AiMarked.{h,cpp},ExtensionContentScripts.{h,cpp}}`, `UI/Qt/ContextMenus.cpp` | Propagate AI-hiding policy, inspect loaded 512 KiB image headers natively, run `Pages/ai-marked-page.js` in an isolated `WrapperWorld` with User CSS, sync open tabs, and expose **Mark site as AI** (`Core/src/ai_marked.rs`) |
