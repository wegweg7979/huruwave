# huruwave

![huruwave](assets/huruwave-wordmark.png)

An Omarchy-native music player: YouTube Music, Apple Music, SoundCloud and local
files in one window that follows the desktop theme.

![huruwave playing a track](docs/screenshot.png)



## Running it

```bash
bin/build        # cmake + make into build/huruwave
bin/test         # the Qt Test binary, offscreen
./build/huruwave # the player

./build/huruwave --search "boards of canada"                        # open with results
./build/huruwave --search "aphex twin" --provider apple             # search Apple Music
./build/huruwave --search "aphex twin" --provider soundcloud        # search SoundCloud
./build/huruwave --search "aphex twin" --no-window --json           # headless, for scripts
./build/huruwave --search "aphex twin" --provider apple --no-window # headless, Apple
./build/huruwave --search "aphex twin" --provider soundcloud --no-window --json
./build/huruwave --playlist LM                                      # your Liked Music
./build/huruwave --cookies-status                                   # is the session real?
./build/huruwave --widevine-status                                  # can it play full Apple tracks?
./build/huruwave --apple-web 'https://music.apple.com/gb/album/...?i=...'  # full track, in-window
./build/huruwave --milkdrop                                          # open the visualizer window
./build/huruwave ~/Music/track.flac                                 # play a local file
./build/huruwave https://music.youtube.com/watch?v=4CE29HLQSnk      # play a URL

QT_QPA_PLATFORM=offscreen ./build/huruwave --shot /tmp/window.png   # render the window and exit
./build/huruwave --version                                          # 0.4.5
```

`bin/build` writes into `build/`. On Hurunagus it is already installed from its own
COPR (`wegweg7979/huruwave`) and cava ships in the image, so there is nothing to
build there — just run `huruwave`.

`bin/build` also builds in a container when the host has no Qt6 development files
(the image ships the runtime, not the `-devel` packages): it runs the same script
inside `ghcr.io/wegweg7979/hurunagus-hyprland:latest` and mounts the checkout at the
same path, so the build directory stays valid either way. `bin/test` runs the unit
tests and then renders the window offscreen — a QML error makes the app exit 1
silently, and that smoke render is what catches it.

## Shortcuts

| Key | Action |
|---|---|
| `Space` | play / pause |
| `←` `→` | seek 5 seconds |
| `Ctrl` + `←` `→` | previous / next track |
| `↑` `↓` | move through the list |
| `Enter` | play the selected row |
| `Ctrl` + `L` | jump to the search box |
| `M` | mute / unmute |
| `+` `-` | volume up / down |
| Click a row | play it, and load that list as the queue |
| Right-click a row | play next, add to the queue, open its page |
| Middle-click the queue count | empty the queue |
| `F` | the full track of an Apple preview, in-window (needs the DRM surface) |
| `V` | the Milkdrop visualizer, in its own window |
| Drop files | queue local files |
| `?` | the shortcut list |
| `Ctrl` + `Q` | quit |

Which catalog the search box talks to is picked in the sidebar (`SEARCH IN`), and
the same rail says whether the app found a usable YouTube Music session.

Apple Music search goes through the catalog API `music.apple.com` itself calls
(`amp-api.music.apple.com`), with the web player's own developer token: it is read
out of the player's JavaScript bundle on first use and cached in
`~/.cache/huruwave/apple-devtoken.json` (owner-only) until shortly before it
expires. No Apple account is needed for that, and no MusicKit key. What plays is
still the 30-second preview; the full track needs the DRM surface (`F`). A session
found by `bin/apple-session` picks the storefront (its `geo` cookie) and travels
with the calls. If the bundle ever stops yielding a token the provider falls back
to the older iTunes Search API and the status line says `iTunes fallback`.


Album art shown in the screenshot comes from Apple's catalog artwork
(`is1-ssl.mzstatic.com`), the same URLs the search results use.

## Milkdrop (the visualizer window)

`V`, or `viz` in the transport bar, opens a second window that runs Milkdrop
presets through [projectM], reacting to what is playing. In that window:

