cmake_minimum_required(VERSION 3.20)
if(APPLE AND NOT DEFINED CMAKE_OSX_DEPLOYMENT_TARGET)
  set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS deployment version")
endif()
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
  "${CMAKE_CURRENT_SOURCE_DIR}/common/posix_job_runner.cpp"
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
  if(NOT APPLE)
    message(FATAL_ERROR "SCITE_HOST_BACKEND=macos is only supported on macOS.")
  endif()
  enable_language(OBJCXX)
  set(CMAKE_OBJCXX_STANDARD 20)
  set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)

  # Scintilla 5.7.0 Cocoa platform layer (exact source list from Scintilla.xcodeproj)
  add_library(scintilla_cocoa STATIC
    "${SCINTILLA_DIR}/cocoa/InfoBar.mm"
    "${SCINTILLA_DIR}/cocoa/PlatCocoa.mm"
    "${SCINTILLA_DIR}/cocoa/ScintillaCocoa.mm"
    "${SCINTILLA_DIR}/cocoa/ScintillaView.mm"
  )
  target_include_directories(scintilla_cocoa
    PUBLIC
      "${SCINTILLA_DIR}/include"
      "${SCINTILLA_DIR}/src"
      "${SCINTILLA_DIR}/cocoa"
  )
  target_compile_options(scintilla_cocoa PRIVATE
    -fobjc-arc
    -Wno-deprecated-declarations
  )
  target_link_libraries(scintilla_cocoa
    PUBLIC
      scintilla_core
      "-framework Cocoa"
      "-framework QuartzCore"
      "-framework CoreText"
      "-framework CoreGraphics"
  )

  # Stage Scintilla Cocoa cursor/info-bar assets for .app bundle Resources.
  # ScintillaView.mm (+initialize) and InfoBar.mm load multi-rep .tiff files via
  # pathForResource:ofType:@"tiff", whereas upstream ships .png + @2x.png pairs.
  # Combine each pair with tiffutil -cathidpicheck AND copy the raw .png files.
  set(SCITE_MACOS_RESOURCE_DIR "${CMAKE_CURRENT_BINARY_DIR}/scintilla_resources" CACHE PATH
      "Staged Scintilla Cocoa cursor/info-bar resources for macOS .app bundling")
  set(SCITE_COCOA_RES_SRC "${SCINTILLA_DIR}/cocoa/res")
  file(MAKE_DIRECTORY "${SCITE_MACOS_RESOURCE_DIR}")

  find_program(SCITE_TIFFUTIL_EXECUTABLE tiffutil)
  if(NOT SCITE_TIFFUTIL_EXECUTABLE)
    message(FATAL_ERROR "tiffutil is required on macOS to build HiDPI Scintilla cursor/info-bar TIFF resources.")
  endif()
  set(SCITE_MACOS_RESOURCE_FILES "")
  foreach(asset mac_cursor_busy mac_cursor_flipped info_bar_bg)
    set(png_1x "${SCITE_COCOA_RES_SRC}/${asset}.png")
    set(png_2x "${SCITE_COCOA_RES_SRC}/${asset}@2x.png")
    set(out_1x "${SCITE_MACOS_RESOURCE_DIR}/${asset}.png")
    set(out_2x "${SCITE_MACOS_RESOURCE_DIR}/${asset}@2x.png")
    set(out_tiff "${SCITE_MACOS_RESOURCE_DIR}/${asset}.tiff")

    add_custom_command(
      OUTPUT "${out_1x}" "${out_2x}"
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${png_1x}" "${out_1x}"
      COMMAND "${CMAKE_COMMAND}" -E copy_if_different "${png_2x}" "${out_2x}"
      DEPENDS "${png_1x}" "${png_2x}"
      COMMENT "Copying Scintilla Cocoa PNG resource ${asset}"
    )
    list(APPEND SCITE_MACOS_RESOURCE_FILES "${out_1x}" "${out_2x}")

    add_custom_command(
      OUTPUT "${out_tiff}"
      COMMAND "${SCITE_TIFFUTIL_EXECUTABLE}" -cathidpicheck "${png_1x}" "${png_2x}" -out "${out_tiff}"
      DEPENDS "${png_1x}" "${png_2x}"
      COMMENT "Generating HiDPI TIFF cursor/resource ${asset}.tiff"
    )
    list(APPEND SCITE_MACOS_RESOURCE_FILES "${out_tiff}")
  endforeach()

  add_custom_target(scite_macos_resources ALL DEPENDS ${SCITE_MACOS_RESOURCE_FILES})

  set(SCITE_BACKEND_SOURCES
    "${CMAKE_CURRENT_SOURCE_DIR}/macos/macos_backend.mm"
    "${CMAKE_CURRENT_SOURCE_DIR}/macos/macos_gui.mm"
  )
  set(SCITE_BACKEND_INCLUDE "${CMAKE_CURRENT_SOURCE_DIR}/macos")
  set(SCITE_BACKEND_DEFS SCITE_HOST_BACKEND_MACOS=1)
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
target_compile_options(scite_host PRIVATE
  -Wall -Wextra -Wpedantic
  $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>
)
target_link_libraries(scite_host PUBLIC scite_core)
if(SCITE_HOST_BACKEND STREQUAL "macos")
  add_dependencies(scite_host scite_macos_resources)
  target_link_libraries(scite_host PUBLIC scintilla_cocoa)
