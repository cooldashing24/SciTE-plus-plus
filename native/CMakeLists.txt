cmake_minimum_required(VERSION 3.20)
project(scite_plus_plus_native LANGUAGES C CXX)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(SCITE_HOST_BACKEND "headless" CACHE STRING "Platform backend for SciTEHost (headless, macos)")
set_property(CACHE SCITE_HOST_BACKEND PROPERTY STRINGS headless macos)
option(SCITE_BUILD_TESTS "Build the Compatibility Suite C++ driver" ON)

set(SCITE_REPO_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/..")
set(SCITE_THIRD_PARTY_DIR "${SCITE_REPO_ROOT}/third_party" CACHE PATH "Path to vendored upstream sources")

set(SCINTILLA_DIR "${SCITE_THIRD_PARTY_DIR}/scintilla")
set(LEXILLA_DIR "${SCITE_THIRD_PARTY_DIR}/lexilla")
set(SCITE_DIR "${SCITE_THIRD_PARTY_DIR}/scite")

foreach(req_dir "${SCINTILLA_DIR}/src" "${LEXILLA_DIR}/src" "${SCITE_DIR}/src" "${SCITE_DIR}/lua/src")
  if(NOT EXISTS "${req_dir}")
    message(FATAL_ERROR "Missing upstream source directory: ${req_dir}. Run ./scripts/fetch-upstream.sh first.")
  endif()
endforeach()

# ---------------------------------------------------------------------------
# Bundled Lua 5.3.4 (upstream scite/lua/src/)
# ---------------------------------------------------------------------------
file(GLOB LUA_SOURCES CONFIGURE_DEPENDS "${SCITE_DIR}/lua/src/*.c")
list(FILTER LUA_SOURCES EXCLUDE REGEX "/(lua|luac)\\.c$")

add_library(lua53 STATIC ${LUA_SOURCES})
target_include_directories(lua53 PUBLIC "${SCITE_DIR}/lua/src")
if(APPLE)
  target_compile_definitions(lua53 PRIVATE LUA_USE_MACOSX)
elseif(UNIX)
  target_compile_definitions(lua53 PRIVATE LUA_USE_POSIX)
endif()
target_compile_options(lua53 PRIVATE -w)

# ---------------------------------------------------------------------------
# Lexilla 5.6.0 — ALL 125 lexers (no subsetting)
# Mirrors upstream lexilla/src/makefile (Lexilla.cxx + lexlib/* + lexers/Lex*.cxx)
# ---------------------------------------------------------------------------
file(GLOB LEXILLA_LEXER_SOURCES CONFIGURE_DEPENDS "${LEXILLA_DIR}/lexers/Lex*.cxx")
list(SORT LEXILLA_LEXER_SOURCES)
list(LENGTH LEXILLA_LEXER_SOURCES LEXILLA_LEXER_COUNT)
if(NOT LEXILLA_LEXER_COUNT EQUAL 125)
  message(FATAL_ERROR "Expected all 125 Lexilla 5.6.0 lexers, found ${LEXILLA_LEXER_COUNT}")
endif()

set(LEXILLA_LEXLIB_SOURCES
  "${LEXILLA_DIR}/lexlib/Accessor.cxx"
  "${LEXILLA_DIR}/lexlib/CharacterCategory.cxx"
  "${LEXILLA_DIR}/lexlib/CharacterSet.cxx"
  "${LEXILLA_DIR}/lexlib/DefaultLexer.cxx"
  "${LEXILLA_DIR}/lexlib/InList.cxx"
  "${LEXILLA_DIR}/lexlib/LexAccessor.cxx"
  "${LEXILLA_DIR}/lexlib/LexerBase.cxx"
  "${LEXILLA_DIR}/lexlib/LexerModule.cxx"
  "${LEXILLA_DIR}/lexlib/LexerSimple.cxx"
  "${LEXILLA_DIR}/lexlib/OptionSet.cxx"
  "${LEXILLA_DIR}/lexlib/PropSetSimple.cxx"
  "${LEXILLA_DIR}/lexlib/StyleContext.cxx"
  "${LEXILLA_DIR}/lexlib/WordList.cxx"
)

add_library(lexilla_static STATIC
  "${LEXILLA_DIR}/src/Lexilla.cxx"
  ${LEXILLA_LEXLIB_SOURCES}
  ${LEXILLA_LEXER_SOURCES}
)
target_include_directories(lexilla_static
  PUBLIC
    "${LEXILLA_DIR}/include"
    "${SCINTILLA_DIR}/include"
  PRIVATE
    "${LEXILLA_DIR}/lexlib"
)
target_compile_definitions(lexilla_static PUBLIC LEXILLA_STATIC)
target_compile_options(lexilla_static PRIVATE -w)

# ---------------------------------------------------------------------------
# Scintilla 5.7.0 core (platform-independent Editor + ScintillaBase + Call)
# ---------------------------------------------------------------------------
file(GLOB SCINTILLA_CORE_SOURCES CONFIGURE_DEPENDS "${SCINTILLA_DIR}/src/*.cxx")
add_library(scintilla_core STATIC
  ${SCINTILLA_CORE_SOURCES}
  "${SCINTILLA_DIR}/call/ScintillaCall.cxx"
)
target_include_directories(scintilla_core
  PUBLIC
    "${SCINTILLA_DIR}/include"
    "${SCINTILLA_DIR}/src"
)
target_compile_definitions(scintilla_core PUBLIC SCI_LEXER)
target_compile_options(scintilla_core PRIVATE -w)

# ---------------------------------------------------------------------------
# SciTE 5.7.0 core application layer (upstream scite/src/ + LexillaAccess)
# ---------------------------------------------------------------------------
file(GLOB SCITE_CORE_SOURCES CONFIGURE_DEPENDS "${SCITE_DIR}/src/*.cxx")
add_library(scite_core STATIC
  ${SCITE_CORE_SOURCES}
  "${LEXILLA_DIR}/access/LexillaAccess.cxx"
)
target_include_directories(scite_core
  PUBLIC
    "${SCITE_DIR}/src"
    "${SCINTILLA_DIR}/include"
    "${LEXILLA_DIR}/include"
    "${LEXILLA_DIR}/access"
    "${SCITE_DIR}/lua/src"
)
target_compile_definitions(scite_core
  PUBLIC
    LEXILLA_STATIC
    NO_FILER
    $<$<NOT:$<BOOL:${WIN32}>>:UNIX>
)
target_compile_options(scite_core PRIVATE -w)
target_link_libraries(scite_core PUBLIC scintilla_core lexilla_static lua53)

# ---------------------------------------------------------------------------
# Native Editor Host library (compile-time backend selection)
# ---------------------------------------------------------------------------
set(SCITE_COMMON_SOURCES
  "${CMAKE_CURRENT_SOURCE_DIR}/common/home_paths.cpp"
  "${CMAKE_CURRENT_SOURCE_DIR}/common/scite_host.cpp"
)

if(SCITE_HOST_BACKEND STREQUAL "headless")
  set(SCITE_BACKEND_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/headless/headless_backend.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/headless/headless_gui.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/headless/headless_scintilla.cpp"
  )
  set(SCITE_BACKEND_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/headless")
  set(SCITE_BACKEND_DEFS SCITE_HOST_BACKEND_HEADLESS=1)
elseif(SCITE_HOST_BACKEND STREQUAL "macos")
  message(FATAL_ERROR "SCITE_HOST_BACKEND=macos is reserved for Ticket #13 (native/macos/).")
else()
  message(FATAL_ERROR "Unknown SCITE_HOST_BACKEND: ${SCITE_HOST_BACKEND}")
endif()

add_library(scite_host STATIC
  ${SCITE_COMMON_SOURCES}
  ${SCITE_BACKEND_SOURCES}
)
target_include_directories(scite_host
  PUBLIC
    "${CMAKE_CURRENT_SOURCE_DIR}/common"
  PRIVATE
    "${SCITE_BACKEND_INCLUDE}"
)
target_compile_definitions(scite_host PRIVATE ${SCITE_BACKEND_DEFS})
target_compile_options(scite_host PRIVATE -Wall -Wextra -Wpedantic)
target_link_libraries(scite_host PUBLIC scite_core)
if(UNIX AND NOT APPLE)
  target_link_libraries(scite_host PUBLIC dl pthread)
endif()

# ---------------------------------------------------------------------------
# Compatibility Suite headless C++ driver (tests strictly via C ABI)
# ---------------------------------------------------------------------------
if(SCITE_BUILD_TESTS AND SCITE_HOST_BACKEND STREQUAL "headless")
  enable_testing()
  add_executable(scite_compat_driver
    "${SCITE_REPO_ROOT}/tests/compat/compat_driver.cpp"
  )
  target_include_directories(scite_compat_driver PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/common"
  )
  target_compile_options(scite_compat_driver PRIVATE -Wall -Wextra -Wpedantic -Werror)
  target_link_libraries(scite_compat_driver PRIVATE scite_host)

  add_test(
    NAME compat_driver
    COMMAND scite_compat_driver "${SCITE_DIR}/src"
  )

  add_executable(scite_lexilla_check
    "${SCITE_REPO_ROOT}/tests/compat/check_lexilla_count.cpp"
  )
  target_compile_options(scite_lexilla_check PRIVATE -Wall -Wextra -Wpedantic -Werror)
  target_link_libraries(scite_lexilla_check PRIVATE scite_host)

  add_test(
    NAME lexilla_all_lexers
    COMMAND scite_lexilla_check
  )
endif()
