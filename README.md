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
./build/huruwave ~/Music/track.flac                                 # play a local file
./build/huruwave https://music.youtube.com/watch?v=4CE29HLQSnk      # play a URL
```

`bin/build` writes into `build/`. On Hurunagus it is already installed from its own
COPR (`wegweg7979/huruwave`) and cava ships in the image, so there is nothing to
build there — just run `huruwave`.

## Shortcuts

| Key | Action |
|---|---|
| `Space` | play / pause |
| `←` `→` | seek 5 seconds |
| `Ctrl` + `←` `→` | previous / next track |
| `Ctrl` + `L` | jump to the search box |
| Click a row | play it, and load that list as the queue |
| `F` | the full track of an Apple preview, in-window (needs the DRM surface) |
| Drop files | queue local files |
| `?` | the shortcut list |
| `Ctrl` + `Q` | quit |


Album art shown in the screenshot comes from Apple's catalog artwork
(`is1-ssl.mzstatic.com`), the same URLs the search results use.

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

## License

MIT.
