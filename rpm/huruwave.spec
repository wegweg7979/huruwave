# huruwave.spec — an Omarchy-native music player: YouTube Music, the Apple Music
# catalog, SoundCloud and local files in one window that follows the desktop theme.
#
# huruwave (https://github.com/wegweg7979/huruwave, MIT) is a plain C++17
# CMake/Qt6 app: `bin/build` is the build, `pkgbuild/` the launcher entry and
# icon — the same shape as airgraph.spec in its own COPR.
#
# COPR-safe: every dependency is a BuildRequires and the build needs no network.
# Playback resolves YouTube URLs through yt-dlp (and mpv) at *runtime*, which is
# why those are Requires and not BuildRequires.

# The release build produces no debug info, so an empty debuginfo subpackage
# would fail the build.
%global debug_package %{nil}

Name:           huruwave
Version:        0.4.6
Release:        1%{?dist}
Summary:        An Omarchy-native music player: YouTube Music, Apple Music, SoundCloud and local files

License:        MIT
URL:            https://github.com/wegweg7979/huruwave

# GitHub's tag archive unpacks to huruwave-<version>/. bin/spec-sources fetches
# it and rewrites huruwave.spec.sources with its sha256 — after the tag exists,
# which is why the hash is a step of its own and not part of the version bump.
Source0:        %{url}/archive/refs/tags/v%{version}/%{name}-%{version}.tar.gz

# Compiled for x86_64 (the only arch the hurunagus images target right now).
ExclusiveArch:  x86_64

BuildRequires:  cmake
BuildRequires:  gcc-c++
BuildRequires:  make
BuildRequires:  desktop-file-utils
# CMakeLists asks for Qt6 Core/Gui/Qml/Quick/QuickControls2/Network/Test/DBus. Qt
# Quick Controls — including the Material style the window sets with QQuickStyle —
# ships inside qt6-qtdeclarative on Fedora 44 and 45; there is no
# qt6-qtquickcontrols2 package any more. QtTest and QtDBus (MPRIS) come with
# qt6-qtbase-devel.
BuildRequires:  qt6-qtbase-devel
BuildRequires:  qt6-qtdeclarative-devel
# libprojectM is what draws the Milkdrop window (HURUWAVE_MILKDROP=ON, below).
# Fedora's 3.1.x ships the pre-4.0 C++ API; the app is written against it, so no
# COPR copy of projectM is needed for this release.
BuildRequires:  libprojectM-devel
# The in-app Apple Music DRM surface (HURUWAVE_APPLE_WEB=ON, below) is QtWebEngine:
# an embedded Chromium, because Apple's full tracks are DRM-protected and mpv cannot
# use a CDM at all. The CDM itself is NOT a dependency of anything here — it is
# proprietary and licensed per person, so the app only looks for the copy the user's
# own browser already downloaded (see src/widevine.cpp), and says so in
# `huruwave --widevine-status` when there is none.
BuildRequires:  qt6-qtwebengine-devel

# Runtime, not linked. mpv is the audio engine over its JSON IPC socket, and it
# resolves YouTube URLs through yt-dlp itself, so both are hard requirements: the
# app is useless without them and neither is a build dependency. The Wayland
# platform plugin is not optional on a Hyprland-only image either.
Requires:       mpv
Requires:       yt-dlp
Requires:       qt6-qtbase
Requires:       qt6-qtdeclarative
Requires:       qt6-qtwayland
# Linked, not optional: the Milkdrop visualizer is built in (HURUWAVE_MILKDROP=ON),
# so without this the app would not start at all. It also carries the preset set
# (/usr/share/projectM/presets) the visualizer reads.
Requires:       libprojectM
# Linked, not optional: a build with the DRM surface needs the web engine at run
# time, so on a machine without this package the app would not start at all. It is
# what plays Apple's full tracks in-window (the Widevine CDM it also needs is the
# user's own, and is looked for rather than depended on).
Requires:       qt6-qtwebengine
# cava is the analyser behind the spectrum bars. Without it the panel falls back
# to the synthetic animation rather than going blank, so it is a Recommends and
# not a Requires (the hurunagus images install it themselves).
Recommends:     cava
# YouTube's JS-challenge solver needs a JS runtime for yt-dlp (mpv side). The
# player detects deno, then node, at engine start; recommend deno (yt-dlp's
# preference) rather than hard-requiring either.
Recommends:     deno

