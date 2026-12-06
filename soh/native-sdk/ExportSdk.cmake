# Fixture portátil; não depende de layouts/MSVC nem substitui a carga real da DLL.
add_executable(oot_native_dmr_icon_fixture_tests "${CMAKE_SOURCE_DIR}/soh/native-sdk/tests/DmrIconFixtureTests.cpp")
target_compile_features(oot_native_dmr_icon_fixture_tests PRIVATE cxx_std_20)
add_test(NAME oot_native_dmr_icon_fixture_tests COMMAND oot_native_dmr_icon_fixture_tests)

# SDK local de headers; o mod é um projeto separado e não linka o jogo.
# SDK v1 (D4): o layout id é o SHA-256 de uma tabela medida pelo compilador (LayoutId.cmake), não do texto dos
# headers. As raízes são as structs/unions dos headers C da superfície: as structs z64 expostas pelo serviço engine
# (soh/include), os contratos de serviço (soh/soh/native), o SDK (soh/native-sdk/include) e a ABI
# (shiplua/native). Os tipos do libultraship entram pelo que essas structs usam (por valor, array ou ponteiro).
file(GLOB_RECURSE layout_headers CONFIGURE_DEPENDS
    "${CMAKE_SOURCE_DIR}/soh/include/*.h"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/*.h"
    "${CMAKE_SOURCE_DIR}/soh/native-sdk/include/*.h"
    "${LINKSPAN_SDK_SOURCE_DIR}/include/shiplua/native/*.h")
list(SORT layout_headers)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${layout_headers})

# Contract-only SDK checks compile as both C and C++, without linking the host.
add_executable(oot_graphics_contract_c "${CMAKE_SOURCE_DIR}/soh/native-sdk/tests/GraphicsContractC.c")
add_executable(oot_graphics_contract_cpp "${CMAKE_SOURCE_DIR}/soh/native-sdk/tests/GraphicsContractCpp.cpp")
foreach(contract_target oot_graphics_contract_c oot_graphics_contract_cpp)
    target_include_directories(${contract_target} PRIVATE
        "${CMAKE_SOURCE_DIR}/soh/native-sdk/include"
        "${LINKSPAN_SDK_SOURCE_DIR}/include")
    add_test(NAME ${contract_target} COMMAND ${contract_target})
endforeach()
target_compile_features(oot_graphics_contract_c PRIVATE c_std_11)
target_compile_features(oot_graphics_contract_cpp PRIVATE cxx_std_17)

set(native_sdk_dir "${CMAKE_BINARY_DIR}/native-sdk")
file(MAKE_DIRECTORY "${native_sdk_dir}")
target_include_directories(soh PRIVATE "${native_sdk_dir}")
set(oot_native_sdk_text
"set(OOT_NATIVE_INCLUDE_DIRS [==[$<TARGET_PROPERTY:soh,INCLUDE_DIRECTORIES>;${CMAKE_SOURCE_DIR}/soh/soh/native;${CMAKE_SOURCE_DIR}/soh/native-sdk/include]==])
set(OOT_NATIVE_COMPILE_DEFINITIONS [==[$<TARGET_PROPERTY:soh,COMPILE_DEFINITIONS>]==])
")
if(MSVC)
    # Raízes geradas no configure (o glob acima reconfigura quando um header entra ou sai); a tabela e o id saem no
    # build, medidos pelo mesmo compilador e com os mesmos include dirs/definições que o SDK entrega aos mods.
    execute_process(
        COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_SOURCE_DIR}/soh/native-sdk/tools/layout_roots.py"
            --out "${native_sdk_dir}/oot_layout_probe.inc"
            --root "${CMAKE_SOURCE_DIR}/soh/include=**/*.h" --exclude libc --exclude tables
            --root "${CMAKE_SOURCE_DIR}/soh/soh/native=*.h"
            --root "${CMAKE_SOURCE_DIR}/soh/native-sdk/include=*.h"
            --root "${LINKSPAN_SDK_SOURCE_DIR}/include=shiplua/native/*.h"
        RESULT_VARIABLE layout_roots_result)
    if(NOT layout_roots_result EQUAL 0)
        message(FATAL_ERROR "layout_roots.py falhou (${layout_roots_result})")
    endif()
    add_executable(oot_layout_table "${CMAKE_SOURCE_DIR}/soh/native-sdk/tools/layout_table.cpp")
    target_compile_features(oot_layout_table PRIVATE cxx_std_20)
    target_include_directories(oot_layout_table PRIVATE
        "${native_sdk_dir}"
        "$<TARGET_PROPERTY:soh,INCLUDE_DIRECTORIES>"
        "${CMAKE_SOURCE_DIR}/soh/soh/native"
        "${CMAKE_SOURCE_DIR}/soh/native-sdk/include")
    target_compile_definitions(oot_layout_table PRIVATE "$<TARGET_PROPERTY:soh,COMPILE_DEFINITIONS>")
    target_compile_options(oot_layout_table PRIVATE /utf-8 /Zc:preprocessor /Zi)
    target_link_options(oot_layout_table PRIVATE /DEBUG:FULL /OPT:NOREF /INCREMENTAL:NO)
    target_link_libraries(oot_layout_table PRIVATE dbghelp)
    file(GENERATE OUTPUT "${native_sdk_dir}/$<CONFIG>/OotNativeSdk.base.cmake" CONTENT "${oot_native_sdk_text}")
    add_custom_target(oot_layout_id ALL
        COMMAND oot_layout_table "${native_sdk_dir}/$<CONFIG>/oot_layout_table.txt"
        COMMAND "${CMAKE_COMMAND}" "-DTABLE=${native_sdk_dir}/$<CONFIG>/oot_layout_table.txt"
            "-DOUT_DIR=${native_sdk_dir}" "-DCONFIG=$<CONFIG>"
            -P "${CMAKE_SOURCE_DIR}/soh/native-sdk/LayoutId.cmake"
        DEPENDS oot_layout_table
        COMMENT "Link-Span: layout id portátil (tabela sizeof/offsetof)"
        VERBATIM)
    add_dependencies(soh oot_layout_id)
    # Portabilidade (outro diretório/caminho, comentários) e cobertura (campo num tipo LUS, /Zp) do id.
    add_test(NAME oot_native_layout_id COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/soh/native-sdk/tests/test_layout_id.py"
        --sdk "${native_sdk_dir}/$<CONFIG>/OotNativeSdk.cmake"
        --table "${native_sdk_dir}/$<CONFIG>/oot_layout_table.txt"
        --project "${CMAKE_SOURCE_DIR}/soh/native-sdk/tests/layout-id"
        --probe-source "${CMAKE_SOURCE_DIR}/soh/native-sdk/tools/layout_table.cpp"
        --roots-script "${CMAKE_SOURCE_DIR}/soh/native-sdk/tools/layout_roots.py"
        --source-root "${CMAKE_SOURCE_DIR}" --sdk-source "${LINKSPAN_SDK_SOURCE_DIR}"
        --lus-header "libultraship/libultra/controller.h" --lus-type "OSContPad"
        --lus-anchor "CONTROLLERBUTTONS_T button;"
        --output "${CMAKE_BINARY_DIR}/layout-id-test" --cmake "${CMAKE_COMMAND}" --generator "${CMAKE_GENERATOR}")
    set_tests_properties(oot_native_layout_id PROPERTIES TIMEOUT 1800)
