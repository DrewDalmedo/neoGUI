# Changelog

What changes in each neoGUI release. Versions follow
[Semantic Versioning](https://semver.org); before 1.0, a minor version may
change how neoGUI is used or built.

## 0.1.0 (2026-12-17)

The first release.

- Neovim in a window of its own through Neovim's `ext_linegrid` interface:
  the grid, highlights with true colour, bold, italic, underline,
  undercurl, double underline and strikethrough, cursor shapes, the window
  title, and the mouse pointer hiding while typing.
- The keyboard, and the mouse: clicks, drags and the wheel, with
  modifiers. Text an input method is composing is drawn at the cursor,
  though this has not been tried with a real input method yet.
- Drawing only when Neovim has finished a change, and no CPU used while
  nothing happens.
- `guifont` with a list of fonts in order, `:h` sizes, `:b` and `:i`,
  characters a font lacks taken from the next font or one the system
  suggests, and ligatures, which `g:neogui_ligatures` turns off.
- Sharp text at every display scale, on each monitor, and `g:neogui_scale`
  on top of it.
- `--server` attaches to a Neovim that is already running.
- Under GNOME on Wayland, the title bar follows the system's dark or light
  style.
- On Linux, an app entry with neoGUI's icon, opening text files, and
  `dist/linux/install.sh`, `cmake --install` and `.deb` and `.rpm` packages
  that install it.
- Builds with sadl, and with CMake either statically or against the
  system's SDL3, FreeType and HarfBuzz.

neoGUI 0.1.0 has been used on Linux. It builds for Windows, but has not
been tried there yet, and has not been built for macOS.