%description
huruwave plays music from four places in one window that follows the desktop
theme: YouTube Music (search, your own playlists, queue, scrub, shuffle, repeat),
the Apple Music catalog (search, Apple's 30-second previews, and — with the DRM
surface built in — the full tracks in-window through Apple's own web player),
SoundCloud (search, full tracks) and local files
dropped on the window.

The audio engine is mpv over its JSON IPC socket and the spectrum bars are drawn
from cava, so the player carries no DSP of its own. Full Apple Music tracks play
in-window through an embedded Chromium (QtWebEngine): they are DRM-protected, so
that panel borrows a Widevine CDM and an Apple session from the user's own browser
(`huruwave-apple-session` writes the session; neither is ever shipped with this
package). It publishes org.mpris.MediaPlayer2.huruwave on the session bus, so the
desktop's own media controls (playerctl, the media keys, the Omarchy bar's media
module) can read and drive it, and it remembers volume, catalog, shuffle, repeat
and window size between runs.

It also has a Milkdrop visualizer in a window of its own (`V` in the player, or
the `viz` control in the transport bar), drawn by libprojectM from the same
monitor source cava reads, so the presets react to whatever is playing -- mpv,
the Apple DRM surface, or anything else on the machine. Everything it knows about
its catalogs — including which cookie source the session came from — is readable
from a shell as well as from the window (`huruwave --search ... --no-window`,
`huruwave --playlist LM --no-window`, `huruwave --cookies-status`,
`huruwave --widevine-status`).

%prep
%autosetup -n %{name}-%{version}

%build
# HURUWAVE_APPLE_WEB=ON is the packaged default: the DRM surface is what the release
# is for, and the BuildRequires above guarantee it can be built. A plain
# `bin/build` leaves it OFF, so a machine without qt6-qtwebengine-devel still gets
# a working player (one that hands full Apple tracks to the browser).
# HURUWAVE_MILKDROP=ON is the packaged default for the same reason: the
# BuildRequires above guarantee libprojectM is there, and a build that silently
# dropped the visualizer would look identical to one where it is broken.
%cmake -DCMAKE_BUILD_TYPE=Release -DHURUWAVE_APPLE_WEB=ON -DHURUWAVE_MILKDROP=ON
%cmake_build

%install
install -D -m 0755 %{_vpath_builddir}/huruwave %{buildroot}%{_bindir}/huruwave
# The borrowed-session helper. It is part of the product, not a dev script: without
# it a packaged user cannot get an Apple session into the DRM panel (Apple's own
# sign-in does not work in an embedded browser on this Qt).
install -D -m 0755 bin/apple-session %{buildroot}%{_bindir}/huruwave-apple-session
install -D -m 0644 pkgbuild/huruwave.svg \
  %{buildroot}%{_datadir}/icons/hicolor/scalable/apps/huruwave.svg
install -D -m 0644 pkgbuild/huruwave.desktop \
  %{buildroot}%{_datadir}/applications/huruwave.desktop

%check
desktop-file-validate %{buildroot}%{_datadir}/applications/huruwave.desktop
# Offscreen, no display, no audio device and no network — CMakeLists already pins
# QT_QPA_PLATFORM=offscreen on the test — so a release that fails its own tests
# does not publish.
%ctest

%files
%license LICENSE
%doc README.md
%{_bindir}/huruwave
%{_bindir}/huruwave-apple-session
%{_datadir}/icons/hicolor/scalable/apps/huruwave.svg
%{_datadir}/applications/huruwave.desktop

