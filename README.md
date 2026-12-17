# neoGUI

Performant Neovim GUI: a small native window for Neovim, written in C11
with SDL3, FreeType and HarfBuzz. It draws Neovim's grid and nothing else:
no animations, no redraw unless Neovim says the screen changed, and no CPU
used while nothing happens.

Status: early. Neovim's grid, highlights, cursor shapes, keyboard, mouse,
resizing, guifont with fallback fonts, ligatures and display scaling work;
see [What is not done yet](#what-is-not-done-yet).

Runs on Windows 10 and 11, macOS and Linux, with Neovim 0.10 or newer.

## Using it

```
neogui [options] [--] [nvim arguments]
```

| Option | |
|---|---|
| `--nvim PATH` | The Neovim to start. Also `$NEOGUI_NVIM`; otherwise `nvim` on the `PATH`. |
| `--server ADDRESS` | Attach to a Neovim that is already running (`nvim --listen`): a socket path, a named pipe, or `host:port`. Closing the window leaves that Neovim running. |
| `--geometry COLSxROWS` | The window's first size in cells; 100x30 if not given. |
| `--vsync` | Wait for the display when showing a frame. |
| `--stats` | Log how long each frame takes, and the time from input to the frame that shows it. |
| `--log-events` | Log the redraw events Neovim sends. |

Every other argument, and everything after `--`, goes to Neovim:
`neogui -- -u NONE file.txt`.

Closing the window runs `:confirm qa`, so Neovim asks about unsaved changes.

### Settings

They are set in Neovim, in `init.lua` or at any time:

```lua
vim.o.guifont = "JetBrains Mono,Noto Sans Mono CJK SC:h13"  -- fonts in order, then :h size
vim.o.linespace = 2                 -- extra pixels between lines
vim.g.neogui_scale = 1.25           -- on top of the display's own scale
vim.g.neogui_ligatures = false      -- on by default
```

- `guifont` names fonts as the system knows them (fontconfig on Linux,
  DirectWrite on Windows). Characters the first font lacks come from the
  next one that has them, then from a font the system suggests. `_` may
  stand for a space, `:b` and `:i` make every font bold or italic, and
  names that are not found are skipped. Neovim's default guifont
  (`Source Code Pro,DejaVu Sans Mono,Courier New,monospace`) is a list of
  this kind.
- `neogui_scale` multiplies the display's scale, so text keeps its size
  when the window moves between monitors and can still be made larger or
  smaller. It may be 0.25 to 8.

## Building

### With sadl

[sadl](https://github.com/DrewDalmedo/build-tool) builds neoGUI from
`Sadl.toml`, fetching and building SDL3 and SDL_ttf (whose FreeType and
HarfBuzz neoGUI uses) itself:

```
sadl build             # target/<platform>/debug/neogui
sadl run -- file.txt   # build, then start
sadl build --release
```

neoGUI needs a sadl that gives apps SDL_ttf's FreeType and HarfBuzz
headers; for now that is the `claude/funny-pascal-xb281a` branch.

### With CMake

The CMake build makes the same program without sadl, and is the build to
use against the system's own libraries. By default it builds SDL3,
FreeType and HarfBuzz from submodules and links them in statically, as
releases are made:

```
git submodule update --init
git -C external/SDL_ttf submodule update --init external/freetype external/harfbuzz
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build
```

| Option | Default | |
|---|---|---|
| `NEOGUI_VENDORED` | `ON` | Build SDL3, FreeType and HarfBuzz from `external/` and link them statically. `OFF` uses the system's FreeType 2.13.2+ and HarfBuzz 8.4.0+ (found with pkg-config, or CMake's own packages where there is no pkg-config) and SDL3 3.2.4+. |
| `NEOGUI_VENDORED_SDL3` | `OFF` | With `NEOGUI_VENDORED=OFF`: build SDL3 from `external/SDL` all the same, for systems without SDL3 packages. |
| `NEOGUI_TESTS` | `ON` | Build the unit tests. |
| `NEOGUI_WERROR` | `OFF` | Treat compiler warnings as errors. |

On Linux, fontconfig is loaded while neoGUI runs, so building needs no
fontconfig headers; without fontconfig, fonts are found by scanning the
usual font folders.

## Installing on Linux

Installed, neoGUI is in the desktop's list of apps with its icon, the
running window shows that icon, and text files can be opened with it. It
needs Neovim 0.10 or newer in the `PATH`.

From a sadl build, `dist/linux/install.sh` installs it for you alone, in
`~/.local`, or with `--prefix` for everyone:

```
sadl build --release
dist/linux/install.sh                              # ~/.local, no root needed
sudo dist/linux/install.sh --prefix /usr/local     # or for everyone
dist/linux/install.sh --uninstall                  # same --prefix as before
```

From a CMake build, `cmake --install build` installs the same files, under
`/usr/local` unless `--prefix` says otherwise.

`dist/linux/package.sh` makes a `.deb` and an `.rpm` in `target/package/`
with [nFPM](https://nfpm.goreleaser.com), from a sadl build or, with
`--binary`, any other. A package asks for the C library the program was
built against or newer, so build it on the oldest system it is for.

```
dist/linux/package.sh
sudo apt install ./target/package/neogui_0.1.0-1_amd64.deb
```

The files are in `dist/linux/`: the desktop entry, the icon (drawn from
`assets/logo/neogui-icon.svg`, with its PNG sizes made by `render-icons.sh`)
and the AppStream description that software centres show. All are named
`io.github.drewdalmedo.neogui`, the app id in `Sadl.toml`, which the window
also gives the desktop to find them by.

## What is not done yet

- Colour emoji need a FreeType built with PNG support. The FreeType that
  SDL_ttf bundles, used by sadl builds and `NEOGUI_VENDORED=ON`, has none,
  so there emoji are drawn from a font with plain glyphs. Builds against a
  system FreeType (`NEOGUI_VENDORED=OFF`) draw them in colour. On Windows,
  Segoe UI Emoji draws in colour either way.
- On macOS, fonts are found by scanning the font folders; looking them up
  through CoreText is still to come.
- Text an input method is composing is drawn at the cursor, but has not
  been tried with a real input method yet.
- Still to come: an icon in the program itself for Windows and macOS,
  `--server` tried on Windows, CI, and a Windows installer.

## License

MIT; see [LICENSE](LICENSE). The libraries neoGUI includes are listed in
[THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
