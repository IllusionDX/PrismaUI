# Fetches and builds ThorVG v1.1.4 as a minimal static C++ library
# (CPU rasterizer + SVG + Lottie + static PNG/JPEG/WebP codecs) via CPM.cmake,
# with zero git submodules in the repository.

include(${CMAKE_CURRENT_LIST_DIR}/CPM.cmake)

CPMAddPackage(
    NAME thorvg
    GITHUB_REPOSITORY thorvg/thorvg
    GIT_TAG v1.1.4
    GIT_SHALLOW TRUE
    DOWNLOAD_ONLY YES
)

if (thorvg_ADDED)
    set(TVG_GEN_DIR "${CMAKE_CURRENT_BINARY_DIR}/thorvg_gen")
    file(MAKE_DIRECTORY "${TVG_GEN_DIR}")

    file(WRITE "${TVG_GEN_DIR}/config.h"
"#pragma once
#define THORVG_VERSION_STRING \"1.1.4\"
#define THORVG_CPU_ENGINE_SUPPORT 1
#define THORVG_SVG_LOADER_SUPPORT 1
#define THORVG_LOTTIE_LOADER_SUPPORT 1
#define THORVG_PNG_LOADER_SUPPORT 1
#define THORVG_JPG_LOADER_SUPPORT 1
#define THORVG_WEBP_LOADER_SUPPORT 1
#define THORVG_FILE_IO_SUPPORT 1
")

    set(TVG_SRC "${thorvg_SOURCE_DIR}/src")
    set(PRISMAUI_THORVG_SRC_DIR "${TVG_SRC}")

    file(GLOB TVG_COMMON_SRCS     "${TVG_SRC}/common/*.cpp")
    file(GLOB TVG_RENDERER_SRCS   "${TVG_SRC}/renderer/*.cpp")
    file(GLOB TVG_CPU_ENGINE_SRCS "${TVG_SRC}/renderer/cpu_engine/*.cpp")
    file(GLOB TVG_RAW_SRCS        "${TVG_SRC}/modules/raw/*.cpp")
    file(GLOB TVG_SVG_SRCS        "${TVG_SRC}/modules/svg/*.cpp")
    file(GLOB TVG_LOTTIE_SRCS     "${TVG_SRC}/modules/lottie/*.cpp")
    file(GLOB TVG_PNG_SRCS        "${TVG_SRC}/modules/png/static/*.cpp")
    file(GLOB TVG_JPG_SRCS        "${TVG_SRC}/modules/jpg/static/*.cpp")
    if (TARGET webp)
        set(PRISMAUI_USE_EXTERNAL_WEBP TRUE)
        set(TVG_WEBP_SRCS "${TVG_SRC}/modules/webp/external/tvgWebpLoader.cpp")
        set(TVG_WEBP_INCLUDE_DIR "${TVG_SRC}/modules/webp/external")
    else()
        set(PRISMAUI_USE_EXTERNAL_WEBP FALSE)
        file(GLOB TVG_WEBP_SRCS
            "${TVG_SRC}/modules/webp/static/*.cpp"
            "${TVG_SRC}/modules/webp/static/dec/*.cpp"
            "${TVG_SRC}/modules/webp/static/dsp/*.cpp"
            "${TVG_SRC}/modules/webp/static/utils/*.cpp"
        )
        set(TVG_WEBP_INCLUDE_DIR "${TVG_SRC}/modules/webp/static")
    endif()

    # ThorVG v1.1.4 defines unsized global `operator new` / `operator delete` at the bottom of
    # `tvgInitializer.cpp` without C++14/C++20 sized `operator delete(void*, size_t)` or aligned overloads,
    # which hijacks host-process allocations in embedded plugins and triggers ASan alloc-dealloc-mismatch.
    # Strip those global operator overrides into a generated translation unit inside the build tree.
    list(FILTER TVG_RENDERER_SRCS EXCLUDE REGEX "tvgInitializer\\.cpp$")
    file(READ "${TVG_SRC}/renderer/tvgInitializer.cpp" TVG_INIT_CONTENT)
    string(REGEX REPLACE "void\\* operator new\\(std::size_t.*" "" TVG_INIT_SANITIZED "${TVG_INIT_CONTENT}")
    set(TVG_INIT_WRAPPED "${TVG_GEN_DIR}/tvgInitializer_sanitized.cpp")
    file(WRITE "${TVG_INIT_WRAPPED}" "${TVG_INIT_SANITIZED}\n")

    add_library(thorvg_static STATIC
        ${TVG_COMMON_SRCS}
        ${TVG_RENDERER_SRCS}
        "${TVG_INIT_WRAPPED}"
        ${TVG_CPU_ENGINE_SRCS}
        ${TVG_RAW_SRCS}
        ${TVG_SVG_SRCS}
        ${TVG_LOTTIE_SRCS}
        ${TVG_PNG_SRCS}
        ${TVG_JPG_SRCS}
        ${TVG_WEBP_SRCS}
    )

    target_include_directories(thorvg_static
        SYSTEM PUBLIC
            "${thorvg_SOURCE_DIR}/inc"
    )

    target_include_directories(thorvg_static
        PRIVATE
            "${TVG_GEN_DIR}"
            "${TVG_SRC}/common"
            "${TVG_SRC}/renderer"
            "${TVG_SRC}/renderer/cpu_engine"
            "${TVG_SRC}/modules/raw"
            "${TVG_SRC}/modules/svg"
            "${TVG_SRC}/modules/lottie"
            "${TVG_SRC}/modules/lottie/rapidjson"
            "${TVG_SRC}/modules/png/static"
            "${TVG_SRC}/modules/jpg/static"
            "${TVG_WEBP_INCLUDE_DIR}"
    )

    if (PRISMAUI_USE_EXTERNAL_WEBP)
        target_link_libraries(thorvg_static PUBLIC webp)
    endif()

    target_compile_definitions(thorvg_static
        PUBLIC
            TVG_STATIC
        PRIVATE
            NOMINMAX
            _USE_MATH_DEFINES
    )

    if (MSVC)
        target_compile_options(thorvg_static PRIVATE /w /utf-8)
    else()
        target_compile_options(thorvg_static PRIVATE -w)
    endif()

    add_library(thorvg::thorvg ALIAS thorvg_static)
endif()
