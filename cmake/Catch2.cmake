# Fetches Catch2 v3.7.1 via CPM.cmake when `PRISMAUI_BUILD_TESTS` is enabled.

include(${CMAKE_CURRENT_LIST_DIR}/CPM.cmake)

CPMAddPackage(
    NAME Catch2
    GITHUB_REPOSITORY catchorg/Catch2
    GIT_TAG v3.7.1
    GIT_SHALLOW TRUE
    OPTIONS
        "CATCH_INSTALL_DOCS OFF"
        "CATCH_INSTALL_EXTRAS OFF"
        "CATCH_BUILD_TESTING OFF"
        "BUILD_TESTING OFF"
)

if (Catch2_ADDED)
    list(APPEND CMAKE_MODULE_PATH "${Catch2_SOURCE_DIR}/extras")
    if (TARGET Catch2)
        if (MSVC)
            target_compile_options(Catch2 PRIVATE /w /utf-8)
        else()
            target_compile_options(Catch2 PRIVATE -w)
        endif()
    endif()
endif()
