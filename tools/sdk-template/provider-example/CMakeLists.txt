cmake_minimum_required(VERSION 3.26)
project(LinkSpanProviderExample LANGUAGES CXX)

set(OOT_NATIVE_SDK "" CACHE FILEPATH "Optional local host OotNativeSdk.cmake (when building without the SDK ZIP)")
if(OOT_NATIVE_SDK)
    include("${OOT_NATIVE_SDK}")
    set(_linkspan_layout_id "${OOT_NATIVE_LAYOUT_ID}")
    set(_linkspan_include_dirs "")
    foreach(_dir IN LISTS OOT_NATIVE_INCLUDE_DIRS)
        if(EXISTS "${_dir}")
            list(APPEND _linkspan_include_dirs "${_dir}")
        endif()
    endforeach()
    if(NOT TARGET LinkSpan::OotSdk)
        add_library(LinkSpan::OotSdk INTERFACE IMPORTED)
        set_target_properties(LinkSpan::OotSdk PROPERTIES
            INTERFACE_INCLUDE_DIRECTORIES "${_linkspan_include_dirs}"
            INTERFACE_COMPILE_DEFINITIONS "${OOT_NATIVE_COMPILE_DEFINITIONS}"
            INTERFACE_COMPILE_FEATURES cxx_std_20
            INTERFACE_COMPILE_OPTIONS "/utf-8;/Zc:preprocessor;/fp:precise;/fp:except-")
    endif()
else()
    find_package(LinkSpanOotSdk CONFIG REQUIRED)
    set(_linkspan_layout_id "${LinkSpanOotSdk_LAYOUT_ID}")
endif()

add_library(linkspan_sdk_probe SHARED provider.cpp)
target_link_libraries(linkspan_sdk_probe PRIVATE LinkSpan::OotSdk)
set_target_properties(linkspan_sdk_probe PROPERTIES MSVC_RUNTIME_LIBRARY MultiThreaded)
foreach(config Debug Release RelWithDebInfo MinSizeRel)
    string(TOUPPER "${config}" upper)
    set_target_properties(linkspan_sdk_probe PROPERTIES
        RUNTIME_OUTPUT_DIRECTORY_${upper} "${CMAKE_BINARY_DIR}/mod/provider")
endforeach()

file(READ "${CMAKE_CURRENT_SOURCE_DIR}/manifest.toml" _manifest_text)
if(_linkspan_layout_id AND NOT _manifest_text MATCHES "host_layout_id")
    string(STRIP "${_manifest_text}" _manifest_text)
    set(_manifest_text "${_manifest_text}\nhost_layout_id = \"${_linkspan_layout_id}\"\n")
endif()
file(WRITE "${CMAKE_BINARY_DIR}/mod/manifest.toml" "${_manifest_text}")
configure_file(main.lua "${CMAKE_BINARY_DIR}/mod/main.lua" COPYONLY)
