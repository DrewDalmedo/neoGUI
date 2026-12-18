# Contributing to neoGUI

Bug reports, fixes and improvements are welcome.

## Reporting a bug

Open an issue on GitHub with:

- `neogui --version` and `nvim --version`;
- the system, and on Linux the desktop and whether it runs on X11 or
  Wayland (`echo $XDG_SESSION_TYPE`);
- what you did, what you expected, and what happened instead, with the
  smallest configuration that shows it (`neogui -- --clean` starts Neovim
  without yours);
- for a drawing problem, a screenshot, and if you can, the output of
  `neogui --log-events`.

## Before a larger change

neoGUI is meant to stay small: it draws Neovim's grid through
`ext_linegrid` and adds no animations and few settings of its own (see
[What it is, and what it is not](README.md#what-it-is-and-what-it-is-not)).
For a new feature, please open an issue first, so we can agree it fits
before you spend time on it.

## Building and testing

Build with CMake as the [README](README.md#building) shows, with warnings
as errors, and run the tests:

```
cmake -B build -G Ninja -DCMAKE_BUILD_TYPE=Debug -DNEOGUI_WERROR=ON
cmake --build build
ctest --test-dir build --output-on-failure
```

The unit tests are in `tests/tests.c`; they cover the parts that need no
window, such as `guifont`, key notation, UTF-8 and the grid. A change to
those should come with a test there. For the rest, try the change in the
program itself, ideally on both X11 and Wayland when it touches the
window.

## Code

- C11, with no compiler extensions; C++17 only in the Windows font lookup.
- Four spaces, no tabs. A function's opening brace on a line of its own,
  every other one at the end of the line, and braces around every `if`
  and loop body.
- Code for one platform goes in `platform/<system>/src/`, or behind
  SDL's `SDL_PLATFORM_*` macros when it is short.
- Comments say why, not what.
- One change per commit, with a message whose first line says what the
  change does.

By contributing, you agree that your contribution is licensed under
neoGUI's [MIT license](LICENSE).