%changelog
* Wed Dec 23 2026 wegweg7979 <diode-crumble-0h@icloud.com> - 0.4.6-1
- The queue now survives a restart. Rows were being saved as JSON null (a
  ListModel row handed to a QVariantList property serialises as an opaque
  variant), and the restore clobbered the state it was reading: append() emits
  countChanged synchronously, so the handler rewrote State.queue/queueIndex
  mid-loop and a multi-row queue came back as one row with no current track.
  Rows are now materialised as plain role objects, the restore reads the saved
  queue and position before touching the model, and the countChanged persist is
  gated on startup being complete. Past the 1000-row save cap the position is
  saved as "no current track" rather than naming a row that was not saved.
- The flags that cannot open a window (--version, --help, --cookies-status,
  --widevine-status, --search/--playlist --no-window, --shot) choose the offscreen
  platform when the machine has no display, instead of aborting inside
  QGuiApplication — which is constructed before the command line is parsed — as
  an rc-134 core dump with nothing on stdout. A normal launch with no display
  still fails loudly.
- mpv's queued loads coalesce, so an engine that is down cannot replay a burst of
  stale loads on reconnect and skip through the queue. MPRIS CanPause is true
  whenever playback is not Stopped, per the spec, so a bar module or media-key
  daemon can resume a paused player.
- bin/test: a queue restore round trip (two runs, catalog and local rows, values
  asserted, plus the 1000-row cap from both sides).
* Tue Dec 22 2026 wegweg7979 <diode-crumble-0h@icloud.com> - 0.4.5-1
- Search results are appended row by row, so the list model keeps every field of
  a provider row (a QVariantList handed to append() became one field-less row).
* Tue Dec 22 2026 wegweg7979 <diode-crumble-0h@icloud.com> - 0.4.4-1
- Engine lifecycle, queue semantics, radio, paging and persistence hardened:
  mpv starts lazily and restarts with backoff after a crash; async pactl and
  hyprctl resolution; dead parec/cava reporting; yt-dlp gets --no-config and a
  detected JS runtime.
- Queue fixes: repeat-one no longer swallows manual Next/Previous, Previous
  restarts mid-track and walks shuffle history, Space/Play resume an idle or
  restored queue, mute remembers its level; window shortcuts stay off the Apple
  surface.
- Providers: Apple and SoundCloud load-more paging, Apple in-app albums, YouTube
  Music radio and album rows, cached credentials with 403 re-scrape, yt-dlp
  supersede and timeout, SoundCloud reply leak fixed, one shared duration
  formatter, stable MPRIS track ids, atomic 0600 Apple token cache, quoted-#
  config parsing, 60 s headless timeout.
- App: a second launch forwards files/search/playlist/Apple URLs to the running
  window; queue and window placement persist across restarts; 820 px responsive
  floor; --version; LTO.
- Build fix: the LTO check used CMake's old check_ipo_supported keyword and the
  payload-forwarding test tripped the QCOMPARE macro comma.
* Wed Dec 16 2026 wegweg7979 <diode-crumble-0h@icloud.com> - 0.4.3-1
- Apple Music search now goes through the catalog API the music.apple.com web
  player itself calls (amp-api.music.apple.com) instead of the iTunes Search
  endpoint: each song's real album, Apple's own ranking (topResults ordering)
  and the artwork size template. No account is needed — the developer JWT ships
  inside the player's JavaScript bundle, scraped once, cached owner-only until
  shortly before its `exp`, and re-scraped once if the API refuses it. The
  session's `geo` cookie picks the storefront and Media-User-Token rides along
  but is dropped on a 401 rather than failing the search. iTunes Search stays
  as the fallback and the status line says which one served the search.
- Still the 30 s preview: full tracks remain DRM-protected and play in-window
  through the web surface (F).
