# Packaging neoGUI

This is for anyone who builds neoGUI for others: a Linux distribution, a
package repository, or a release of their own. For building it for
yourself, the [README](README.md) is enough.

## The sources

The version is in `Sadl.toml` (`version = "0.1.0"`), and the CMake build
reads it from there, as it does the app id. Each release's changes are in
[CHANGELOG.md](CHANGELOG.md).

neoGUI's own code is in `src/` and `platform/`. Everything else it builds
from is in the repository too:

| Where | What | Needed for |
|---|---|---|
| `third_party/mpack` | MPack 1.1.1 | Every build: always compiled in. |
| `external/SDL` (submodule) | SDL 3.2.30 | Static builds, and `NEOGUI_VENDORED_SDL3=ON`. |
| `external/SDL_ttf` (submodule) | SDL_ttf 3.2.2, for its bundled FreeType 2.13.2 and HarfBuzz 8.5.0 in its own submodules `external/freetype` and `external/harfbuzz` | Static builds. |

`Sadl.lock` holds the exact SDL and SDL_ttf commits that sadl builds with,
and the submodules point at the same ones.

**GitHub's source archives leave submodules out**: the "Download ZIP" button
and the `.tar.gz` and `.zip` files GitHub makes for a tag have empty
`external/` folders. A static build needs a clone made with
`git clone --recurse-submodules` (or `git submodule update --init
--recursive` in an existing one). A build against the system's libraries
needs no submodules at all, so it builds from those archives as they are.
SDL_ttf's other submodules, `plutosvg` and `plutovg`, are not used.

## Two ways to build

Both are CMake builds. sadl, the other build neoGUI has, always builds the
static way.

### Static, as releases are made (the default)

