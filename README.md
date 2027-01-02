# ms74ro.MediaView - Total Commander audio/video plugins (64-bit)

- **MediaView.wlx64** - Lister viewer (F3 / Ctrl+Q): plays practically any audio or video file through libmpv, with GPU decoding.
- **MediaView.wdx64** - content plugin: duration, resolution, codecs, bitrate, languages, tags as columns, tooltips, search and rename fields.

## Install
1. Open `ms74ro.MediaView_v1.2.1.zip` in Total Commander and confirm the installation.
2. If another multimedia plugin (e.g. mmedia) is installed: Configuration -> Options -> Plugins -> Lister plugins -> Configure, and move MediaView **above** it.
3. Optional columns: open `ms74ro.MediaViewColumns_v1.0.1.zip` the same way. It uses the `libmpv-2.dll` of the viewer
   (`Plugins\wlx\MediaView`), so install the viewer first, or copy that DLL next to `MediaView.wdx64`.

## Double Commander
The plugins also work with Double Commander (64-bit, Windows; tested with 1.2.12). It does not install them from the zip, so this is done by hand:

1. In the Double Commander folder create `plugins\wlx\MediaView` and extract the contents of `ms74ro.MediaView_v*.zip` there.
2. Configuration -> Options -> Plugins -> **Viewer plugins**: add `plugins\wlx\MediaView\MediaView.wlx64`.
3. Move MediaView **above** the bundled `wmp` plugin, which otherwise opens MP3, MP4, AVI, WMA, WMV and WAV files.
4. Optional columns: extract `ms74ro.MediaViewColumns_v*.zip` into `plugins\wdx\MediaView`, add `MediaView.wdx64` under **Content plugins**,
   then add the fields in Options -> Columns -> Custom columns.

Unlike Total Commander, the F3 viewer of Double Commander goes on to the next file of the folder at the end, and starts over after the last one.
With "Close window when finished" it closes after the current file.

Double Commander remembers the last viewer size by itself, so there "Remember window size" is hardly needed.
## Setting up the columns
The column plugin only makes new information available; the file panel looks the same until you choose what to show. This is done once:

1. Right-click the column header of a file panel (Name, Ext, Size ...) and choose **Configure custom columns**.
2. Click **New** and give the view a name, e.g. `Media`.
3. Click **Add column**. At the column contents click **+**, choose `mediaview`, then the field you want.
4. Repeat for every column and confirm with OK.

Then open a folder with videos or music, right-click the column header again and choose `Media`:

| Name | Duration | Resolution | Video codec | Audio codec |
|---|---|---|---|---|
| film.mkv | 1:52:10 | 1920x1080 | H.264 (AVC) | AAC |
| song.mp3 | 0:03:00 | | | MP3 |

Click a column header to sort by it, e.g. by duration.

A good start: `Duration`, `Resolution`, `Video codec`, `Audio codec`, `Bitrate (kbps)`; for music also `Artist`, `Title`, `Album`.

All fields: `Duration`, `Duration (seconds)`, `Resolution`, `Width`, `Height`, `FPS`, `Video codec`, `Audio codec`, `Channels`, `Sample rate (Hz)`,
`Bitrate (kbps)`, `Audio languages`, `Subtitle languages`, `Audio tracks`, `Title`, `Artist`, `Album`, `Track`, `Year`, `Genre`, `Container`.

If you only want the viewer (F3 / Ctrl+Q), you do not need the column plugin.

## Keyboard (F3 Lister and full screen; in Quick View use the mouse)
| Key | Action |
|---|---|
| Space | play / pause |
| Left / Right | 5 s (Shift: 1 s, Ctrl: 60 s) |
| Up / Down, wheel | volume |
| PgUp / PgDn | previous / next chapter (60 s without chapters) |
| `,` / `.` | frame back / forward |
| `[` / `]`, Backspace | speed, normal speed |
| F, Enter, F11, double-click | full screen (Esc leaves it) |
| I | technical info |
| A / S | next audio track / subtitle |
| C | save frame as PNG to Pictures\MediaView |
| M / L | mute / repeat |
| N, P, Esc ... | passed to Lister |

Right-click opens a menu with everything, incl. loading a subtitle file and "Autoplay in Quick View" (off by default).
"Close window when finished" (F3 only, off by default) closes Lister at the end; with several files selected it closes after the last one.
Drag the left edge of the technical info panel to resize it, double-click the edge for the default width; the wheel or the thin bar on its right scrolls it.
"Remember window size" (F3 only, off by default) opens media files with the size and position their window had when last closed; other files keep the size set in Total Commander.
Settings are kept in `MediaView.ini`, next to Total Commander's `lsplugin.ini`.
The interface is Romanian on a Romanian Windows, English otherwise.

## Notes
- Playlists and files that reference other files or URLs are not followed.
- `.ts` files are opened only if they really are transport streams (not TypeScript).
- Columns never trigger the download of online-only cloud files.

## Build
Needs Visual Studio 2022. libmpv is not in the repository: extract the LGPL dev build `mpv-dev-lgpl-x86_64-20270102-git-d24e7fb002.7z`
from [zhongfly/mpv-winbuild](https://github.com/zhongfly/mpv-winbuild/releases) into `third_party\libmpv`, then run `build.bat`. `pack.ps1` makes the zips, `tests\build_tests.bat` the test hosts.

## Changelog
See [CHANGELOG.md](https://github.com/ms74ro/TCMediaView/blob/main/CHANGELOG.md).

## License
MIT (see `LICENSE`). libmpv is LGPL 2.1 or later, see `THIRD-PARTY.md`.