* Mon Dec 15 2026 wegweg7979 <diode-crumble-0h@icloud.com> - 0.4.2-1
- The visuals did not follow the window: a resize left projectM drawing at the size
  it was built with, so the presets stayed their original size in the corner (or
  overflowed a shrinking window) however big the window got — which also made the
  new F11 full screen look broken, since that is nothing but a resize. projectM's
  renderer owns its render targets and one window size; `createFramebufferObject` is
  the hook Qt gives for a resize, and `projectM_resetGL` is projectM's own resize
  path (it stores the new size and rebuilds the renderer).
- Verified as an A/B with one harness and a pre-fix worktree, both at 420x300 then
  900x620: before, the rendered content stayed 649x409 through both (measured as the
  bounding box of non-black pixels in an X capture); after, it becomes 899x619 —
  the new window size.
* Mon Dec 15 2026 wegweg7979 <diode-crumble-0h@icloud.com> - 0.4.1-1
- The visualizer's window goes full screen with F11 (and with the compositor's own
  fullscreen key — the window watches the property, so either route is stored), and
  it REMEMBERS: `milkdropFullscreen` in ~/.local/share/../state.json is written from
  the window's real visibility, and closing writes nothing, so `Esc` out of a
  full-screen session does not silently reopen it windowed. `Esc` leaves full screen
  first and closes on the second press, because a full-screen window whose only exit
  is the compositor is a trap.
- HURUWAVE_PROJECTM_DATA points projectM's data directory (presets/ and fonts/)
  somewhere other than /usr/share/projectM. It exists because the app links
  libprojectM at startup, so on an image that does not carry the package the feature
  cannot be tried at all — this is how it was run against a privately extracted copy
  before the image shipped it. The installed path stays the default.
* Mon Dec 15 2026 wegweg7979 <diode-crumble-0h@icloud.com> - 0.4.0-1
- The player has a Milkdrop visualizer, in a window of its own. `V` in the player
  or the `viz` control in the transport bar opens it; in that window `N`/`P` step
  presets, a click steps one too, `Space` plays/pauses and `Esc` closes it.
- It is drawn by libprojectM 3.1 (Fedora's package — the pre-4.0 C++ API, not the
  4.x C API the standalone Qt frontend uses), into a QQuickFramebufferObject with
  its projectM::Settings pointed at /usr/share/projectM/{presets,fonts}. Building
  it needed three fixes that each presented as a blank window: an FBO item only
  renders when update() is requested (without a ~30 Hz request the scene graph
  calls render() once and the visualizer freezes on frame 0); projectM leaves its
  own FBO bound and the GL state dirty, so Qt composites the wrong target; and
  projectM draws with alpha 0, which is invisible once Qt composites the item
  premultiplied. All three are comments at the call site, with the reason.
- The audio is the monitor tap, not a second engine: mpv still owns playback, and
  parec reads the default sink's `.monitor` — the same source cava already reads for
  the panel bars — as raw s16le stereo, which is what projectM's PCM ring wants. So
  the presets react to what the user actually hears, including the Apple DRM
  surface, and no DSP was added to the app.
- The capture is a child process and is started only while the window is open and
  stopped when it closes (verified by test: a stub capture is started, its bytes
  reach the renderer's reader in the byte order projectM expects, and closing
  releases it). A buffer that outruns the renderer is trimmed to whole stereo
  frames, since dropping a partial frame would desynchronise every later sample.
- No presets or no audio are two different problems and are reported as such: a
  build or box without projectM says so where the visuals would be, while a missing
  monitor source only means the presets are still — the visuals still render, and
  the warning sits in a corner instead of across the middle of the screen.
- Not owning a sound server is not a build failure: HURUWAVE_MILKDROP=OFF builds and
  passes on a host without libprojectM-devel (one test skips with that reason), and
  the packaged build turns it ON with the matching BuildRequires, so a green COPR
  build cannot ship a huruwave without the visualizer.