```
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

SDL3, FreeType and HarfBuzz are built from the submodules and linked into
the program. On Linux the result links only to the C library, `libm` and
`libgcc_s`; SDL loads the rest itself while it runs (see [What neoGUI loads
while it runs](#what-neogui-loads-while-it-runs)). With MinGW the build links
with `-static`, and with MSVC it uses the static C runtime, so on Windows
there are no DLLs to ship beside `neogui.exe`.

Building SDL on Linux needs the development packages of the systems it
supports, at least X11's, Wayland's, `libxkbcommon`'s and `libdecor`'s;
SDL's own `external/SDL/docs/README-linux.md` lists them for several
distributions. Without libdecor's, the program has no title
bar under GNOME on Wayland.

### Against the system's libraries

```
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DNEOGUI_VENDORED=OFF -DCMAKE_INSTALL_PREFIX=/usr
cmake --build build
ctest --test-dir build
```

This links to the system's shared SDL3, FreeType and HarfBuzz, which must
be at least these versions:

| Library | Oldest | Found with |
|---|---|---|
| SDL3 | 3.2.4 | Its CMake package (`find_package(SDL3 CONFIG)`); point `CMAKE_PREFIX_PATH` or `SDL3_DIR` at it if it is not where CMake looks. |
| FreeType | 2.13.2 | pkg-config `freetype2` (which calls it 26.1.20), or CMake's `FindFreetype` where there is no pkg-config. |
| HarfBuzz | 8.4.0 | pkg-config `harfbuzz`, or HarfBuzz's CMake package where there is no pkg-config. |

On a system without SDL3 packages, or with one too old (Ubuntu 24.04 has
none), add `-DNEOGUI_VENDORED_SDL3=ON` to build SDL3 from `external/SDL`
and link it in statically while using the system's FreeType and HarfBuzz.

MPack is compiled in either way. neoGUI sets `MPACK_EXTENSIONS`, which
changes MPack's types, so it cannot use an MPack built without it, which is
how systems that package MPack build it.

The build itself needs CMake 3.16 or newer, a C11 compiler, and on Windows
a C++17 compiler for the DirectWrite font lookup. Building needs no
fontconfig headers: see below.

### Options

| Option | Default | |
|---|---|---|
| `NEOGUI_VENDORED` | `ON` | Build SDL3, FreeType and HarfBuzz from `external/` and link them statically. |
| `NEOGUI_VENDORED_SDL3` | `OFF` | With `NEOGUI_VENDORED=OFF`: build SDL3 from `external/SDL` all the same. |
| `NEOGUI_TESTS` | `ON` | Build the unit tests. `ctest` runs them; they need neither a display nor Neovim. |
| `NEOGUI_WERROR` | `OFF` | Treat compiler warnings as errors. |

## What neoGUI loads while it runs

**Neovim 0.10 or newer** is needed to run neoGUI, but not to build it.
neoGUI starts `nvim` from the `PATH`, or the one named by `--nvim` or
`$NEOGUI_NVIM`. A package should depend on Neovim, or at least recommend
it.

On Linux, neoGUI and SDL load these with `dlopen` when they are there, so
they appear neither in the program's `NEEDED` entries nor in tools that
read them, such as `dpkg-shlibdeps`:

| Library | Loaded by | Without it |
|---|---|---|
| fontconfig (`libfontconfig.so.1`) | neoGUI, to find `guifont`'s fonts | Fonts are found by scanning the usual font folders instead. |
| `libdecor-0.so.0` | SDL, under Wayland when the desktop draws no title bars, as GNOME's does not | No title bar or borders under GNOME on Wayland. |
| Wayland: `libwayland-client`, `-cursor`, `-egl`, `libxkbcommon` | SDL | SDL uses X11. |
| X11: `libX11`, `libXext`, `libXcursor`, `libXi`, `libXfixes`, `libXrandr`, `libXss`, `libX11-xcb` | SDL | SDL uses Wayland. |
| OpenGL or OpenGL ES through `libEGL`/`libGL`, or Vulkan | SDL's renderer | SDL falls back to drawing in software. |
| `libdbus-1` | SDL, for the system's dark or light style and the screen saver | The style is unknown, and neoGUI leaves the title bar as it is. |

That list is for a static build. A build against the system's SDL3 loads
the same, as that SDL3's own dependencies.

GTK 3 is never loaded by neoGUI. When libdecor's GTK plugin has loaded it
to draw the title bar, neoGUI tells it whether the system's style is dark
(`gtk-application-prefer-dark-theme`), because libdecor 0.2.2 and older do
not, and their title bar then stays light in dark mode.

The packages that `dist/linux/package.sh` makes depend on the C library
and `libgcc_s`, and recommend Neovim and libdecor; a distribution's own
package should also recommend fontconfig if its base system lacks it.

On Windows, neoGUI uses DirectWrite and Winsock, which are part of Windows
10 and 11.

## Installing

```
DESTDIR="$pkgdir" cmake --install build
```

installs these files under the prefix given when configuring (or with
`cmake --install build --prefix /usr`):

| File | |
|---|---|
| `bin/neogui` | The program. |
| `share/applications/io.github.drewdalmedo.neogui.desktop` | The desktop entry: the app list's entry, and "Open With" for text files. |
| `share/icons/hicolor/scalable/apps/io.github.drewdalmedo.neogui.svg` | The icon. |
| `share/icons/hicolor/<size>/apps/io.github.drewdalmedo.neogui.png` | The icon at 16, 24, 32, 48, 64, 128, 256 and 512 pixels. |
| `share/metainfo/io.github.drewdalmedo.neogui.metainfo.xml` | The AppStream description, for software centres. |
| `share/doc/neogui/` | `LICENSE`, `THIRD-PARTY-NOTICES.md` and `README.md`. |

The desktop and icon files are installed on Linux and other systems with
XDG desktops, not on Windows or macOS.

The desktop entry's `Exec=` names the program as just `neogui` when the
prefix is `/usr` or `/usr/local`, whose `bin` folders are in every desktop
session's `PATH`, and by its full path otherwise. The prefix that counts is
the one given when installing, so when staging into `DESTDIR` give the
final prefix, not the staging folder.

**Keep the app id.** The window tells the desktop that it is
`io.github.drewdalmedo.neogui` (the Wayland app id and the X11 `WM_CLASS`),
and the desktop finds the entry and the icon by that name. A package may
be named anything, but renaming these files would leave the running window
without its icon.

Distribution packages refresh the desktop and icon caches through their
usual triggers. Outside a package, `dist/linux/install.sh` refreshes them
itself; it installs the same files as `cmake --install`, from a sadl build.

Both files can be checked with the usual tools:

```
desktop-file-validate dist/linux/io.github.drewdalmedo.neogui.desktop
appstreamcli validate dist/linux/io.github.drewdalmedo.neogui.metainfo.xml
```

## The .deb and .rpm made here

`dist/linux/package.sh` makes a `.deb` and an `.rpm` with
[nFPM](https://nfpm.goreleaser.com) from a static build, its own (with
sadl) or one given with `--binary`. It refuses to make them if the
AppStream file has no `<release>` for the version in `Sadl.toml`. The
packages ask for the C library version the program was built against or
newer, so make them on the oldest system they are for: a build on Ubuntu
24.04 asks for glibc 2.38.

## Licenses to ship

- [LICENSE](LICENSE): neoGUI's own license, MIT.
- [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md): the licenses of what a
  static build includes: SDL, FreeType, HarfBuzz and MPack, and the code
  under other licenses inside them. A build against the system's libraries
  includes only MPack's code (and SDL's, with `NEOGUI_VENDORED_SDL3=ON`),
  but shipping the whole file does no harm, and `cmake --install` installs
  it either way.

The notices were made from what the Linux program contains. A Windows
release should check what its compiler's runtime adds, since a static
MinGW build includes parts of MinGW-w64's runtime.
