# The CMake build of neoGUI. sadl (see Sadl.toml) is the main build; this
# one builds the same program where sadl is not at hand, and is the build to
# use against the system's own libraries.
#
#   cmake -B build -G Ninja && cmake --build build
#
# By default SDL3, FreeType and HarfBuzz are built from the submodules in
# external/ (git submodule update --init, then the same in external/SDL_ttf
# for external/freetype and external/harfbuzz) and linked in statically,
# which is how releases are made. -DNEOGUI_VENDORED=OFF uses the system's
# FreeType and HarfBuzz, and its SDL3 unless -DNEOGUI_VENDORED_SDL3=ON.
cmake_minimum_required(VERSION 3.16...3.28)

# The version and the app id are kept in Sadl.toml alone.
function(neogui_read_sadl_toml key out)
  file(STRINGS "${CMAKE_CURRENT_SOURCE_DIR}/Sadl.toml" line REGEX "^${key} *= *\"[^\"]+\"" LIMIT_COUNT 1)
  string(REGEX REPLACE "^${key} *= *\"([^\"]+)\".*" "\\1" value "${line}")
  if(value STREQUAL "")
    message(FATAL_ERROR "Sadl.toml has no ${key}.")
  endif()
  set(${out} "${value}" PARENT_SCOPE)
endfunction()
neogui_read_sadl_toml(version neogui_version)
neogui_read_sadl_toml(id NEOGUI_APP_ID)

project(neogui VERSION ${neogui_version} DESCRIPTION "A lean Neovim GUI" LANGUAGES C)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS Sadl.toml)

include(CMakeDependentOption)
include(GNUInstallDirs)

option(NEOGUI_VENDORED "Build SDL3, FreeType and HarfBuzz from external/ and link them statically" ON)
cmake_dependent_option(NEOGUI_VENDORED_SDL3 "Build SDL3 from external/ while using the system's FreeType and HarfBuzz"
                       OFF "NOT NEOGUI_VENDORED" ON)
if(CMAKE_SOURCE_DIR STREQUAL PROJECT_SOURCE_DIR)
  set(neogui_top_level ON)
else()
  set(neogui_top_level OFF)
endif()
option(NEOGUI_TESTS "Build the unit tests" ${neogui_top_level})
option(NEOGUI_WERROR "Treat compiler warnings as errors" OFF)

# The oldest versions neoGUI is built against.
set(NEOGUI_MIN_SDL3 3.2.4)
set(NEOGUI_MIN_FREETYPE 2.13.2)
set(NEOGUI_MIN_FREETYPE_LIBTOOL 26.1.20) # what pkg-config calls FreeType 2.13.2
set(NEOGUI_MIN_HARFBUZZ 8.4.0)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)
if(WIN32)
  enable_language(CXX) # DirectWrite font lookup
  set(CMAKE_CXX_STANDARD 17)
  set(CMAKE_CXX_STANDARD_REQUIRED ON)
  set(CMAKE_CXX_EXTENSIONS OFF)
endif()

if(NEOGUI_VENDORED AND MSVC)
  # One static C runtime for neoGUI and everything linked into it.
  set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
if(NEOGUI_VENDORED AND MINGW)
  # The same with MinGW: no libgcc, libstdc++ or winpthread DLLs to ship.
  add_link_options(-static)
endif()

function(neogui_require_submodule dir)
  if(NOT EXISTS "${PROJECT_SOURCE_DIR}/${dir}/CMakeLists.txt")
    message(FATAL_ERROR
      "${dir} is empty. Fetch the submodules first:\n"
      "  git submodule update --init external/SDL external/SDL_ttf\n"
      "  git -C external/SDL_ttf submodule update --init external/freetype external/harfbuzz\n"
      "or build against the system's libraries with -DNEOGUI_VENDORED=OFF.")
  endif()
endfunction()

# ---- SDL3 ----------------------------------------------------------------------
if(NEOGUI_VENDORED_SDL3)
  neogui_require_submodule(external/SDL)
  set(SDL_SHARED OFF)
  set(SDL_STATIC ON)
  set(SDL_TEST_LIBRARY OFF)
  set(SDL_INSTALL OFF)
  add_subdirectory(external/SDL EXCLUDE_FROM_ALL)
else()
  find_package(SDL3 ${NEOGUI_MIN_SDL3} REQUIRED CONFIG COMPONENTS SDL3)
endif()

# ---- FreeType and HarfBuzz ------------------------------------------------------------
if(NEOGUI_VENDORED)
  # SDL_ttf's own build of the FreeType and HarfBuzz it bundles, as sadl
  # builds them; SDL_ttf itself is not used, so it is not built.
  neogui_require_submodule(external/SDL_ttf)
  neogui_require_submodule(external/SDL_ttf/external/freetype)
  neogui_require_submodule(external/SDL_ttf/external/harfbuzz)
  set(BUILD_SHARED_LIBS OFF)
  set(SDLTTF_VENDORED ON)
  set(SDLTTF_HARFBUZZ ON)
  set(SDLTTF_PLUTOSVG OFF)
  set(SDLTTF_SAMPLES OFF)
  set(SDLTTF_INSTALL OFF)
  add_subdirectory(external/SDL_ttf EXCLUDE_FROM_ALL)
  set(neogui_text_libs freetype harfbuzz)
