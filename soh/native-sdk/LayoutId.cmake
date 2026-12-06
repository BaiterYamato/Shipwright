# SDK v1 (D4): layout id portátil = SHA-256 da tabela medida pela sonda (tools/layout_table.cpp).
# Roda no build, depois da sonda: grava oot_layout_id.h, a tabela e o OotNativeSdk.cmake do config, só quando o
# conteúdo muda (sem recompilar o host à toa).
# Uso: cmake -DTABLE=<tabela> -DOUT_DIR=<build>/native-sdk -DCONFIG=<config> -P LayoutId.cmake
foreach(required TABLE OUT_DIR CONFIG)
    if(NOT DEFINED ${required})
        message(FATAL_ERROR "LayoutId.cmake: falta -D${required}")
    endif()
endforeach()

function(write_if_changed path content)
    if(EXISTS "${path}")
        file(READ "${path}" current)
        if(current STREQUAL content)
            return()
        endif()
    endif()
    file(WRITE "${path}" "${content}")
endfunction()

file(READ "${TABLE}" table)
string(REPLACE "\r\n" "\n" table "${table}")
if(NOT table MATCHES "^linkspan-layout-table 1\n" OR NOT table MATCHES "\nroot ")
    message(FATAL_ERROR "LayoutId.cmake: tabela de layout inválida: ${TABLE}")
endif()
string(SHA256 layout_id "${table}")

write_if_changed("${OUT_DIR}/oot_layout_table.txt" "${table}")
write_if_changed("${OUT_DIR}/oot_layout_id.h" "#pragma once\n#define LINKSPAN_OOT_LAYOUT_ID \"${layout_id}\"\n")
set(base "${OUT_DIR}/${CONFIG}/OotNativeSdk.base.cmake")
if(NOT EXISTS "${base}")
    message(FATAL_ERROR "LayoutId.cmake: falta ${base}")
endif()
file(READ "${base}" sdk)
write_if_changed("${OUT_DIR}/${CONFIG}/OotNativeSdk.cmake" "${sdk}set(OOT_NATIVE_LAYOUT_ID [==[${layout_id}]==])\n")
message(STATUS "Link-Span layout id: ${layout_id}")
