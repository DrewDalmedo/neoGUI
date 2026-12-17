/* MPack as neoGUI builds it. Include this, never mpack.h itself.

   Neovim sends buffer, window and tabpage handles as msgpack extension
   types, which MPack only reads when MPACK_EXTENSIONS is set. The setting
   changes MPack's types, so the library and every file that uses it must
   agree; this header and neogui_mpack.c are the one place it is set. */
#ifndef NEOGUI_MPACK_H
#define NEOGUI_MPACK_H

#ifndef MPACK_EXTENSIONS
#define MPACK_EXTENSIONS 1
#endif
#include "mpack.h"

#endif
