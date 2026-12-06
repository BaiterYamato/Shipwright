# SDK v1 (D13): catálogo interno do host (acesso interno sem fingerprint, pin por função).
# tools/internal-catalog-nei.txt diz o que um provider com internal_access = "nei-core" pode resolver fora do catálogo
# público e quais funções ele desvia. A cada build o gerador recalcula o pin de cada função desviável a partir do fonte
# deste host e grava <build>/native-sdk/oot_internal_catalog.c (só reescreve se mudou; então só esse .c recompila).
# Os arquivos ficam em soh/native-sdk/catalog, fora das raízes do layout id (soh/soh/native e native-sdk/include).
set(linkspan_internal_list "${CMAKE_SOURCE_DIR}/tools/internal-catalog-nei.txt")
set(linkspan_internal_c "${CMAKE_BINARY_DIR}/native-sdk/oot_internal_catalog.c")
set(linkspan_internal_dir "${CMAKE_SOURCE_DIR}/soh/native-sdk/catalog")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS "${linkspan_internal_list}")
if(NOT EXISTS "${linkspan_internal_c}")
    # O primeiro configure já deixa o arquivo, para o gerador de projeto achar a fonte.
    execute_process(COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/gen-internal-catalog.py"
            --root "${CMAKE_SOURCE_DIR}" --list "${linkspan_internal_list}" --out-c "${linkspan_internal_c}"
        RESULT_VARIABLE linkspan_internal_result)
    if(NOT linkspan_internal_result EQUAL 0)
        message(FATAL_ERROR "gen-internal-catalog.py falhou (${linkspan_internal_result})")
    endif()
endif()
add_custom_target(linkspan_internal_catalog ALL
    COMMAND "${Python3_EXECUTABLE}" "${CMAKE_SOURCE_DIR}/tools/gen-internal-catalog.py"
        --root "${CMAKE_SOURCE_DIR}" --list "${linkspan_internal_list}" --out-c "${linkspan_internal_c}"
    BYPRODUCTS "${linkspan_internal_c}"
    COMMENT "Link-Span: catálogo interno e pins (internal-catalog-nei.txt)"
    VERBATIM)
target_sources(soh PRIVATE "${linkspan_internal_c}" "${linkspan_internal_dir}/OotNativeInternalCatalogLookup.cpp")
target_include_directories(soh PRIVATE "${linkspan_internal_dir}")
add_dependencies(soh linkspan_internal_catalog)

# Confere um pacote de mod nativo contra este build (layout id + lista interna + pins), sem jogo nem DLL.
add_executable(linkspan_native_preflight
    "${CMAKE_SOURCE_DIR}/soh/native-sdk/tools/native_preflight.cpp"
    "${linkspan_internal_c}" "${linkspan_internal_dir}/OotNativeInternalCatalogLookup.cpp")
target_compile_features(linkspan_native_preflight PRIVATE cxx_std_20)
target_include_directories(linkspan_native_preflight PRIVATE "${CMAKE_BINARY_DIR}/native-sdk" "${linkspan_internal_dir}")
target_link_libraries(linkspan_native_preflight PRIVATE shiplua)
add_dependencies(linkspan_native_preflight linkspan_internal_catalog)
if(TARGET oot_layout_id)
    add_dependencies(linkspan_native_preflight oot_layout_id)
endif()
if(MSVC)
    target_compile_options(linkspan_native_preflight PRIVATE /utf-8)
    get_target_property(linkspan_shiplua_runtime shiplua MSVC_RUNTIME_LIBRARY)
    if(linkspan_shiplua_runtime)
        set_property(TARGET linkspan_native_preflight PROPERTY MSVC_RUNTIME_LIBRARY "${linkspan_shiplua_runtime}")
    endif()
endif()

# Gerador e normalizador (unidade) e a lista do host (toda entrada `patch` acha a função e dá pin).
add_test(NAME linkspan_internal_catalog_tests
    COMMAND "${Python3_EXECUTABLE}" -B -m unittest test_internal_catalog -v
    WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}/soh/native-sdk/tests")
# SDK v1 D42: o preflight recusa a faixa api que não inclui a API do host (igual ao ModHost do jogo).
add_test(NAME linkspan_native_preflight_api_host_default
    COMMAND linkspan_native_preflight "${LINKSPAN_SDK_SOURCE_DIR}/tests/fixtures/mods/hello-world")
set_tests_properties(linkspan_native_preflight_api_host_default PROPERTIES
    PASS_REGULAR_EXPRESSION "api: faixa '>=1\\.0\\.0 <2\\.0\\.0' inclui a API do host 1\\.0\\.0"
    FAIL_REGULAR_EXPRESSION "RECUSADO api")
add_test(NAME linkspan_native_preflight_api_host_0_5_0
    COMMAND linkspan_native_preflight --host-api 0.5.0 "${LINKSPAN_SDK_SOURCE_DIR}/tests/fixtures/mods/hello-world")
set_tests_properties(linkspan_native_preflight_api_host_0_5_0 PROPERTIES
    PASS_REGULAR_EXPRESSION "RECUSADO api: a faixa '>=1\\.0\\.0 <2\\.0\\.0' nao inclui a API do host 0\\.5\\.0")
add_test(NAME linkspan_internal_catalog_sync
    COMMAND "${Python3_EXECUTABLE}" -B "${CMAKE_SOURCE_DIR}/tools/gen-internal-catalog.py"
        --root "${CMAKE_SOURCE_DIR}" --list "${linkspan_internal_list}")
