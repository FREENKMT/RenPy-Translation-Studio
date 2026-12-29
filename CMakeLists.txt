cmake_minimum_required(VERSION 3.24)
project(RenPyTranslationStudio VERSION 1.2.0 LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# Keep source encoding and C++ exception handling consistent across all targets.
if(MSVC)
    add_compile_options(/utf-8 /EHsc)
endif()

option(STUDIO_BUILD_GUI "Build native wxWidgets desktop application" ON)
option(STUDIO_BUILD_TESTS "Build core tests" ON)

option(STUDIO_ENABLE_FREETYPE "Enable FreeType glyph coverage and real bitmap preview" ON)
add_library(studio_core STATIC src/Studio.cpp src/Fonts.cpp)
if(STUDIO_ENABLE_FREETYPE)
    find_package(Freetype QUIET)
    if(Freetype_FOUND)
        target_link_libraries(studio_core PUBLIC Freetype::Freetype)
        target_compile_definitions(studio_core PUBLIC STUDIO_HAS_FREETYPE=1)
    else()
        message(STATUS "FreeType development files not found: using built-in cmap coverage (no raster preview).")
    endif()
endif()
target_include_directories(studio_core PUBLIC include)
if(MSVC)
    target_compile_options(studio_core PRIVATE /W4)
else()
    target_compile_options(studio_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_executable(renpy-studio-cli src/Cli.cpp)
target_link_libraries(renpy-studio-cli PRIVATE studio_core)

if(STUDIO_BUILD_GUI)
    # vcpkg exports imported wxWidgets targets; Homebrew uses wx-config.
    if(WIN32)
        find_package(wxWidgets CONFIG QUIET)
    endif()

    if(TARGET wx::core AND TARGET wx::base)
        set(STUDIO_WX_LIBRARIES wx::core wx::base)
    else()
        find_package(wxWidgets 3.2 REQUIRED COMPONENTS core base)
        include(${wxWidgets_USE_FILE})
        set(STUDIO_WX_LIBRARIES ${wxWidgets_LIBRARIES})
    endif()
    find_package(Threads REQUIRED)
    add_executable(RenPyTranslationStudio WIN32 MACOSX_BUNDLE src/App.cpp src/FontDialog.cpp)
    target_link_libraries(RenPyTranslationStudio PRIVATE studio_core ${STUDIO_WX_LIBRARIES} Threads::Threads)
    set_target_properties(RenPyTranslationStudio PROPERTIES
        MACOSX_BUNDLE_BUNDLE_NAME "Ren'Py Translation Studio"
        MACOSX_BUNDLE_GUI_IDENTIFIER "com.noketami.translationstudio"
        MACOSX_BUNDLE_SHORT_VERSION_STRING "${PROJECT_VERSION}"
        MACOSX_BUNDLE_BUNDLE_VERSION "${PROJECT_VERSION}"
    )
endif()

if(STUDIO_BUILD_TESTS)
    enable_testing()
    add_executable(studio-tests tests/CoreTests.cpp)
    target_link_libraries(studio-tests PRIVATE studio_core)
    add_test(NAME studio-core COMMAND studio-tests)
    add_executable(studio-font-tests tests/FontTests.cpp)
    target_link_libraries(studio-font-tests PRIVATE studio_core)
    target_compile_definitions(studio-font-tests PRIVATE STUDIO_TEST_FONT_PATH="${CMAKE_CURRENT_SOURCE_DIR}/tests/assets/StudioCoverageTest.ttf")
    add_test(NAME studio-fonts COMMAND studio-font-tests)
endif()