| Key | Action |
|---|---|
| `N` / `P` | next / previous preset |
| Click | next preset |
| `F11` | full screen (also the compositor's own fullscreen key) |
| `Space` | play / pause |
| `Esc` | leave full screen, then close the window |

The window reopens full screen if that is how you left it.

The audio comes from the output device, not from mpv: `parec` records the default
sink's `.monitor` — the same source cava reads for the panel bars — so the presets
follow whatever the machine is making sound with, which includes the Apple DRM
surface. The capture runs only while the window is open.

It is built with Fedora's `libprojectM` (3.1.x, the pre-4.0 C++ API) and named
`HURUWAVE_MILKDROP`, ON in the package. A plain `bin/build` also needs
`libprojectM-devel`; without it, build with `-DHURUWAVE_MILKDROP=OFF` and the app
runs exactly as before, minus the visualizer.

[projectM]: https://github.com/projectM-visualizer/projectm

## SoundCloud

Searching SoundCloud needs no account: the API's `client_id` is read from
soundcloud.com's own JavaScript bundle once and cached in
`~/.cache/huruwave/soundcloud-client-id`, then reused for a week (it rotates, so a
refused request re-reads it once).

Playback goes through the same engine as everything else — mpv with yt-dlp
resolving the permalink. **Not every track plays**: licensed label uploads are
served as DRM (`cbc-encrypted-hls`) and yt-dlp refuses them, so such a row carries
no play URL, shows ↗ instead of a number, and opens the track's soundcloud.com page
in your browser. The status line says how many of the results are playable in-app.

## The desktop's own controls (MPRIS)

huruwave publishes `org.mpris.MediaPlayer2.huruwave` on the session bus, so
everything that speaks the one standard media interface can see and drive it:
`playerctl`, the media keys, and the Omarchy bar's media module (which lists players
through playerctl). Playing, pausing, next/previous, `SetPosition`, volume, shuffle,
repeat and `OpenUri` all land on the same functions the window's own buttons call,
and the title/artist/album/artwork/position it reports come from the entry that is
actually loaded.

The interface is only published when there is a session bus; a box without one loses
nothing else.

## Radio, albums, paging

When a YouTube Music queue runs out, huruwave fetches that track's radio
(RDAMVM) and keeps playing instead of stopping dead; right-click a YouTube
Music row for "Play radio from here" to tack a radio onto the queue at once.
Apple rows carry their album id and YouTube Music album search results carry a
playlist id: right-click → "Open album" (or just click an album row) loads the
album in-app. Apple and SoundCloud searches page with "LOAD MORE RESULTS" at
the foot of the list; YouTube Music pages by continuation token, which is not
wired yet, so its footer simply does not offer it.

Previous behaves like a grown-up player: a few seconds in it restarts the
track, at the start it goes back (through your actual play history under
shuffle). Manual Next/Previous are never swallowed by repeat-one — that mode
applies to natural end-of-track only. Space/Play also resume a restored or
finished queue instead of cycling pause on an idle engine.

## What it remembers

Volume, the catalog the search box points at, shuffle, repeat, the window's
size and placement (including maximized), and the queue itself with the
current entry are kept in `~/.local/state/huruwave/state.json` (one JSON
document, rewritten debounced). A restarted huruwave restores the queue
paused — press Space to resume where you left off. `~/.config/huruwave/config.toml`
stays read-only on purpose: it holds `cookies_from`, which is credential-adjacent,
and nothing there is ever written. The sidebar's REFRESH SESSION re-reads the
cookie source (and opening the Apple panel re-reads the borrowed Apple jar),
so signing in in your browser takes effect without a restart.

A second launch (the desktop entry, a file manager, `huruwave <url>`) does not open a
second window and does not disturb the first: it asks the running instance to come
forward, hands it any files/query/playlist/Apple URL it was launched with, and
exits. Without that, the second instance would remove
`${XDG_RUNTIME_DIR}/huruwave-mpv.sock` out from under the player you are listening
to. The headless paths (`--search`, `--playlist`, `--cookies-status`) never start mpv
at all.

## License

MIT.
