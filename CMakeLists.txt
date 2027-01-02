cmake_minimum_required(VERSION 3.20)
project(PrismaUI VERSION 0.1.2 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(PRISMAUI_HEADLESS_ONLY "Build PrismaUI with headless Software and Vulkan backends only (skip native X11/Wayland discovery)" OFF)
option(PRISMAUI_ENABLE_THORVG "Fetch and statically link ThorVG v1.1.4 via CPM.cmake for arbitrary SVG and Lottie support" ON)
option(PRISMAUI_BUILD_TESTS "Build PrismaUI Catch2 unit and integration test suite" ON)
option(PRISMAUI_BUILD_EXAMPLES "Build PrismaUI example applications" ON)

add_library(prismaui STATIC
    src/core/executor.cpp
    src/input/actions.cpp
    src/input/dnd.cpp
    src/input/tablet.cpp
    src/input/text_input.cpp
    src/layout/flexbox.cpp
    src/gfx/image.cpp
    src/gfx/msdf_atlas.cpp
    src/gfx/path.cpp
    src/gfx/software_backend.cpp
    src/gfx/software_simd_scalar.cpp
    src/gfx/software_simd_avx2.cpp
    src/gfx/software_simd_neon.cpp
    src/gfx/thorvg_rasterizer.cpp
    src/text/glyph_cache.cpp
    src/text/text_shaper.cpp
    src/ui/div.cpp
    src/ui/image.cpp
    src/ui/canvas.cpp
    src/ui/retained_view.cpp
    src/ui/styled_text.cpp
    src/ui/text.cpp
    src/ui/app.cpp
)

if (EMSCRIPTEN)
    option(PRISMAUI_ENABLE_WEBGPU "Enable WebGPU backend under Emscripten" ON)
    target_sources(prismaui PRIVATE
        src/gfx/webgl2_backend.cpp
        src/platform/wasm_font_rasterizer.cpp
        src/platform/wasm_platform.cpp
        src/platform/wasm_window.cpp
    )
    target_link_options(prismaui PUBLIC
        -sUSE_WEBGL2=1
        -sFULL_ES3=1
        -sALLOW_MEMORY_GROWTH=1
    )
    if (PRISMAUI_ENABLE_WEBGPU)
        target_sources(prismaui PRIVATE src/gfx/webgpu_backend.cpp)
        target_compile_definitions(prismaui PRIVATE PRISMAUI_HAS_WEBGPU)
        target_link_options(prismaui PUBLIC -sUSE_WEBGPU=1)
    endif()
elseif (WIN32)
    target_sources(prismaui PRIVATE
        src/gfx/d3d11_backend.cpp
        src/gfx/gl3_backend.cpp
        src/gfx/vulkan_backend.cpp
        src/platform/dwrite_rasterizer.cpp
        src/platform/win32_platform.cpp
        src/platform/win32_window.cpp
    )
    target_link_libraries(prismaui PUBLIC
        user32 gdi32 shell32 comdlg32 ole32 d3d11 dxgi d3dcompiler opengl32 dwrite winmm dwmapi imm32
    )
    target_compile_definitions(prismaui PUBLIC NOMINMAX WIN32_LEAN_AND_MEAN UNICODE _UNICODE)
elseif (APPLE)
    enable_language(OBJCXX)
    target_sources(prismaui PRIVATE
        src/gfx/metal_backend.mm
        src/platform/cocoa_window.mm
        src/platform/coretext_rasterizer.mm
        src/platform/macos_platform.mm
    )
    set_source_files_properties(
        src/gfx/metal_backend.mm
        src/platform/cocoa_window.mm
        src/platform/coretext_rasterizer.mm
        src/platform/macos_platform.mm
        PROPERTIES COMPILE_FLAGS "-fobjc-arc"
    )
    target_link_libraries(prismaui PUBLIC
        "-framework Cocoa"
        "-framework Metal"
        "-framework QuartzCore"
        "-framework CoreText"
        "-framework CoreGraphics"
        "-framework Foundation"
    )
elseif (UNIX)
    target_sources(prismaui PRIVATE
        src/gfx/vulkan_backend.cpp
        src/platform/linux_platform.cpp
    )
    target_link_libraries(prismaui PUBLIC ${CMAKE_DL_LIBS})

    find_package(PkgConfig QUIET)
    if (PKG_CONFIG_FOUND AND NOT PRISMAUI_HEADLESS_ONLY)
        pkg_check_modules(PUI_X11 QUIET x11)
        pkg_check_modules(PUI_XI QUIET xi)
        pkg_check_modules(PUI_WAYLAND QUIET wayland-client)
        pkg_check_modules(PUI_WAYLAND_CURSOR QUIET wayland-cursor)
        pkg_check_modules(PUI_WAYLAND_EGL QUIET wayland-egl)
        pkg_check_modules(PUI_WAYLAND_PROTOCOLS QUIET wayland-protocols)
        pkg_check_modules(PUI_FREETYPE QUIET freetype2)
        pkg_check_modules(PUI_FONTCONFIG QUIET fontconfig)
        pkg_check_modules(PUI_HARFBUZZ QUIET harfbuzz)
        pkg_check_modules(PUI_GL QUIET gl)
        pkg_check_modules(PUI_EGL QUIET egl)

        if (PUI_X11_FOUND)
            target_sources(prismaui PRIVATE src/platform/x11_window.cpp)
            target_compile_definitions(prismaui PRIVATE PRISMAUI_HAS_X11)
            target_include_directories(prismaui PRIVATE ${PUI_X11_INCLUDE_DIRS})
            target_link_libraries(prismaui PUBLIC ${PUI_X11_LIBRARIES})
            if (PUI_XI_FOUND)
                target_compile_definitions(prismaui PRIVATE PRISMAUI_HAS_XI2)
                target_include_directories(prismaui PRIVATE ${PUI_XI_INCLUDE_DIRS})
                target_link_libraries(prismaui PUBLIC ${PUI_XI_LIBRARIES})
            endif()
        endif()

        if (PUI_WAYLAND_FOUND)
            target_sources(prismaui PRIVATE src/platform/wayland_window.cpp)
            target_compile_definitions(prismaui PRIVATE PRISMAUI_HAS_WAYLAND)
            target_include_directories(prismaui PRIVATE ${PUI_WAYLAND_INCLUDE_DIRS})
            target_link_libraries(prismaui PUBLIC ${PUI_WAYLAND_LIBRARIES})
            if (PUI_WAYLAND_CURSOR_FOUND)
                target_compile_definitions(prismaui PRIVATE PRISMAUI_HAS_WAYLAND_CURSOR)
                target_include_directories(prismaui PRIVATE ${PUI_WAYLAND_CURSOR_INCLUDE_DIRS})
                target_link_libraries(prismaui PUBLIC ${PUI_WAYLAND_CURSOR_LIBRARIES})
            endif()

            find_program(WAYLAND_SCANNER wayland-scanner)
            if (WAYLAND_SCANNER AND PUI_WAYLAND_PROTOCOLS_FOUND)
                pkg_get_variable(WL_PROTO_DIR wayland-protocols pkgdatadir)
                set(XDG_SHELL_XML "${WL_PROTO_DIR}/stable/xdg-shell/xdg-shell.xml")
                if (EXISTS "${XDG_SHELL_XML}")
                    set(XDG_SHELL_H "${CMAKE_CURRENT_BINARY_DIR}/xdg-shell-client-protocol.h")
                    set(XDG_SHELL_C "${CMAKE_CURRENT_BINARY_DIR}/xdg-shell-client-protocol.c")
                    add_custom_command(
                        OUTPUT "${XDG_SHELL_H}" "${XDG_SHELL_C}"
                        COMMAND ${WAYLAND_SCANNER} client-header "${XDG_SHELL_XML}" "${XDG_SHELL_H}"
                        COMMAND ${WAYLAND_SCANNER} private-code "${XDG_SHELL_XML}" "${XDG_SHELL_C}"
                        DEPENDS "${XDG_SHELL_XML}"
                        COMMENT "Generating Wayland xdg-shell client protocol"
                    )
                    set_source_files_properties("${XDG_SHELL_C}" PROPERTIES LANGUAGE C)
                    enable_language(C)
                    target_sources(prismaui PRIVATE "${XDG_SHELL_C}")
                    target_include_directories(prismaui PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
                    target_compile_definitions(prismaui PRIVATE PRISMAUI_HAS_WAYLAND_XDG)
                endif()

                set(WL_TABLET_V2_XML "${WL_PROTO_DIR}/unstable/tablet/tablet-unstable-v2.xml")
                if (EXISTS "${WL_TABLET_V2_XML}")
                    set(WL_TABLET_V2_H "${CMAKE_CURRENT_BINARY_DIR}/tablet-unstable-v2-client-protocol.h")
                    set(WL_TABLET_V2_C "${CMAKE_CURRENT_BINARY_DIR}/tablet-unstable-v2-client-protocol.c")
                    add_custom_command(
                        OUTPUT "${WL_TABLET_V2_H}" "${WL_TABLET_V2_C}"
                        COMMAND ${WAYLAND_SCANNER} client-header "${WL_TABLET_V2_XML}" "${WL_TABLET_V2_H}"
                        COMMAND ${WAYLAND_SCANNER} private-code "${WL_TABLET_V2_XML}" "${WL_TABLET_V2_C}"
                        DEPENDS "${WL_TABLET_V2_XML}"
                        COMMENT "Generating Wayland tablet-unstable-v2 client protocol"
                    )
                    set_source_files_properties("${WL_TABLET_V2_C}" PROPERTIES LANGUAGE C)
                    enable_language(C)
                    target_sources(prismaui PRIVATE "${WL_TABLET_V2_C}")
                    target_include_directories(prismaui PRIVATE "${CMAKE_CURRENT_BINARY_DIR}")
                    target_compile_definitions(prismaui PRIVATE PRISMAUI_HAS_WAYLAND_TABLET)
                endif()
            endif()
        endif()

        if (PUI_FREETYPE_FOUND)
            target_sources(prismaui PRIVATE src/platform/freetype_rasterizer.cpp)
            target_compile_definitions(prismaui PRIVATE PRISMAUI_HAS_FREETYPE)
            target_include_directories(prismaui PRIVATE ${PUI_FREETYPE_INCLUDE_DIRS})
            target_link_libraries(prismaui PUBLIC ${PUI_FREETYPE_LIBRARIES})
            if (PUI_FONTCONFIG_FOUND)
                target_compile_definitions(prismaui PRIVATE PRISMAUI_HAS_FONTCONFIG)
                target_include_directories(prismaui PRIVATE ${PUI_FONTCONFIG_INCLUDE_DIRS})
                target_link_libraries(prismaui PUBLIC ${PUI_FONTCONFIG_LIBRARIES})
            endif()
            if (PUI_HARFBUZZ_FOUND)
                target_compile_definitions(prismaui PRIVATE PRISMAUI_HAS_HARFBUZZ)
                target_include_directories(prismaui PRIVATE ${PUI_HARFBUZZ_INCLUDE_DIRS})
                target_link_libraries(prismaui PUBLIC ${PUI_HARFBUZZ_LIBRARIES})
            endif()
        endif()

        set(PUI_LINUX_HAS_GL3 OFF)
        if (PUI_X11_FOUND AND PUI_GL_FOUND)
            target_compile_definitions(prismaui PRIVATE PRISMAUI_HAS_GLX)
            target_include_directories(prismaui PRIVATE ${PUI_GL_INCLUDE_DIRS})
            target_link_libraries(prismaui PUBLIC ${PUI_GL_LIBRARIES})
            set(PUI_LINUX_HAS_GL3 ON)
        endif()
        if (PUI_WAYLAND_FOUND AND PUI_WAYLAND_EGL_FOUND AND PUI_EGL_FOUND AND PUI_GL_FOUND)
            target_compile_definitions(prismaui PRIVATE PRISMAUI_HAS_EGL)
            target_include_directories(prismaui PRIVATE ${PUI_WAYLAND_EGL_INCLUDE_DIRS} ${PUI_EGL_INCLUDE_DIRS} ${PUI_GL_INCLUDE_DIRS})
            target_link_libraries(prismaui PUBLIC ${PUI_WAYLAND_EGL_LIBRARIES} ${PUI_EGL_LIBRARIES} ${PUI_GL_LIBRARIES})
            set(PUI_LINUX_HAS_GL3 ON)
        endif()
        if (PUI_LINUX_HAS_GL3)
            target_sources(prismaui PRIVATE src/gfx/gl3_linux_backend.cpp)
        endif()
    endif()
endif()

target_include_directories(prismaui PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/include
)

if (NOT EMSCRIPTEN)
    find_package(Threads REQUIRED)
    target_link_libraries(prismaui PUBLIC Threads::Threads)
endif()

if (PRISMAUI_ENABLE_THORVG)
    include(cmake/ThorVG.cmake)
    if (TARGET thorvg::thorvg)
        target_link_libraries(prismaui PRIVATE thorvg::thorvg)
        target_compile_definitions(prismaui PRIVATE PRISMAUI_HAS_THORVG PRISMAUI_HAS_IMAGE_CODECS)
        if (DEFINED PRISMAUI_THORVG_SRC_DIR)
            if (PRISMAUI_USE_EXTERNAL_WEBP)
                target_compile_definitions(prismaui PRIVATE PRISMAUI_USE_EXTERNAL_WEBP)
                set_source_files_properties(src/gfx/image.cpp PROPERTIES
                    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}/thorvg_gen;${PRISMAUI_THORVG_SRC_DIR}/common;${PRISMAUI_THORVG_SRC_DIR}/modules/png/static;${PRISMAUI_THORVG_SRC_DIR}/modules/jpg/static"
                )
            else()
                set_source_files_properties(src/gfx/image.cpp PROPERTIES
                    INCLUDE_DIRECTORIES "${CMAKE_CURRENT_BINARY_DIR}/thorvg_gen;${PRISMAUI_THORVG_SRC_DIR}/common;${PRISMAUI_THORVG_SRC_DIR}/modules/png/static;${PRISMAUI_THORVG_SRC_DIR}/modules/jpg/static;${PRISMAUI_THORVG_SRC_DIR}/modules/webp/static"
                )
            endif()
        endif()
    endif()
endif()

if (MSVC)
    target_compile_options(prismaui PRIVATE /W4 /permissive- /utf-8)
    if (CMAKE_SYSTEM_PROCESSOR MATCHES "^(AMD64|x86_64|X86|i[3-6]86)$")
        set_source_files_properties(src/gfx/software_simd_avx2.cpp PROPERTIES COMPILE_OPTIONS "/arch:AVX2")
    endif()
else()
    target_compile_options(prismaui PRIVATE -Wall -Wextra -Wpedantic)
endif()

if (PRISMAUI_BUILD_EXAMPLES)
    if (WIN32)
        add_executable(prismaui_studio_demo WIN32 examples/studio_demo.cpp)
    else()
        add_executable(prismaui_studio_demo examples/studio_demo.cpp)
    endif()
    target_link_libraries(prismaui_studio_demo PRIVATE prismaui)
    if (EMSCRIPTEN)
        set_target_properties(prismaui_studio_demo PROPERTIES SUFFIX ".html")
    endif()
endif()

if (PRISMAUI_BUILD_TESTS)
    enable_testing()
    include(cmake/Catch2.cmake)

    add_executable(prismaui_tests
        tests/test_core_state_async.cpp
        tests/test_layout_flexbox.cpp
        tests/test_text_input_actions.cpp
        tests/test_gfx_scene_backends.cpp
        tests/test_ui_retained_desktop.cpp
        tests/test_platform_hover.cpp
        tests/test_hardened_invariants.cpp
        tests/test_tablet_input.cpp
        tests/test_software_simd.cpp
        tests/test_image_and_animation.cpp
        tests/test_grid_group_rem_checkerboard.cpp
    )
    target_link_libraries(prismaui_tests PRIVATE prismaui Catch2::Catch2WithMain)
    target_include_directories(prismaui_tests PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
        $<TARGET_PROPERTY:prismaui,INCLUDE_DIRECTORIES>
    )
    target_compile_definitions(prismaui_tests PRIVATE
        $<TARGET_PROPERTY:prismaui,COMPILE_DEFINITIONS>
    )

    if (MSVC)
        target_compile_options(prismaui_tests PRIVATE /W4 /permissive- /utf-8)
    else()
        target_compile_options(prismaui_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()

    if (CMAKE_CROSSCOMPILING OR EMSCRIPTEN)
        add_test(NAME prismaui_tests COMMAND prismaui_tests)
    else()
        include(Catch)
        catch_discover_tests(prismaui_tests DISCOVERY_MODE PRE_TEST)
    endif()
endif()
