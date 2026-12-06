#pragma once

// HOST-SLIM-002 A2: núcleo puro do contrato gráfico V1 (graphics-contract.md). Sem tipos do jogo: o lado do jogo
// (OotNativeGraphicsGame.cpp) e o executor do grafo (WorldPass.cpp) entram por pontes. Tudo na thread do jogo.

#include <array>
#include <cstdint>
#include <map>
#include <memory>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "../../native-sdk/include/oot_graphics_hooks.h"
#include "../../native-sdk/include/oot_graphics_services.h"

namespace ShipLuaHost {

// Ponto interno usado só para identificar o dono no acquire (1a). Nunca é despachado.
inline constexpr const char* kOotGraphicsOwnerProbePoint = "linkspan.oot.graphics.owner";

// Tabelas publicadas na policy (OotNativeEngine.cpp).
const ShipOotEnvironmentV1& GetOotNativeEnvironmentService();
const ShipOotSnapshotsV1& GetOotNativeSnapshotsService();
const ShipOotMaterialsV1& GetOotNativeMaterialsService();
const ShipOotWorldGraphsV1& GetOotNativeWorldGraphsService();
const ShipOotFogBoxServiceV1& GetOotNativeFogBoxService();

// Thread do jogo, como os outros serviços (InitializeOotNativeEngine). Reabre a janela de acquire.
void InitializeOotGraphics(std::thread::id gameThread);
// onProviderUnload, depois de BlockOotServiceOwner: remove tudo do dono e invalida os handles dele.
void ReleaseOotGraphicsOwner(std::string_view owner);
// A janela de acquire vai do boot ao primeiro quadro do jogo. O core não expõe a fase de init de um provider
// sem mudar a ABI; todos os inits rodam nesse intervalo, e dentro de um Dispatch o acquire é recusado.
void CloseOotGraphicsAcquireWindow();
bool OotGraphicsAcquireWindowOpen();
// Testes: estado limpo e janela de acquire aberta.
void ResetOotGraphicsForTests();

// Lado do jogo. Sem ponte, environment e display_list_resident devolvem UNSUPPORTED.
struct OotGraphicsGameBridge {
    ShipNativeStatus (*readEnvironment)(void* play, ShipOotEnvironmentFrameV1* output) = nullptr;
    // resident: mesma época, objeto ainda carregado no mesmo slot e segmento.
    bool (*displayListResident)(void* play, const ShipOotDisplayListRefV1& ref) = nullptr;
};
void SetOotGraphicsGameBridge(const OotGraphicsGameBridge& bridge);

// ---- world_graph: cópia validada que o executor recebe ----
struct OotGraphInput {
    uint32_t kind = LINKSPAN_OOT_GRAPH_INPUT_NONE;
    uint32_t passIndex = 0, outputIndex = 0;
    std::string name;
};
struct OotGraphBinding {
    std::string snapshot;
    uint32_t schemaVersion = 0, slot = 0, byteCount = 0;
};
struct OotGraphPass {
    std::string name, fragmentSource, vertexSource, entryPoint;
    uint32_t language = 0, shaderModel = 0, divisor = 1, width = 0, height = 0;
    uint32_t outputCount = 1, outputFormat = LINKSPAN_OOT_GRAPH_FORMAT_RGBA8;
    bool persistent = false, fogAfter = false;
    std::vector<OotGraphInput> inputs;
    std::vector<OotGraphBinding> bindings;
};
struct OotGraphTexture {
    std::string name;
    std::string bytes; // PNG
    bool flipY = false;
};
struct OotWorldGraph {
    std::string owner, name;
    std::map<std::string, std::string> sources; // caminho virtual → texto
    std::vector<OotGraphTexture> textures;
    std::vector<OotGraphPass> passes;
};

// Executor do grafo (WorldPass no DX11). activate é transacional: false mantém o grafo anterior.
struct OotWorldGraphExecutor {
    bool (*activate)(const OotWorldGraph& graph, std::string& error) = nullptr;
    void (*deactivate)() = nullptr;
    void (*setParameters)(const float* values, uint32_t count) = nullptr;
    uint32_t languages = 0; // bit (1 << LINKSPAN_OOT_GRAPH_SHADER_*)
    uint32_t features = 0;
    uint32_t maxPasses = 0, maxInputs = 0, maxOutputs = 0, maxTextures = 0, maxBindings = 0;
};
void SetOotWorldGraphExecutor(const OotWorldGraphExecutor* executor);
// Validação pura, exposta para os testes. Vazio = válido.
std::string ValidateOotWorldGraph(const OotWorldGraph& graph, const OotWorldGraphExecutor& executor);
bool OotWorldGraphActive();

// ---- snapshots, lidos pelo executor no quadro (thread do jogo) ----
struct OotSnapshotView {
    std::shared_ptr<const std::vector<uint8_t>> bytes;
    uint64_t revision = 0;
    ShipOotSnapshotDescV1 desc{};
};
// Revisão publicada na época atual; false se ausente.
bool ReadOotSnapshot(std::string_view name, OotSnapshotView& view);

// ---- materials ----
struct OotSurfaceMaterial {
    std::string owner, texture;
    int32_t scene = LINKSPAN_OOT_MATERIAL_ANY_SCENE;
    uint32_t width = 0, height = 0, flagsMask = 0, flagsValue = 0;
    std::string normalMap, specularMap;
};
struct OotTransmissionMaterial {
    int32_t scene = 0;
    std::string texture;
    std::array<float, 4> tint{}, light{};
};
// Cópia imutável do registro, para quem lê fora da thread do jogo (resolver de materiais da LUS no replay).
struct OotSurfaceMaterialEntry {
    uint64_t id = 0; // handle do registro; nunca reutilizado
    OotSurfaceMaterial material;
};
std::shared_ptr<const std::vector<OotSurfaceMaterialEntry>> OotSurfaceMaterialsSnapshot();
// Primeiro registro que casa (critérios não se interceptam, então no máximo um).
const OotSurfaceMaterial* FindOotSurfaceMaterial(int32_t scene, std::string_view texture, uint32_t width,
                                                 uint32_t height, uint32_t flags);
bool OotSceneHasSurfaceMaterials(int32_t scene);
// Muda a cada registro/remoção: quem guarda mapas carregados compara para descartar.
uint64_t OotSurfaceMaterialsRevision();
std::vector<OotTransmissionMaterial> OotTransmissionMaterialsForScene(int32_t scene);

// ---- fog_box: janela = quadro de névoa aberto pelo jogo (LinkSpan_BeginFogFrame..consumo) ----
void OpenOotFogBoxWindow(void* play);
void CloseOotFogBoxWindow();
// Consumo: com grid no quadro, a caixa é descartada. Devolve true e a caixa se ela deve ser desenhada.
bool TakeOotFogBox(void* play, bool gridSubmitted, ShipOotFogBoxV1& box);

} // namespace ShipLuaHost
