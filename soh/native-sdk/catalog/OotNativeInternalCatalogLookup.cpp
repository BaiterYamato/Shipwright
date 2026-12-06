#include "OotNativeInternalCatalog.h"

#include <algorithm>

namespace ShipLuaHost {

const LinkSpanInternalSymbol* FindOotInternalSymbol(const LinkSpanInternalSymbol* table, size_t count,
                                                    std::string_view name) {
    if (!table || !count) return nullptr;
    const auto end = table + count;
    // Tabela em ordem de strcmp: compara como bytes sem sinal, igual ao gerador.
    const auto found = std::lower_bound(table, end, name, [](const LinkSpanInternalSymbol& entry, std::string_view key) {
        return std::string_view(entry.name) < key;
    });
    if (found == end || std::string_view(found->name) != name) return nullptr;
    return found;
}

bool OotInternalListed(std::string_view name) {
    return FindOotInternalSymbol(LinkSpan_InternalSymbols, LinkSpan_InternalSymbolCount, name) != nullptr;
}

std::string OotInternalPin(std::string_view name) {
    const auto* entry = FindOotInternalSymbol(LinkSpan_InternalSymbols, LinkSpan_InternalSymbolCount, name);
    return entry && entry->pin ? std::string(entry->pin) : std::string();
}

} // namespace ShipLuaHost
