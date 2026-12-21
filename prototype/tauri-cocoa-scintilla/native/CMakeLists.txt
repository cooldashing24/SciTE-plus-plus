cmake_minimum_required(VERSION 3.22)
project(scite_cocoa_prototype LANGUAGES C CXX OBJCXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_OBJCXX_STANDARD 20)
set(CMAKE_OBJCXX_STANDARD_REQUIRED ON)
set(CMAKE_OSX_DEPLOYMENT_TARGET "12.0" CACHE STRING "Minimum macOS version")
set(CMAKE_OSX_ARCHITECTURES "arm64" CACHE STRING "Target architecture")

set(VENDOR_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../vendor")
set(SCINTILLA_DIR "${VENDOR_DIR}/scintilla")
set(LEXILLA_DIR "${VENDOR_DIR}/lexilla")

# Exact source list from scintilla/cocoa/Scintilla/Scintilla.xcodeproj/project.pbxproj (5.7.0)
set(SCINTILLA_SOURCES
  "${SCINTILLA_DIR}/src/AutoComplete.cxx"
  "${SCINTILLA_DIR}/src/CallTip.cxx"
  "${SCINTILLA_DIR}/src/CaseConvert.cxx"
  "${SCINTILLA_DIR}/src/CaseFolder.cxx"
  "${SCINTILLA_DIR}/src/CellBuffer.cxx"
  "${SCINTILLA_DIR}/src/ChangeHistory.cxx"
  "${SCINTILLA_DIR}/src/CharClassify.cxx"
  "${SCINTILLA_DIR}/src/CharacterCategoryMap.cxx"
  "${SCINTILLA_DIR}/src/CharacterType.cxx"
  "${SCINTILLA_DIR}/src/ContractionState.cxx"
  "${SCINTILLA_DIR}/src/DBCS.cxx"
  "${SCINTILLA_DIR}/src/Decoration.cxx"
  "${SCINTILLA_DIR}/src/Document.cxx"
  "${SCINTILLA_DIR}/src/EditModel.cxx"
  "${SCINTILLA_DIR}/src/EditView.cxx"
  "${SCINTILLA_DIR}/src/Editor.cxx"
  "${SCINTILLA_DIR}/src/Geometry.cxx"
  "${SCINTILLA_DIR}/src/Indicator.cxx"
  "${SCINTILLA_DIR}/src/KeyMap.cxx"
  "${SCINTILLA_DIR}/src/LineMarker.cxx"
  "${SCINTILLA_DIR}/src/MarginView.cxx"
  "${SCINTILLA_DIR}/src/PerLine.cxx"
  "${SCINTILLA_DIR}/src/PositionCache.cxx"
  "${SCINTILLA_DIR}/src/RESearch.cxx"
  "${SCINTILLA_DIR}/src/RunStyles.cxx"
  "${SCINTILLA_DIR}/src/ScintillaBase.cxx"
  "${SCINTILLA_DIR}/src/Selection.cxx"
  "${SCINTILLA_DIR}/src/Style.cxx"
  "${SCINTILLA_DIR}/src/UndoHistory.cxx"
  "${SCINTILLA_DIR}/src/UniConversion.cxx"
  "${SCINTILLA_DIR}/src/UniqueString.cxx"
  "${SCINTILLA_DIR}/src/ViewStyle.cxx"
  "${SCINTILLA_DIR}/src/XPM.cxx"
  "${SCINTILLA_DIR}/cocoa/InfoBar.mm"
  "${SCINTILLA_DIR}/cocoa/PlatCocoa.mm"
  "${SCINTILLA_DIR}/cocoa/ScintillaCocoa.mm"
  "${SCINTILLA_DIR}/cocoa/ScintillaView.mm"
)

add_library(scintilla_cocoa STATIC ${SCINTILLA_SOURCES})
target_include_directories(scintilla_cocoa PUBLIC
  "${SCINTILLA_DIR}/include"
  "${SCINTILLA_DIR}/src"
  "${SCINTILLA_DIR}/cocoa"
)
target_compile_definitions(scintilla_cocoa PUBLIC NDEBUG)
target_compile_options(scintilla_cocoa PRIVATE
  -O2
  $<$<COMPILE_LANGUAGE:OBJCXX>:-fobjc-arc>
  -Wno-deprecated-declarations
)

# Lexilla 5.6.0 (upstream ships lexilla/src/makefile, no CMakeLists.txt; compiled here for arm64 spike speed)
file(GLOB LEXILLA_LEXERS "${LEXILLA_DIR}/lexers/Lex*.cxx")
file(GLOB LEXILLA_LEXLIB "${LEXILLA_DIR}/lexlib/*.cxx")
add_library(lexilla_static STATIC
  "${LEXILLA_DIR}/src/Lexilla.cxx"
  ${LEXILLA_LEXLIB}
  ${LEXILLA_LEXERS}
)
target_include_directories(lexilla_static PUBLIC
  "${LEXILLA_DIR}/include"
  "${SCINTILLA_DIR}/include"
  "${LEXILLA_DIR}/lexlib"
)
target_compile_definitions(lexilla_static PRIVATE NDEBUG)
target_compile_options(lexilla_static PRIVATE -O2)

# Prototype ObjC++ host shim exposing a narrow C ABI preview to Rust
add_library(host_shim STATIC
  "${CMAKE_CURRENT_SOURCE_DIR}/host_shim.mm"
)
target_include_directories(host_shim PUBLIC
  "${CMAKE_CURRENT_SOURCE_DIR}"
  "${SCINTILLA_DIR}/include"
  "${SCINTILLA_DIR}/cocoa"
  "${LEXILLA_DIR}/include"
)
target_compile_definitions(host_shim PRIVATE NDEBUG)
target_compile_options(host_shim PRIVATE
  -O2
  -fobjc-arc
  -Wall
  -Wextra
)
target_link_libraries(host_shim PUBLIC
  scintilla_cocoa
  lexilla_static
  "-framework Cocoa"
  "-framework QuartzCore"
)
