// SDK v1 (D13): confere um pacote de mod nativo contra este build do host sem abrir o jogo nem a DLL.
// Usa o mesmo PreflightNativeProvider do core, o layout id deste build (oot_layout_id.h) e o catálogo interno
// gerado neste build (oot_internal_catalog.c). Sai 0 quando o soh.exe deste build aceitaria o pacote e todos os
// pins batem; 1 quando recusaria ou algum desvio seria recusado; 2 em erro de uso.
#include <filesystem>
#include <iostream>
#include <memory>
#include <string>

#include "oot_layout_id.h"
#include "OotNativeInternalCatalog.h"
#include "shiplua/manifest/ManifestParser.h"
#include "shiplua/native/NativeProvider.h"

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "uso: linkspan_native_preflight <pasta do mod>\n";
        return 2;
    }
    const std::filesystem::path dir = argv[1];
    const auto manifest = ShipLua::ParseManifestFile((dir / "manifest.toml").string());
    if (!manifest.isOk()) {
        std::cout << "RECUSADO manifesto: " << manifest.message << '\n';
        return 1;
    }
    for (const auto& warning : manifest.value->warnings) std::cout << "AVISO manifesto: " << warning << '\n';
    ShipLua::NativeProviderPolicy policy;
    policy.enabled = true;
    auto symbols = std::make_shared<ShipLua::NativePublicSymbols>();
    symbols->layoutId = LINKSPAN_OOT_LAYOUT_ID;
    symbols->resolve = [](const char*, uintptr_t*) { return SHIP_NATIVE_UNSUPPORTED; };
    policy.publicSymbols = symbols;
    auto hatch = std::make_shared<ShipLua::NativeEscapeHatch>();
    hatch->resolve = [](const char*, uintptr_t*) { return SHIP_NATIVE_UNSUPPORTED; };
    hatch->internalAccess = LinkSpan_InternalAccess;
    hatch->internalListed = ShipLuaHost::OotInternalListed;
    hatch->internalPin = ShipLuaHost::OotInternalPin;
    policy.escapeHatch = hatch;
    const auto preflight = ShipLua::PreflightNativeProvider(*manifest.value, dir, policy);
    std::cout << "host: layout " << LINKSPAN_OOT_LAYOUT_ID << ", lista interna '" << LinkSpan_InternalAccess << "' ("
              << LinkSpan_InternalSymbolCount << " nomes)\n";
    if (!preflight.isOk()) {
        std::cout << "RECUSADO: " << preflight.message << '\n';
        return 1;
    }
    const auto& provider = *manifest.value->provider;
    std::cout << "mod " << manifest.value->id << ": abi " << provider.abiVersion << ", internal_access '"
              << provider.internalAccess << "', host_fingerprints " << provider.hostFingerprints.size() << ", "
              << preflight.value->pins.size() << " pins\n";
    for (const auto& problem : preflight.value->pinProblems) std::cout << "PIN: " << problem << '\n';
    if (!preflight.value->pinProblems.empty()) {
        std::cout << "RECUSADO: " << preflight.value->pinProblems.size()
                  << " pin(s) divergente(s); todo install_patch do provider seria recusado\n";
        return 1;
    }
    std::cout << "ACEITO: o host deste build carrega o provider e aceita os " << preflight.value->pins.size()
              << " pins\n";
    return 0;
}