else()
  find_package(PkgConfig QUIET)
  if(PKG_CONFIG_FOUND)
    pkg_check_modules(NEOGUI_FREETYPE REQUIRED IMPORTED_TARGET "freetype2>=${NEOGUI_MIN_FREETYPE_LIBTOOL}")
    pkg_check_modules(NEOGUI_HARFBUZZ REQUIRED IMPORTED_TARGET "harfbuzz>=${NEOGUI_MIN_HARFBUZZ}")
    set(neogui_text_libs PkgConfig::NEOGUI_FREETYPE PkgConfig::NEOGUI_HARFBUZZ)
  else()
    find_package(Freetype ${NEOGUI_MIN_FREETYPE} REQUIRED)
    find_package(harfbuzz ${NEOGUI_MIN_HARFBUZZ} REQUIRED CONFIG)
    set(neogui_text_libs Freetype::Freetype harfbuzz::harfbuzz)
  endif()
endif()

# ---- MPack --------------------------------------------------------------------------
add_library(neogui_mpack STATIC third_party/mpack/neogui_mpack.c)
target_include_directories(neogui_mpack PUBLIC third_party/mpack)

# ---- neoGUI ---------------------------------------------------------------------
# As in a sadl build: every C file in src/, and the files for this platform.
file(GLOB neogui_sources CONFIGURE_DEPENDS src/*.c)
list(REMOVE_ITEM neogui_sources "${PROJECT_SOURCE_DIR}/src/main.c")
if(WIN32)
  file(GLOB neogui_platform_sources CONFIGURE_DEPENDS platform/windows/src/*.c platform/windows/src/*.cpp)
elseif(APPLE)
  file(GLOB neogui_platform_sources CONFIGURE_DEPENDS platform/macos/src/*.c)
else()
  file(GLOB neogui_platform_sources CONFIGURE_DEPENDS platform/linux/src/*.c)
endif()

# Everything but main(), so that the tests can use it too.
add_library(neogui_core STATIC ${neogui_sources} ${neogui_platform_sources})
target_include_directories(neogui_core PUBLIC src)
target_link_libraries(neogui_core PUBLIC SDL3::SDL3 neogui_mpack ${neogui_text_libs})
target_compile_definitions(neogui_core PUBLIC NEOGUI_VERSION="${PROJECT_VERSION}"
                                              NEOGUI_APP_ID="${NEOGUI_APP_ID}")
if(WIN32)
  target_compile_definitions(neogui_core PUBLIC NOMINMAX _CRT_SECURE_NO_WARNINGS)
  # MSVC finds these through #pragma comment; other compilers need them named.
  target_link_libraries(neogui_core PUBLIC dwrite ws2_32)
elseif(NOT APPLE)
  # dlopen(), for the title bar: part of libc since glibc 2.34, libdl before.
  target_link_libraries(neogui_core PUBLIC ${CMAKE_DL_LIBS})
endif()

function(neogui_warnings target)
  if(MSVC)
    target_compile_options(${target} PRIVATE /W3 $<$<BOOL:${NEOGUI_WERROR}>:/WX>)
  else()
    target_compile_options(${target} PRIVATE -Wall -Wextra $<$<BOOL:${NEOGUI_WERROR}>:-Werror>)
  endif()
endfunction()
neogui_warnings(neogui_core)

add_executable(neogui WIN32 src/main.c)
target_link_libraries(neogui PRIVATE neogui_core)
neogui_warnings(neogui)

install(TARGETS neogui RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES LICENSE THIRD-PARTY-NOTICES.md README.md DESTINATION ${CMAKE_INSTALL_DOCDIR})
if(UNIX AND NOT APPLE)
  # What the desktop needs to list neoGUI with its icon. The same files as
  # dist/linux/install.sh installs for a sadl build.
  set(neogui_dist "${PROJECT_SOURCE_DIR}/dist/linux")
  install(CODE "
    set(NEOGUI_DESKTOP_ENTRY \"${neogui_dist}/${NEOGUI_APP_ID}.desktop\")
    set(NEOGUI_INSTALL_BINDIR \"${CMAKE_INSTALL_BINDIR}\")
    set(NEOGUI_INSTALL_DATADIR \"${CMAKE_INSTALL_DATADIR}\")
  ")
  install(SCRIPT dist/linux/install-desktop-entry.cmake)
  set(neogui_icons "${CMAKE_INSTALL_DATADIR}/icons/hicolor")
  install(FILES "${neogui_dist}/${NEOGUI_APP_ID}.svg" DESTINATION "${neogui_icons}/scalable/apps")
  foreach(size 16 24 32 48 64 128 256 512)
    install(FILES "${neogui_dist}/icons/${size}x${size}/${NEOGUI_APP_ID}.png"
            DESTINATION "${neogui_icons}/${size}x${size}/apps")
  endforeach()
  install(FILES "${neogui_dist}/${NEOGUI_APP_ID}.metainfo.xml" DESTINATION "${CMAKE_INSTALL_DATADIR}/metainfo")
endif()

# ---- Tests ------------------------------------------------------------------------
if(NEOGUI_TESTS)
  enable_testing()
  add_executable(neogui_tests tests/tests.c)
  target_link_libraries(neogui_tests PRIVATE neogui_core)
  neogui_warnings(neogui_tests)
  add_test(NAME neogui_tests COMMAND neogui_tests)
endif()
