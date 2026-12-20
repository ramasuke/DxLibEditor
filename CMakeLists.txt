cmake_minimum_required(VERSION 3.24)
project(DxLibEditor VERSION 0.1.0 LANGUAGES CXX C RC)

if(NOT MSVC)
	message(FATAL_ERROR "DxLibEditor needs MSVC (x64). Run CMake from the x64 Native Tools prompt.")
endif()

set(DXE_DXLIB_DIR ${CMAKE_CURRENT_SOURCE_DIR}/external/dxlib CACHE PATH "DX Library folder")
if(NOT EXISTS ${DXE_DXLIB_DIR}/src/DxModelRead.h)
	message(FATAL_ERROR "DX Library is missing. Run: powershell -ExecutionPolicy Bypass -File scripts/fetch_dxlib.ps1")
endif()

option(DXE_BUILD_EDITOR "Build the editor window (otherwise only the command line tool)" ON)
option(DXE_BUILD_TESTS "Build the tests" ${PROJECT_IS_TOP_LEVEL})

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
# DX ライブラリの /MD 版に合わせる。
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>DLL")
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/bin)

add_library(dxe_options INTERFACE)
target_compile_options(dxe_options INTERFACE /utf-8 /W4 /permissive- /MP)
# 中間モデルの構造体は UNICODE かどうかで並びが変わる。全体で必ずそろえる。
target_compile_definitions(dxe_options INTERFACE UNICODE _UNICODE NOMINMAX)

include(cmake/Dependencies.cmake)
add_subdirectory(core)
add_subdirectory(mv1)
add_subdirectory(cli)
if(DXE_BUILD_EDITOR)
	add_subdirectory(editor)
endif()
if(DXE_BUILD_TESTS)
	enable_testing()
	add_subdirectory(tests)
endif()
include(cmake/Package.cmake)