* Mon Dec 14 2026 wegweg7979 <diode-crumble-0h@icloud.com> - 0.3.0-1
- The desktop can finally SEE the player. huruwave publishes
  org.mpris.MediaPlayer2.huruwave on the session bus, so playerctl, the media keys
  and Omarchy's own bar media module (which lists org.mpris.MediaPlayer2 players)
  can read what is playing and drive it: play/pause, next/previous, absolute seek,
  volume, shuffle, repeat and OpenUri. Verified on a live session — `playerctl -l`
  lists huruwave, OpenUri through the bus starts playback, and Position and
  mpris:length come back from mpv's own clock.
- Volume, the catalog the search box points at, shuffle, repeat and the window's
  size are remembered in ~/.local/state/huruwave/state.json (one JSON document,
  clamped on load). ~/.config/huruwave/config.toml stays read-only: it holds
  cookies_from, which is credential-adjacent.
- One window, one engine. Player::startEngine() removes
  ${XDG_RUNTIME_DIR}/huruwave-mpv.sock unconditionally, so a second launch used to
  unlink the socket of the instance the user was listening to — and so did every
  headless `--search`, which also started mpv for a query it never played. A second
  launch now asks the running instance to come forward and exits 0, and the
  headless paths never construct Player at all (verified: three provider searches,
  zero mpv processes).
- The window is legible and drivable. The header could not fit its children: the
  status Text was the row's only fillWidth item, so Qt squeezed it to ZERO pixels —
  "searching…", "nothing found", the playable counts and every provider error were
  never displayed — while the fixed search field was laid out past the column edge
  and under the now-playing panel (357 px past it at 941 px width). The header is
  two strips now, the field is bounded 150..280 px, the provider selector moved to
  the sidebar and the minimum window width is 1140, which is what three columns
  need. Measured by rendering the real window at 1140, 1180 and 1300.
- Secondary text used theme.muted, a hairline colour: 2.05:1 on Tokyo Night and
  below WCAG AA on 21 of the 24 shipped Omarchy themes. The theme now DERIVES a
  readable secondary from its own colours — the dimmest foreground blend that still
  clears 4.5:1 against that theme's background (4.50-4.59:1 measured across six very
  different themes, light ones included) — and every label uses it.
- Transport controls had no hit area (8-14 px glyphs) and no volume control: 34 px
  targets with hover blocks, a draggable volume bar, mute on the readout, and
  M / + / - on the keyboard. Rows right-click for play next, add to the queue and
  its catalog page; a queue row right-clicks to be removed; the playing row is kept
  in view; the rail's highlight can no longer disagree with the window.
- yt-dlp's stderr was appended to its stdout and parsed as track rows, and `NA`
  reached the UI as text (an artist called "NA", a duration printing "NA"); the two
  channels are separate now and NA means absence. YtMusic and AppleMusic had no
  transfer timeout (SoundCloud did), so a stalled connection hung the search
  forever; both take 15 s and supersede a running request rather than answering
  "still working on …".
