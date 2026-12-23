cmake_minimum_required(VERSION 3.24)
project(SwooframeNative VERSION 3.0.2 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(SWOOFRAME_USE_FAKE_CORE "AUTO" CACHE STRING "Core provider binding mode: AUTO, ON, or OFF")
set_property(CACHE SWOOFRAME_USE_FAKE_CORE PROPERTY STRINGS AUTO ON OFF)
option(SWOOFRAME_ENABLE_ASAN "Enable AddressSanitizer instrumentation" OFF)
include(CTest)

if(CMAKE_CXX_COMPILER_ID MATCHES "Clang|GNU")
    add_compile_options(-Wall -Wextra -Wpedantic -Wno-unused-parameter)
    if(WIN32)
        add_compile_definitions(UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    endif()
    if(SWOOFRAME_ENABLE_ASAN)
        add_compile_options(-fsanitize=address -fno-omit-frame-pointer -g)
        add_link_options(-fsanitize=address)
    elseif(CMAKE_BUILD_TYPE STREQUAL "Release")
        add_compile_options(-O2 -ffunction-sections -fdata-sections
            "$<$<COMPILE_LANGUAGE:C,CXX>:-ffile-prefix-map=${CMAKE_SOURCE_DIR}=.>")
        add_link_options(-Wl,--gc-sections)
    endif()
endif()

# 1. Frozen pure-C++20 contracts & header-only deterministic fakes
add_library(swooframe_contracts INTERFACE)
target_include_directories(swooframe_contracts INTERFACE "${CMAKE_CURRENT_SOURCE_DIR}/include")
target_compile_features(swooframe_contracts INTERFACE cxx_std_20)
target_compile_definitions(swooframe_contracts INTERFACE SWOOFRAME_VERSION="${PROJECT_VERSION}")

add_library(swooframe_fakes INTERFACE)
target_link_libraries(swooframe_fakes INTERFACE swooframe_contracts)

# 2. Portable ONNX Runtime C/C++ SDK hook (for Track A M3 offline OCR)
set(SWOOFRAME_ORT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}/runtime/onnxruntime")
if(EXISTS "${SWOOFRAME_ORT_ROOT}/include/onnxruntime_cxx_api.h" AND NOT TARGET swooframe::onnxruntime)
    add_library(swooframe::onnxruntime SHARED IMPORTED)
    set_target_properties(swooframe::onnxruntime PROPERTIES
        INTERFACE_INCLUDE_DIRECTORIES "${SWOOFRAME_ORT_ROOT}/include"
        IMPORTED_LOCATION "${SWOOFRAME_ORT_ROOT}/lib/onnxruntime.dll"
    )
    if(EXISTS "${SWOOFRAME_ORT_ROOT}/lib/libonnxruntime.dll.a")
        set_target_properties(swooframe::onnxruntime PROPERTIES
            IMPORTED_IMPLIB "${SWOOFRAME_ORT_ROOT}/lib/libonnxruntime.dll.a")
    elseif(EXISTS "${SWOOFRAME_ORT_ROOT}/lib/onnxruntime.lib")
        set_target_properties(swooframe::onnxruntime PROPERTIES
            IMPORTED_IMPLIB "${SWOOFRAME_ORT_ROOT}/lib/onnxruntime.lib")
    endif()
endif()

# 3. Qt 6 minimal module set (never linked into swooframe_contracts or pure core modules)
set(SWOOFRAME_QT_COMPONENTS Core Gui Widgets Network Svg PrintSupport)
if(BUILD_TESTING)
    list(APPEND SWOOFRAME_QT_COMPONENTS Test)
endif()
find_package(Qt6 REQUIRED COMPONENTS ${SWOOFRAME_QT_COMPONENTS})

# 4. GoogleTest offline portable bundle (for Track A core & contract unit tests)
if(BUILD_TESTING AND EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/runtime/googletest/CMakeLists.txt")
    set(INSTALL_GTEST OFF CACHE BOOL "" FORCE)
    set(BUILD_GMOCK ON CACHE BOOL "" FORCE)
    set(gtest_force_shared_crt ON CACHE BOOL "" FORCE)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/runtime/googletest" "${CMAKE_BINARY_DIR}/_deps/googletest" EXCLUDE_FROM_ALL)
endif()

# 5. Zero-conflict optional module discovery hooks for parallel Track A & Track B
macro(add_optional_module dir_path)
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/${dir_path}/CMakeLists.txt")
        add_subdirectory("${dir_path}")
    endif()
endmacro()

add_subdirectory("src/common")

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/core/CMakeLists.txt")
    add_subdirectory("src/core")
else()
    foreach(_core_dir IN ITEMS
        config capture detector input annotations ocr translate longshot recorder aitoolbox system)
        add_optional_module("src/core/${_core_dir}")
    endforeach()
endif()

if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/CMakeLists.txt")
    add_subdirectory("src/ui")
else()
    foreach(_ui_dir IN ITEMS
        foundation theme_glass toolbar canvas overlay pin desktop workflows dialogs settings)
        add_optional_module("src/ui/${_ui_dir}")
    endforeach()
endif()

add_optional_module("src/app")

if(BUILD_TESTING)
    add_optional_module("tests/app")
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/core/CMakeLists.txt")
        add_subdirectory("tests/core")
    else()
        file(GLOB _core_test_dirs RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "tests/core/*")
        foreach(_d IN LISTS _core_test_dirs)
            add_optional_module("${_d}")
        endforeach()
    endif()
    if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/tests/ui/CMakeLists.txt")
        add_subdirectory("tests/ui")
    else()
        file(GLOB _ui_test_dirs RELATIVE "${CMAKE_CURRENT_SOURCE_DIR}" "tests/ui/*")
        foreach(_d IN LISTS _ui_test_dirs)
            add_optional_module("${_d}")
        endforeach()
    endif()
endif()
