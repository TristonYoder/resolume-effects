cmake_minimum_required(VERSION 3.20)

# Universal macOS binaries (Apple Silicon + Intel). Must be set before project().
if(APPLE AND NOT CMAKE_OSX_ARCHITECTURES)
    set(CMAKE_OSX_ARCHITECTURES "arm64;x86_64" CACHE STRING "" FORCE)
endif()
set(CMAKE_OSX_DEPLOYMENT_TARGET "11.0" CACHE STRING "")

# Release builds pass -DRFX_VERSION=<tag without the v>.
set(RFX_VERSION "1.0.0" CACHE STRING "Version stamped into every plugin")
project(resolume-effects VERSION ${RFX_VERSION} LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
if(MSVC)
    # Static runtime so users don't need the VC++ redistributable.
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

set(FFGL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external/ffgl" CACHE PATH "FFGL SDK checkout (defaults to the submodule)")
if(NOT EXISTS "${FFGL_DIR}/source/lib/FFGLSDK.cpp")
    message(FATAL_ERROR "FFGL SDK missing at ${FFGL_DIR}. Run: git submodule update --init")
endif()

# Builds one FFGL plugin: a .bundle on macOS, a .dll on Windows.
function(add_ffgl_plugin name)
    cmake_parse_arguments(P "" "BUNDLE_ID" "SOURCES" ${ARGN})
    add_library(${name} MODULE ${P_SOURCES} "${FFGL_DIR}/source/lib/FFGLSDK.cpp")
    target_include_directories(${name} PRIVATE "${FFGL_DIR}/source/lib")
    target_compile_definitions(${name} PRIVATE
        FFGL_PLUGIN_VERSION_MAJOR=${PROJECT_VERSION_MAJOR}
        FFGL_PLUGIN_VERSION_MINOR=${PROJECT_VERSION_MINOR})

    if(APPLE)
        set_target_properties(${name} PROPERTIES
            BUNDLE TRUE
            BUNDLE_EXTENSION bundle
            MACOSX_BUNDLE_INFO_PLIST "${PROJECT_SOURCE_DIR}/cmake/Info.plist.in"
            MACOSX_BUNDLE_BUNDLE_NAME ${name}
            MACOSX_BUNDLE_GUI_IDENTIFIER ${P_BUNDLE_ID}
            MACOSX_BUNDLE_BUNDLE_VERSION ${PROJECT_VERSION}
            MACOSX_BUNDLE_SHORT_VERSION_STRING ${PROJECT_VERSION})
        target_compile_definitions(${name} PRIVATE TARGET_OS_MAC=1 GL_SILENCE_DEPRECATION)
        target_link_libraries(${name} PRIVATE "-framework OpenGL" "-framework Carbon" "-framework AppKit")
    elseif(WIN32)
        set(GLEW_DIR "${FFGL_DIR}/deps/glew-2.1.0")
        target_include_directories(${name} PRIVATE "${GLEW_DIR}/include")
        target_compile_definitions(${name} PRIVATE GLEW_STATIC NOMINMAX _CRT_SECURE_NO_WARNINGS)
        target_link_libraries(${name} PRIVATE "${GLEW_DIR}/lib/Release/x64/glew32s.lib" opengl32)
        target_sources(${name} PRIVATE "${PROJECT_SOURCE_DIR}/cmake/exports.def")
    else()
        message(FATAL_ERROR "Resolume plugins can only be built for macOS or Windows.")
    endif()

    install(TARGETS ${name} LIBRARY DESTINATION . BUNDLE DESTINATION .)
endfunction()

add_subdirectory(plugins/LyricFlip)

# Offscreen render tests (macOS only: they need a CGL context). Run with: ctest --test-dir build -C Release
option(RFX_BUILD_TESTS "Build the offscreen render tests" ON)
if(APPLE AND RFX_BUILD_TESTS)
    enable_testing()
    add_executable(lyricflip_render_test tests/lyricflip_render_test.cpp)
    target_compile_definitions(lyricflip_render_test PRIVATE GL_SILENCE_DEPRECATION)
    target_link_libraries(lyricflip_render_test PRIVATE "-framework OpenGL")
    add_test(NAME LyricFlip.render
        COMMAND lyricflip_render_test "$<TARGET_BUNDLE_DIR:LyricFlip>/Contents/MacOS/LyricFlip")
endif()