- Apple rows are identified as Apple by the row's own source, not by
  "AudioPreview" inside a URL; the sidebar's cookie colour is a bool from C++
  instead of a search of the translated status string for "signed in";
  `visible:` bindings were made strictly boolean (Qt logged "Unable to assign
  [undefined] to bool" whenever a row lacked a field).
- The QML no longer reaches nine root context properties: they are registered
  singletons in the module, and the command line's six values are one typed
  Startup object.
- hyprctl was polled every 5 s forever for a window radius nothing used; it is read
  once and on theme change, and the radius is applied to rows and artwork.
- main() reports QML load failures and warnings — a window that failed to load
  exited 1 in complete silence — and gained --shot/--shot-size/--shot-delay: the
  real window, rendered offscreen. bin/test renders one after the suite, so a QML
  error now fails the tests.
- Five more unit tests (20 in total): the derived secondary's contrast and the WCAG
  ratio itself, the state round trip with clamping and a corrupt document, the
  yt-dlp row parser including NA and a warning line, the MPRIS metadata keys, and
  provider normalisation.
* Tue Dec 08 2026 wegweg7979 <diode-crumble-0h@icloud.com> - 0.2.3-1
- SoundCloud is a search source beside YouTube Music and Apple Music. Search goes
  through SoundCloud's own api-v2: the client_id it needs is not issued to anyone
  (it is printed in one of soundcloud.com's JavaScript bundles), so it is read from
  there, cached a week in ~/.cache/huruwave/soundcloud-client-id, and re-read once
  if SoundCloud refuses it. A cold search costs that one crawl (~6 MB, ~0.7 s); a
  warm one is a single request.
- Playback is the same engine as every other source: the row's permalink goes to
  mpv, whose yt-dlp hook resolves it to SoundCloud's HLS stream (verified: real
  titles and durations, 44100 Hz stereo, first audio in 1-2 s, full tracks).
- Not every SoundCloud track can play. Licensed label uploads are served as DRM
  (cbc-/ctr-encrypted-hls) and yt-dlp refuses them with "This video is DRM
  protected"; measured on an artist's own verified upload versus a fan re-upload of
  the same song. The search reply already carries the transcoding list, so such a
  row is marked unplayable at parse time: it shows an arrow instead of a number and
  opens its soundcloud.com page in the browser, so the queue can never take a track
  that would stall it. The status line reports the split ("N tracks from SoundCloud
  · M playable in-app") rather than promising audio it cannot deliver.
- `--provider soundcloud` selects it on the command line, including
  `--no-window --json` for scripts.
* Sat Nov 21 2026 wegweg7979 <diode-crumble-0h@icloud.com> - 0.2.2-1
- The spectrum analyser now follows audio the user can SEE. While the Apple DRM
  surface is open it fills the window, so the bars — and cava with them — were
  repainting a window nobody can see: measured on studiobox2, that state held the
  GPU's render engine at ~28% with playback stopped and cost cava 3.3% of a core
  for nothing. With the surface up the analyser stays off and the synthetic
  fallback is suppressed with it; closing the surface brings it back.
- cava's frames arrive at 15/s in 16 bars rather than 30/s in 24: an analyser frame
  is a Qt Quick repaint of the whole window, and it is the only continuous render
  load the app itself creates. The fallback animation and the panel's bar count
  follow the same numbers so the panel looks unchanged.
* Sat Nov 21 2026 wegweg7979 <diode-crumble-0h@icloud.com> - 0.2.1-1
- The QML is compiled into the binary at build time (qt_add_qml_module /
  qmlcachegen) instead of being compiled at the first run. Qt caches
  runtime-compiled QML in ~/.cache/<org>/huruwave/qmlcache, keyed by the document
  URL, and it reused a unit an EARLIER build of the app had written: after
  updating to 0.2.0 the Now-Playing panel still drew the pre-0.2.0 line ("the full
  track opens in your browser" instead of the F line) and the Apple DRM surface
  looked absent, while the same binary reported it could play full tracks
  in-window. A unit shipped inside the binary is never resolved through that
  cache.
- src/resources.qrc is gone: the QML module owns the file list.
* Fri Nov 20 2026 wegweg7979 <diode-crumble-0h@icloud.com> - 0.2.0-1
- Full Apple Music tracks now play in-window: a QtWebEngine surface
  (HURUWAVE_APPLE_WEB, on in the package) shows Apple's own web player, using a
  Widevine CDM and an Apple session borrowed per-user from the browser that
  already has them. Neither is shipped. Apple's own sign-in does not work in an
  embedded browser on this Qt, so the surface never tries it.
- New: huruwave-apple-session (borrow the session), --widevine-status (what this
  build and machine have) and --apple-web (open a track in the surface); F opens
  the full track of a preview; the spectrum analyser follows the web surface too.
- Requires qt6-qtwebengine, which is what makes the surface possible.
* Fri Nov 20 2026 wegweg7979 <diode-crumble-0h@icloud.com> - 0.1.0-1
- First release: YouTube Music search and playlists, the Apple Music catalog with
  its 30-second previews, the local library, cava-backed spectrum bars, and the
  headless commands (--search / --playlist / --cookies-status).
