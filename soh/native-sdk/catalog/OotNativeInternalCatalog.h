#ifndef LINKSPAN_OOT_INTERNAL_CATALOG_H
#define LINKSPAN_OOT_INTERNAL_CATALOG_H

#include <stddef.h>

/* SDK v1 (D13): catálogo interno do host. Gerado a cada build por tools/gen-internal-catalog.py a partir de
 * tools/internal-catalog-nei.txt (<build>/native-sdk/oot_internal_catalog.c). Ordem de strcmp. `pin` é o SHA-256 do
 * fonte normalizado da função neste host (linkspan_source_pin.py), ou NULL para nome que só resolve. */
typedef struct LinkSpanInternalSymbol {
    const char* name;
    const char* pin;
} LinkSpanInternalSymbol;

#ifdef __cplusplus
extern "C" {
#endif
extern const char LinkSpan_InternalAccess[];
extern const LinkSpanInternalSymbol LinkSpan_InternalSymbols[];
extern const size_t LinkSpan_InternalSymbolCount;
#ifdef __cplusplus
}

#include <string>
#include <string_view>

namespace ShipLuaHost {
// Busca binária por nome exato; nullptr se não houver.
const LinkSpanInternalSymbol* FindOotInternalSymbol(const LinkSpanInternalSymbol* table, size_t count,
                                                    std::string_view name);
// Os do soh.exe: LinkSpan_InternalSymbols.
bool OotInternalListed(std::string_view name);
std::string OotInternalPin(std::string_view name);
} // namespace ShipLuaHost
#endif
#endif