else()
    # Fora do MSVC ainda não há sonda (dbghelp): mantém o id antigo, que NÃO é portátil (texto dos headers +
    # toolchain). Registrado como limite do SDK v1.
    message(WARNING "Link-Span: layout id portátil só no MSVC; usando o cálculo antigo (não portátil)")
    set(layout_material "oot-native-v2;${CMAKE_SIZEOF_VOID_P};${CMAKE_CXX_COMPILER_ID};${CMAKE_CXX_COMPILER_VERSION};${CMAKE_GENERATOR_PLATFORM};${CMAKE_CXX_FLAGS};${CMAKE_CXX_FLAGS_RELEASE}")
    foreach(header IN LISTS layout_headers)
        file(READ "${header}" header_text)
        string(REPLACE "\r\n" "\n" header_text "${header_text}")
        string(SHA256 header_hash "${header_text}")
        string(APPEND layout_material "${header_hash}")
    endforeach()
    string(SHA256 layout_id "${layout_material}")
    file(WRITE "${native_sdk_dir}/oot_layout_id.h"
        "#pragma once\n#define LINKSPAN_OOT_LAYOUT_ID \"${layout_id}\"\n")
    file(GENERATE OUTPUT "${native_sdk_dir}/$<CONFIG>/OotNativeSdk.cmake" CONTENT
        "${oot_native_sdk_text}set(OOT_NATIVE_LAYOUT_ID [==[${layout_id}]==])\n")