endif()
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

  add_executable(scite_jobqueue_error_jump
    "${SCITE_REPO_ROOT}/tests/compat/jobqueue_error_jump_test.cpp"
  )
  target_include_directories(scite_jobqueue_error_jump PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/common"
  )
  target_compile_options(scite_jobqueue_error_jump PRIVATE -Wall -Wextra -Wpedantic -Werror)
  target_link_libraries(scite_jobqueue_error_jump PRIVATE scite_host)

  add_test(
    NAME jobqueue_error_jump
    COMMAND scite_jobqueue_error_jump "${SCITE_DIR}/src"
  )

  add_executable(scite_lua_extension_test
    "${SCITE_REPO_ROOT}/tests/compat/lua_extension_test.cpp"
  )
  target_include_directories(scite_lua_extension_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/common"
  )
  target_compile_options(scite_lua_extension_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  target_link_libraries(scite_lua_extension_test PRIVATE scite_host)

  add_test(
    NAME lua_extension_test
    COMMAND scite_lua_extension_test "${SCITE_DIR}/src"
  )

  add_executable(scite_lang_matrix_test
    "${SCITE_REPO_ROOT}/tests/compat/lang_matrix_test.cpp"
  )
  target_include_directories(scite_lang_matrix_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/common"
  )
  target_compile_options(scite_lang_matrix_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  target_link_libraries(scite_lang_matrix_test PRIVATE scite_host)

  add_test(
    NAME lang_matrix_gate
    COMMAND scite_lang_matrix_test "${SCITE_DIR}/src" "${SCITE_REPO_ROOT}"
  )

  add_executable(scite_find_in_files_test
    "${SCITE_REPO_ROOT}/tests/compat/find_in_files_test.cpp"
  )
  target_include_directories(scite_find_in_files_test PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/common"
  )
  target_compile_options(scite_find_in_files_test PRIVATE -Wall -Wextra -Wpedantic -Werror)
  target_link_libraries(scite_find_in_files_test PRIVATE scite_host)

  add_test(
    NAME find_in_files_test
    COMMAND scite_find_in_files_test "${SCITE_DIR}/src"
  )

  add_executable(scite_oracle_dump
    "${SCITE_REPO_ROOT}/tests/compat/oracle_dump.cpp"
  )
  target_include_directories(scite_oracle_dump PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/common"
  )
  target_compile_options(scite_oracle_dump PRIVATE -Wall -Wextra -Wpedantic -Werror)
  target_link_libraries(scite_oracle_dump PRIVATE scite_host)

  find_package(Python3 COMPONENTS Interpreter)
  if(Python3_FOUND)
    add_test(
      NAME oracle_compare_selftest
      COMMAND "${Python3_EXECUTABLE}"
              "${SCITE_REPO_ROOT}/tests/compat/oracle/compare_oracle.py"
              --self-test
              --exceptions-doc "${SCITE_REPO_ROOT}/docs/compatibility/exceptions.md"
    )
    add_test(
      NAME oracle_golden_parity
      COMMAND "${CMAKE_COMMAND}"
              "-DORACLE_DUMP=$<TARGET_FILE:scite_oracle_dump>"
              "-DSCITE_PROPS_DIR=${SCITE_DIR}/src"
              "-DREPO_ROOT=${SCITE_REPO_ROOT}"
              "-DPYTHON_EXE=${Python3_EXECUTABLE}"
              "-DOUT_DIR=${CMAKE_CURRENT_BINARY_DIR}/oracle_actual"
              -P "${SCITE_REPO_ROOT}/tests/compat/oracle/run_local_parity.cmake"
    )
  endif()
endif()

# ---------------------------------------------------------------------------
# macOS native Cocoa ScintillaView smoke test (.app bundle for cursor loading)
# ---------------------------------------------------------------------------
if(SCITE_BUILD_TESTS AND SCITE_HOST_BACKEND STREQUAL "macos")
  enable_testing()
  add_executable(scite_macos_host_smoke MACOSX_BUNDLE
    "${SCITE_REPO_ROOT}/tests/compat/macos_host_smoke.mm"
  )
  set_source_files_properties(${SCITE_MACOS_RESOURCE_FILES} PROPERTIES
    MACOSX_PACKAGE_LOCATION "Resources"
  )
  target_sources(scite_macos_host_smoke PRIVATE ${SCITE_MACOS_RESOURCE_FILES})
  add_dependencies(scite_macos_host_smoke scite_macos_resources)
  target_include_directories(scite_macos_host_smoke PRIVATE
    "${CMAKE_CURRENT_SOURCE_DIR}/common"
    "${SCINTILLA_DIR}/include"
    "${SCINTILLA_DIR}/cocoa"
    "${LEXILLA_DIR}/include"
  )
  target_compile_options(scite_macos_host_smoke PRIVATE -fobjc-arc -Wall -Wextra -Werror)
  target_link_libraries(scite_macos_host_smoke PRIVATE scite_host)

  add_test(
    NAME macos_host_smoke
    COMMAND "$<TARGET_FILE:scite_macos_host_smoke>" "${SCITE_DIR}/src"
  )
  set_tests_properties(macos_host_smoke PROPERTIES
    FAIL_REGULAR_EXPRESSION "Wait cursor is invalid|Reverse arrow cursor is invalid|Background image for info bar is invalid"
  )
endif()
