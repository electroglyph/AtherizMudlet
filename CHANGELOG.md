# AtherizMudlet changelog

This changelog tracks changes made in the AtherizMudlet fork.

## 5.2.5 (2026-12-10)

### Changed

- Speed up Atheriz map redraws by reusing glyph outlines between repaints.

## 5.2.4 (2026-12-10)

### Fixed

- Eliminate seams between adjoining Kreative Square glyphs in the Atheriz map, including at fractional display scaling. Use the bundled font’s glyphs when Qt would otherwise substitute emoji.

## 5.2.3 (2026-12-10)

### Fixed

- Show an inline hint for the first matching server command as you type. Press Tab or Right Arrow to accept the hint. Enter sends only the text in the input.

## 5.2.2 (2026-12-10)

### Added

- Tab completes the first word of a command using suggestions from Atheriz server 0.59.0.2 or newer over GMCP. Existing argument completion still works.

### Fixed

- Skip recompiling Qt resources and relinking when the build ID and translations are unchanged.

## 5.2.1 (2026-12-10)

### Fixed

- Keep typing visible at the Telnet welcome screen. With Atheriz server 0.59.0.1 and GMCP enabled, the server tells AtherizMudlet which submitted commands to omit from the transcript and command history, including `connect`.

## 5.2.0 (2026-12-10)

### Added

- A native, output-only Atheriz map terminal beside the game transcript. Drag the vertical divider to resize both panes. Mudlet remembers the divider position per profile, and the command line stays below both panes.
- `Atheriz.Map 1` support over the existing Telnet GMCP connection. The client receives map frames, player positions, legends, and highlights, and reports the map pane’s dimensions and screen reader state. The pane follows the game’s `map` toggle and hides in screen reader mode. Map GMCP messages remain available to Lua scripts.
- ANSI-colored terrain, layered room and player glyphs, persistent map highlights, and an area legend. The map centers small frames and crops larger ones around the player. The bundled Kreative Square font includes its Open Font License.
- Functional tests for Telnet negotiation, fragmented GMCP frames, Lua delivery, divider dragging and persistence, overlay replacement, highlight persistence during movement, and screen reader mode.

### Changed

- Renamed the desktop application to AtherizMudlet. The executable is still called `mudlet`.

### Fixed

- Matched the web client’s marker palette, default foreground colors after ANSI resets, and color ordering for overlapping legend entries. Marker symbols that contain multiple Unicode code points fall back to `?`. Added a rendering regression test.

### Development

- Documented the fork’s features and connection requirements in the README.
- Added a local, ignored `build.sh` that builds the Linux executable at `build/mudlet`. Build output and the local `atheriz.md` plan are ignored.
- Removed the fork’s AI-assisted commit trailer and sign-off requirements from the contributor instructions.

### Server compatibility

- Atheriz server 0.59.0.0 suppresses local echo for Telnet login commands, including `connect`, using standard Telnet ECHO negotiation. Normal command echo resumes after login.