endif()

add_executable(oot_native_engine_tests
    "${CMAKE_SOURCE_DIR}/soh/native-sdk/tests/EngineTests.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeEngine.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeSceneQuery.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeRegistry.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeScenes.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeHooks.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativePlayerAction.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativePlayerQuads.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativePlayerBody.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeSave.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeItems.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeRando.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeAnchor.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeView.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeLights.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeWorld.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeSkeletons.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeText.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeJsonTypes.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativePublicSymbolsLookup.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeAudioMix.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeEscape.cpp")
target_include_directories(oot_native_engine_tests PRIVATE
    "$<TARGET_PROPERTY:soh,INCLUDE_DIRECTORIES>"
    "${CMAKE_SOURCE_DIR}/soh/soh/native")
target_compile_definitions(oot_native_engine_tests PRIVATE "$<TARGET_PROPERTY:soh,COMPILE_DEFINITIONS>")
target_link_libraries(oot_native_engine_tests PRIVATE shiplua)
if(MSVC)
    set_property(TARGET oot_native_engine_tests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
add_test(NAME oot_native_engine_tests COMMAND oot_native_engine_tests)
if(TARGET oot_layout_id)
    add_dependencies(oot_native_engine_tests oot_layout_id)
endif()

add_executable(oot_native_registry_tests
    "${CMAKE_SOURCE_DIR}/soh/native-sdk/tests/RegistryTests.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeRegistry.cpp")
target_include_directories(oot_native_registry_tests PRIVATE
    "$<TARGET_PROPERTY:soh,INCLUDE_DIRECTORIES>"
    "${CMAKE_SOURCE_DIR}/soh/soh/native")
target_compile_definitions(oot_native_registry_tests PRIVATE "$<TARGET_PROPERTY:soh,COMPILE_DEFINITIONS>")
target_link_libraries(oot_native_registry_tests PRIVATE shiplua)
if(MSVC)
    set_property(TARGET oot_native_registry_tests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
add_test(NAME oot_native_registry_tests COMMAND oot_native_registry_tests)

# RFC 0032: ponte do hook oot.input.pad contra um registro real, sem o jogo.
add_executable(oot_native_input_pad_tests
    "${CMAKE_SOURCE_DIR}/soh/native-sdk/tests/InputPadTests.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeInputPad.cpp")
target_include_directories(oot_native_input_pad_tests PRIVATE
    "$<TARGET_PROPERTY:soh,INCLUDE_DIRECTORIES>"
    "${CMAKE_SOURCE_DIR}/soh/soh/native")
target_compile_definitions(oot_native_input_pad_tests PRIVATE "$<TARGET_PROPERTY:soh,COMPILE_DEFINITIONS>")
target_link_libraries(oot_native_input_pad_tests PRIVATE shiplua)
if(MSVC)
    set_property(TARGET oot_native_input_pad_tests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
add_test(NAME oot_native_input_pad_tests COMMAND oot_native_input_pad_tests)

add_executable(oot_native_scenes_tests
    "${CMAKE_SOURCE_DIR}/soh/native-sdk/tests/SceneRegistryTests.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeScenes.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeJsonTypes.cpp")
target_include_directories(oot_native_scenes_tests PRIVATE
    "$<TARGET_PROPERTY:soh,INCLUDE_DIRECTORIES>"
    "${CMAKE_SOURCE_DIR}/soh/soh/native")
target_compile_definitions(oot_native_scenes_tests PRIVATE "$<TARGET_PROPERTY:soh,COMPILE_DEFINITIONS>")
target_link_libraries(oot_native_scenes_tests PRIVATE shiplua)
if(MSVC)
    set_property(TARGET oot_native_scenes_tests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
add_test(NAME oot_native_scenes_tests COMMAND oot_native_scenes_tests)
if(MSVC AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    add_test(NAME oot_native_independent_mod COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/soh/native-sdk/tests/test_independent.py"
        --probe $<TARGET_FILE:oot_native_engine_tests> --host $<TARGET_FILE:soh>
        --sdk "${native_sdk_dir}/$<CONFIG>/OotNativeSdk.cmake"
        --example "${CMAKE_SOURCE_DIR}/soh/native-sdk/example"
        --output "${CMAKE_BINARY_DIR}/native-packages" --cmake "${CMAKE_COMMAND}"
        --generator "${CMAKE_GENERATOR}" --make-program "${CMAKE_MAKE_PROGRAM}")
    add_test(NAME oot_native_public_probe COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/soh/native-sdk/tests/test_public_probe.py"
        --probe $<TARGET_FILE:oot_native_engine_tests>
        --sdk "${native_sdk_dir}/$<CONFIG>/OotNativeSdk.cmake"
        --source "${CMAKE_SOURCE_DIR}/soh/native-sdk/tests/public-probe"
        --output "${CMAKE_BINARY_DIR}/native-packages" --cmake "${CMAKE_COMMAND}"
        --generator "${CMAKE_GENERATOR}" --make-program "${CMAKE_MAKE_PROGRAM}")
    # Cascas do conteúdo que saiu do exe (RFC 0029 F4): fora do RC e sem prova em jogo, mas compiladas a cada CI
    # contra o SDK do mesmo build para não apodrecerem.
    add_test(NAME oot_native_mod_shells COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/soh/native-sdk/tests/test_mod_shells.py"
        --sdk "${native_sdk_dir}/$<CONFIG>/OotNativeSdk.cmake" --host $<TARGET_FILE:soh>
        --shell "${CMAKE_SOURCE_DIR}/soh/native-sdk/mm-base"
        --shell "${CMAKE_SOURCE_DIR}/soh/native-sdk/mm-forms"
        --shell "${CMAKE_SOURCE_DIR}/soh/native-sdk/puppets"
        --cmake "${CMAKE_COMMAND}" --generator "${CMAKE_GENERATOR}" --make-program "${CMAKE_MAKE_PROGRAM}")
    set_tests_properties(oot_native_mod_shells PROPERTIES TIMEOUT 1800)
    # RFC 0032: ferramenta fora dos releases, compilada contra o SDK e testada sem jogo.
    add_test(NAME oot_native_playtest_tool COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/soh/native-sdk/tests/test_mod_shells.py"
        --sdk "${native_sdk_dir}/$<CONFIG>/OotNativeSdk.cmake" --host $<TARGET_FILE:soh>
        --shell "${CMAKE_SOURCE_DIR}/soh/native-sdk/tools/playtest/agent"
        --cmake "${CMAKE_COMMAND}" --generator "${CMAKE_GENERATOR}" --make-program "${CMAKE_MAKE_PROGRAM}"
        --ctest "${CMAKE_CTEST_COMMAND}"
        --python-tests "${CMAKE_SOURCE_DIR}/soh/native-sdk/tools/playtest/mcp/tests")
    set_tests_properties(oot_native_playtest_tool PROPERTIES TIMEOUT 1800)
endif()

# Escape hatch (COREEXT-008, RFC 0023): MinHook v1.3.4 compilada direto das fontes, sem o
# CMakeLists dela (que mexe em BUILD_SHARED_LIBS e instala), e soh.symbols gerado do PDB.
if(WIN32 AND CMAKE_SIZEOF_VOID_P EQUAL 8)
    include(FetchContent)
    FetchContent_Declare(linkspan_minhook
        GIT_REPOSITORY https://github.com/TsudaKageyu/minhook.git
        GIT_TAG c3fcafdc10146beb5919319d0683e44e3c30d537
        SOURCE_SUBDIR linkspan-sem-cmake)
    FetchContent_MakeAvailable(linkspan_minhook)
    add_library(linkspan_minhook STATIC
        "${linkspan_minhook_SOURCE_DIR}/src/buffer.c"
        "${linkspan_minhook_SOURCE_DIR}/src/hook.c"
        "${linkspan_minhook_SOURCE_DIR}/src/trampoline.c"
        "${linkspan_minhook_SOURCE_DIR}/src/hde/hde64.c")
    target_include_directories(linkspan_minhook
        PUBLIC "${linkspan_minhook_SOURCE_DIR}/include"
        PRIVATE "${linkspan_minhook_SOURCE_DIR}/src" "${linkspan_minhook_SOURCE_DIR}/src/hde")
    get_target_property(soh_runtime soh MSVC_RUNTIME_LIBRARY)
    if(soh_runtime)
        set_property(TARGET linkspan_minhook PROPERTY MSVC_RUNTIME_LIBRARY "${soh_runtime}")
    endif()
    target_link_libraries(soh PRIVATE linkspan_minhook psapi)

    add_executable(linkspan_symdump "${CMAKE_SOURCE_DIR}/soh/native-sdk/tools/symdump.cpp")
    target_compile_features(linkspan_symdump PRIVATE cxx_std_17)
    target_link_libraries(linkspan_symdump PRIVATE dbghelp bcrypt)
    # Fora do ALL: rode antes de empacotar ou testar o escape hatch.
    add_custom_target(soh_symbols
        COMMAND linkspan_symdump "$<TARGET_FILE:soh>" "$<TARGET_FILE_DIR:soh>/soh.symbols"
        DEPENDS soh linkspan_symdump
        VERBATIM)
    add_test(NAME linkspan_public_symbols_pe COMMAND "${Python3_EXECUTABLE}"
        "${CMAKE_SOURCE_DIR}/tools/check-public-symbols.py"
        --exe "$<TARGET_FILE:soh>" --symbols "$<TARGET_FILE_DIR:soh>/soh.symbols")
    set_tests_properties(linkspan_public_symbols_pe PROPERTIES SKIP_RETURN_CODE 77)

    # The software rasterizer exercises the embedded shader without starting the game.
    set(spatial_upscale_test "${CMAKE_SOURCE_DIR}/libultraship/tests/fast/spatial_upscale_test.cpp")
    if(EXISTS "${spatial_upscale_test}")
        add_executable(linkspan_spatial_upscale_warp_tests "${spatial_upscale_test}")
        target_compile_features(linkspan_spatial_upscale_warp_tests PRIVATE cxx_std_17)
        target_compile_options(linkspan_spatial_upscale_warp_tests PRIVATE $<$<AND:$<CONFIG:Release>,$<CXX_COMPILER_ID:MSVC>>:/UNDEBUG>)
        target_include_directories(linkspan_spatial_upscale_warp_tests PRIVATE
            "${CMAKE_SOURCE_DIR}/libultraship/src/fast/backends")
        target_link_libraries(linkspan_spatial_upscale_warp_tests PRIVATE d3d11 d3dcompiler)
        add_test(NAME linkspan_spatial_upscale_warp_tests COMMAND linkspan_spatial_upscale_warp_tests)
    endif()

    set(screen_projection_test_src "${CMAKE_SOURCE_DIR}/libultraship/tests/fast/screen_projection_test.cpp")
    if(EXISTS "${screen_projection_test_src}" AND NOT TARGET screen_projection_test)
        add_executable(screen_projection_test "${screen_projection_test_src}")
        target_compile_features(screen_projection_test PRIVATE cxx_std_17)
        target_include_directories(screen_projection_test PRIVATE
            "${CMAKE_SOURCE_DIR}/libultraship/include")
        add_test(NAME screen_projection_test COMMAND screen_projection_test)
    endif()
endif()

# RFC 0029: gerador do catálogo público e da retenção; o sync falha quando functions.h/variables.h mudam sem
# regenerar (era assim que faltavam os três AudioLoad_*).
add_test(NAME linkspan_host_keep_generator
    COMMAND "${Python3_EXECUTABLE}" -m unittest discover -s "${CMAKE_SOURCE_DIR}/tools/tests" -v)
add_test(NAME linkspan_host_keep_sync
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/gen-host-keep.py" --root "${CMAKE_SOURCE_DIR}" --check)

# SDK v1 (SDK-V1-API, D3/D6/D7/D2): níveis estável/experimental/interno completos e coerentes entre headers e docs;
# lista "Correções do loader" com as correções decididas.
add_test(NAME linkspan_api_levels
    COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_SOURCE_DIR}/soh/native-sdk/tests/test_api_levels.py"
        --source "${CMAKE_SOURCE_DIR}")
# SDK v1 (revisão I1): o teste do HOSTCLEAN dá o mesmo resultado com Mouse.cpp em LF ou CRLF.
add_test(NAME oot_hostclean_eol_tests
    COMMAND "${Python3_EXECUTABLE}" -I "${CMAKE_SOURCE_DIR}/soh/tests/test_hostclean.py"
        --selftest-eol --source "${CMAKE_SOURCE_DIR}")

# PLAYTEST-MCP-002: contagens/epoch sem ROM, no mesmo SDK do host.
add_executable(oot_native_scene_query_tests
    "${CMAKE_SOURCE_DIR}/soh/native-sdk/tests/SceneQueryTests.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/native/OotNativeSceneQuery.cpp")
target_include_directories(oot_native_scene_query_tests PRIVATE "$<TARGET_PROPERTY:soh,INCLUDE_DIRECTORIES>")
target_compile_definitions(oot_native_scene_query_tests PRIVATE "$<TARGET_PROPERTY:soh,COMPILE_DEFINITIONS>")
if(MSVC)
    set_property(TARGET oot_native_scene_query_tests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
add_test(NAME oot_native_scene_query_tests COMMAND oot_native_scene_query_tests)
if(TARGET oot_layout_id)
    add_dependencies(oot_native_scene_query_tests oot_layout_id)
endif()

# SDK-V1-SAVECOMPAT (D9): save no formato do 9.3.0, seção larga e item de mod fora de "base", sem jogo.
add_executable(oot_save_compat_tests
    "${CMAKE_SOURCE_DIR}/soh/native-sdk/tests/SaveCompatTests.cpp"
    "${CMAKE_SOURCE_DIR}/soh/soh/unbound/SaveWideFields.cpp")
target_include_directories(oot_save_compat_tests PRIVATE "$<TARGET_PROPERTY:soh,INCLUDE_DIRECTORIES>")
target_compile_definitions(oot_save_compat_tests PRIVATE "$<TARGET_PROPERTY:soh,COMPILE_DEFINITIONS>")
target_link_libraries(oot_save_compat_tests PRIVATE shiplua)
if(MSVC)
    set_property(TARGET oot_save_compat_tests PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()
add_test(NAME oot_save_compat_tests
    COMMAND oot_save_compat_tests "${CMAKE_SOURCE_DIR}/soh/native-sdk/tests/save-compat")
