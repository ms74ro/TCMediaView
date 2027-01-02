# Changelog
Version numbers are those of the viewer (`MediaView.wlx64`); the column plugin (`MediaView.wdx64`) has its own and is mentioned when it changes.

## 1.2.1 - 2027-01-02
- Updated libmpv to the build 2027-01-02-d24e7fb002 (was 2026-12-29-58b912f0c0)

## 1.2.0 - 2027-01-02
- New option in the right-click menu: "Remember window size" (F3 only, off by default). Media files open with the size, position and maximized state their window had when last closed; other files keep the size set in Total Commander.
- Fixed: with the right-click menu open, the arrow keys and Enter went to the player instead of the menu

## 1.1.3 - 2027-01-02
- Both plugins carry version information, so plugin managers can show it (columns 1.0.1)

## 1.1.2 - 2027-01-02
- Technical info panel: drag its left edge to resize it (the width is remembered), double-click the edge for the default width
- Long values, such as file names and subtitle descriptions, wrap instead of being cut
- Scroll bar when the information does not fit

## 1.1.1 - 2026-12-30
- Fixed: "Close window when finished" did not work in Double Commander; there it closes after the current file
- README: manual installation in Double Commander

## 1.1.0 - 2026-12-30
First public release.
- Viewer for F3 / Ctrl+Q: practically any audio or video format through libmpv, GPU decoding, subtitles, audio tracks, chapters, waveform, cover art, technical info, full screen
- "Close window when finished" in the right-click menu (F3 only, off by default)
- Column plugin 1.0.0: duration, resolution, codecs, bitrate, languages and tags
