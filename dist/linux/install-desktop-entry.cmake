# Run by `cmake --install`: installs the desktop entry. It names the program
# by its full path, quoted, unless the prefix is one whose bin folder is in
# every desktop session's PATH. The prefix is the one given when installing,
# so this is worked out then. CMakeLists.txt sets the NEOGUI_ variables.
if(CMAKE_INSTALL_PREFIX STREQUAL "/usr" OR CMAKE_INSTALL_PREFIX STREQUAL "/usr/local")
  set(neogui_exec "neogui")
else()
  set(neogui_bindir "${NEOGUI_INSTALL_BINDIR}")
  if(NOT IS_ABSOLUTE "${neogui_bindir}")
    set(neogui_bindir "${CMAKE_INSTALL_PREFIX}/${neogui_bindir}")
  endif()
  if(neogui_bindir MATCHES "[\"`$\\\\]")
    message(FATAL_ERROR "The desktop entry cannot name a folder with \" ` $ or \\ in it: ${neogui_bindir}")
  endif()
  set(neogui_exec "\"${neogui_bindir}/neogui\"")
endif()

file(READ "${NEOGUI_DESKTOP_ENTRY}" neogui_entry)
string(REGEX REPLACE "\nExec=neogui " "\nExec=${neogui_exec} " neogui_entry "${neogui_entry}")

set(neogui_dir "${NEOGUI_INSTALL_DATADIR}/applications")
if(NOT IS_ABSOLUTE "${neogui_dir}")
  set(neogui_dir "${CMAKE_INSTALL_PREFIX}/${neogui_dir}")
endif()
get_filename_component(neogui_name "${NEOGUI_DESKTOP_ENTRY}" NAME)
set(neogui_file "$ENV{DESTDIR}${neogui_dir}/${neogui_name}")
message(STATUS "Installing: ${neogui_file}")
file(MAKE_DIRECTORY "$ENV{DESTDIR}${neogui_dir}")
file(WRITE "${neogui_file}" "${neogui_entry}")
list(APPEND CMAKE_INSTALL_MANIFEST_FILES "${neogui_file}")
