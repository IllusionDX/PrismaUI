# Fetches and builds ThorVG v1.1.4 as a minimal static C++ library (CPU rasterizer + SVG + Lottie loaders)
# via CPM.cmake, with zero git submodules in the repository.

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
#define THORVG_FILE_IO_SUPPORT 1
")

    set(TVG_SRC "${thorvg_SOURCE_DIR}/src")
    file(GLOB TVG_COMMON_SRCS     "${TVG_SRC}/common/*.cpp")
    file(GLOB TVG_RENDERER_SRCS   "${TVG_SRC}/renderer/*.cpp")
    file(GLOB TVG_CPU_ENGINE_SRCS "${TVG_SRC}/renderer/cpu_engine/*.cpp")
    file(GLOB TVG_RAW_SRCS        "${TVG_SRC}/modules/raw/*.cpp")
    file(GLOB TVG_SVG_SRCS        "${TVG_SRC}/modules/svg/*.cpp")
    file(GLOB TVG_LOTTIE_SRCS     "${TVG_SRC}/modules/lottie/*.cpp")

    add_library(thorvg_static STATIC
        ${TVG_COMMON_SRCS}
        ${TVG_RENDERER_SRCS}
        ${TVG_CPU_ENGINE_SRCS}
        ${TVG_RAW_SRCS}
        ${TVG_SVG_SRCS}
        ${TVG_LOTTIE_SRCS}
    )

    target_include_directories(thorvg_static
        PUBLIC
            "${thorvg_SOURCE_DIR}/inc"
        PRIVATE
            "${TVG_GEN_DIR}"
            "${TVG_SRC}/common"
            "${TVG_SRC}/renderer"
            "${TVG_SRC}/renderer/cpu_engine"
            "${TVG_SRC}/modules/raw"
            "${TVG_SRC}/modules/svg"
            "${TVG_SRC}/modules/lottie"
            "${TVG_SRC}/modules/lottie/rapidjson"
    )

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
