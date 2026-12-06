// HOST-SLIM-002 A2: contrato gráfico V1 (soh/soh/native/OotNativeGraphics.cpp) contra um NativeHookRegistry real,
// sem o jogo. Os runtimes de teste registram hooks em nome de um dono, como o NativeProvider do core.
#include "OotNativeGraphics.h"
#include "OotNativeHooks.h"

#include <algorithm>
#include <cmath>
#include <cstring>
#include <iostream>
#include <memory>
#include <string>
#include <vector>

#include "oot_hooks.h"
#include "shiplua/native/NativeProvider.h"
#include "shiplua/native/NativeDiagnostics.h"
#include <fast/types.h>

struct MatrixTestVec { float x, y, z; };
extern "C" void Matrix_MultVec3fExt(MatrixTestVec* src, MatrixTestVec* dst, MtxF* matrix);

namespace ShipLuaHost {
namespace {
std::shared_ptr<ShipLua::NativeHookRegistry> gRegistry;
OotHookPoints gPoints;
uint64_t gEpoch = 1;
std::vector<std::string> gBlocked;
} // namespace
ShipLua::NativeHookRegistry* GetOotHookRegistry() {
    return gRegistry.get();
}
const OotHookPoints& GetOotHookPoints() {
    return gPoints;
}
uint64_t OotSceneEpoch() {
    return gEpoch;
}
bool ValidOotServiceOwner(const char* owner) {
    return owner && *owner && std::strlen(owner) <= 128;
}
bool OotServiceOwnerBlocked(std::string_view owner) {
    return std::find(gBlocked.begin(), gBlocked.end(), owner) != gBlocked.end();
}
} // namespace ShipLuaHost

namespace {

using namespace ShipLuaHost;

int failures = 0;

void Check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAIL: " << message << '\n';
        ++failures;
    }
}

uint64_t Declare(const char* name, uint32_t size, uint32_t modes, uint32_t version = 1) {
    const ShipNativeHookPointSpec spec{ sizeof(spec), name, version, size, modes };
    uint64_t id = 0;
    return gRegistry->DeclarePoint("", spec, &id) == SHIP_NATIVE_OK ? id : 0;
}

void FreshRegistry() {
    gRegistry = std::make_shared<ShipLua::NativeHookRegistry>();
    gPoints = {};
    gPoints.playUpdate = Declare(LINKSPAN_OOT_HOOK_PLAY_UPDATE, sizeof(ShipOotPlayHookV1),
                                 SHIP_NATIVE_HOOK_OBSERVE | SHIP_NATIVE_HOOK_REPLACE);
    gPoints.graphicsOwnerProbe = Declare(kOotGraphicsOwnerProbePoint, sizeof(uint32_t), SHIP_NATIVE_HOOK_OBSERVE);
    gBlocked.clear();
    gEpoch = 1;
    ResetOotGraphicsForTests();
}

// Runtime como o do core: context identifica o dono, register_hook passa pelo registro em nome dele.
struct FakeProvider {
    std::string owner;
    ShipNativeRuntime runtime{};
    bool forge = false; // devolve OK sem registrar nada
};

ShipNativeStatus SHIP_NATIVE_CALL RegisterHook(void* context, const ShipNativeHookSpec* spec, uint64_t* handle) {
    auto* provider = static_cast<FakeProvider*>(context);
    if (provider->forge) {
        *handle = 12345;
        return SHIP_NATIVE_OK;
    }
    return gRegistry->Register(provider->owner, *spec, handle);
}

ShipNativeStatus SHIP_NATIVE_CALL UnregisterHook(void* context, uint64_t handle) {
    auto* provider = static_cast<FakeProvider*>(context);
    return provider->forge ? SHIP_NATIVE_OK : gRegistry->Unregister(provider->owner, handle);
}

std::unique_ptr<FakeProvider> Provider(const char* owner) {
    auto provider = std::make_unique<FakeProvider>();
    provider->owner = owner;
    provider->runtime.size = sizeof(ShipNativeRuntime);
    provider->runtime.context = provider.get();
    provider->runtime.register_hook = RegisterHook;
    provider->runtime.unregister_hook = UnregisterHook;
    return provider;
}

template <typename Table>
ShipNativeStatus AcquireFor(const Table& table, const FakeProvider& provider, uint64_t* out) {
    const ShipLua::NativeActivityScope scope(provider.owner.c_str(), "init", nullptr);
    return table.acquire(&provider.runtime, out);
}

void Unload(std::string_view owner) {
    gBlocked.emplace_back(owner); // BlockOotServiceOwner, primeiro, como no onProviderUnload do host
    ReleaseOotGraphicsOwner(owner);
}

const ShipOotSnapshotsV1& Snapshots() {
    return GetOotNativeSnapshotsService();
}

ShipOotSnapshotDescV1 BytesDesc(uint32_t capacity) {
    ShipOotSnapshotDescV1 desc{};
    desc.size = sizeof(desc);
    desc.kind = LINKSPAN_OOT_SNAPSHOT_BYTES;
    desc.schema_version = 1;
    desc.byte_count = capacity;
    return desc;
}

void TestAcquire() {
    FreshRegistry();
    auto a = Provider("mod.a");
    auto b = Provider("mod.b");
    uint64_t handleA = 0, again = 0, handleB = 0;
    Check(AcquireFor(Snapshots(), *a, &handleA) == SHIP_NATIVE_OK && handleA, "acquire do dono A");
    Check(AcquireFor(Snapshots(), *a, &again) == SHIP_NATIVE_OK && again == handleA,
          "acquire repetido devolve o mesmo handle");
    Check(AcquireFor(Snapshots(), *b, &handleB) == SHIP_NATIVE_OK && handleB && handleB != handleA,
          "outro dono, outro handle");
    Check(gRegistry->Snapshot(gPoints.graphicsOwnerProbe).empty(), "a sonda de dono não fica registrada");
    // 1a: runtime forjado não consegue dono.
    auto forged = Provider("mod.a");
    forged->forge = true;
    uint64_t handle = 7;
    Check(AcquireFor(Snapshots(), *forged, &handle) == SHIP_NATIVE_UNSUPPORTED && handle == 0,
          "runtime forjado → UNSUPPORTED");
    Check(Snapshots().acquire(nullptr, &handle) == SHIP_NATIVE_INVALID_ARGUMENT, "runtime nulo");
    // Nome de outro dono é recusado.
    const auto desc = BytesDesc(64);
    uint64_t resource = 0;
    Check(Snapshots().declare_resource(handleA, "mod.b/water", &desc, &resource) == SHIP_NATIVE_INVALID_ARGUMENT,
          "prefixo de outro dono → INVALID_ARGUMENT");
    Check(Snapshots().declare_resource(handleA, "mod.a/water", &desc, &resource) == SHIP_NATIVE_OK && resource,
          "prefixo próprio");
    Check(Snapshots().declare_resource(handleB, "mod.a/water", &desc, &resource) == SHIP_NATIVE_INVALID_ARGUMENT,
          "nome de outro dono, mesmo duplicado");
    // Handle de um serviço não vale em outro.
    uint64_t material = 0;
    ShipOotMaterialV1 surface{};
    surface.size = sizeof(surface);
    surface.texture_path = "scenes/x/tex";
    Check(GetOotNativeMaterialsService().register_material(handleA, &surface, &material) ==
              SHIP_NATIVE_INVALID_ARGUMENT,
          "handle de snapshots não vale em materials");
    // Fora do init deve falhar mesmo antes do primeiro quadro.
    Check(Snapshots().acquire(&b->runtime, &handle) == SHIP_NATIVE_UNSUPPORTED && !handle,
          "acquire fora de init recusado antes do primeiro quadro");
    {
        const ShipLua::NativeActivityScope wrongOwner("mod.a", "init", nullptr);
        Check(Snapshots().acquire(&b->runtime, &handle) == SHIP_NATIVE_UNSUPPORTED && !handle,
              "runtime de outro dono recusado");
    }
    // Mesmo durante init, o primeiro quadro fecha a janela de acquire.
    CloseOotGraphicsAcquireWindow();
    auto late = Provider("mod.late");
    Check(AcquireFor(Snapshots(), *late, &handle) == SHIP_NATIVE_UNSUPPORTED && !handle,
          "init depois do primeiro quadro recusado");
}

// 1b: dentro de um Dispatch o registro fica adiado.
uint64_t gInnerHandle = 99;
ShipNativeStatus gInnerStatus = SHIP_NATIVE_OK;
FakeProvider* gInner = nullptr;
ShipNativeStatus SHIP_NATIVE_CALL AcquireInsideDispatch(void*, const ShipNativeHookCall*) {
    gInnerStatus = Snapshots().acquire(&gInner->runtime, &gInnerHandle);
    return SHIP_NATIVE_OK;
}

void TestAcquireInDispatch() {
    FreshRegistry();
    auto provider = Provider("mod.dispatch");
    gInner = provider.get();
    const ShipNativeHookSpec spec{ sizeof(spec), LINKSPAN_OOT_HOOK_PLAY_UPDATE, 1, sizeof(ShipOotPlayHookV1),
                                   SHIP_NATIVE_HOOK_OBSERVE, SHIP_NATIVE_HOOK_BEFORE, 0, AcquireInsideDispatch,
                                   nullptr };
    uint64_t hook = 0;
    Check(gRegistry->Register("mod.dispatch", spec, &hook) == SHIP_NATIVE_OK, "hook de teste");
    ShipOotPlayHookV1 payload{ sizeof(payload), nullptr };
    {
        const ShipLua::NativeActivityScope init("mod.dispatch", "init", nullptr);
        gRegistry->Dispatch(gPoints.playUpdate, &payload, sizeof(payload), nullptr, nullptr);
    }
    Check(gInnerStatus == SHIP_NATIVE_UNSUPPORTED && gInnerHandle == 0, "acquire dentro de Dispatch → UNSUPPORTED");
    Check(gRegistry->Snapshot(gPoints.graphicsOwnerProbe).empty(), "sonda pendente removida após o Dispatch");
}

// 1c/1d/1e e unload durante render.
void TestUnload() {
    FreshRegistry();
    auto provider = Provider("mod.water");
    uint64_t owner = 0, resource = 0, sub = 0;
    Check(AcquireFor(Snapshots(), *provider, &owner) == SHIP_NATIVE_OK, "acquire");
    const auto desc = BytesDesc(32);
    Check(Snapshots().declare_resource(owner, "mod.water/frame", &desc, &resource) == SHIP_NATIVE_OK, "declare");
    const uint8_t bytes[16] = { 1, 2, 3, 4 };
    Check(Snapshots().publish(owner, resource, bytes, sizeof(bytes), gEpoch) == SHIP_NATIVE_OK, "publish");
    OotSnapshotView view;
    Check(ReadOotSnapshot("mod.water/frame", view) && view.bytes && view.bytes->size() == 16, "render fixa a revisão");
    // Init parcial / unload: o core remove os hooks do dono antes do onProviderUnload; a limpeza usa o mapa do acquire.
    gRegistry->RemoveOwner("mod.water");
    Unload("mod.water");
    Check(view.bytes && (*view.bytes)[0] == 1, "cópia fixada pelo render continua válida após o unload");
    Check(!ReadOotSnapshot("mod.water/frame", view), "recurso some no quadro seguinte");
    Check(Snapshots().publish(owner, resource, bytes, sizeof(bytes), gEpoch) == SHIP_NATIVE_INVALID_ARGUMENT,
          "publish depois do unload (shutdown) → INVALID_ARGUMENT");
    Check(Snapshots().release(owner) == SHIP_NATIVE_INVALID_ARGUMENT, "release depois do unload");
    Check(Snapshots().subscribe(owner, "mod.water/frame", &sub) == SHIP_NATIVE_INVALID_ARGUMENT,
          "subscribe depois do unload");
    uint64_t again = 0;
    Check(AcquireFor(Snapshots(), *provider, &again) == SHIP_NATIVE_INVALID_ARGUMENT, "dono bloqueado");
}

void TestSnapshots() {
    FreshRegistry();
    auto producer = Provider("mod.leaves");
    auto consumer = Provider("mod.water");
    uint64_t p = 0, c = 0, resource = 0, sub = 0;
    AcquireFor(Snapshots(), *producer, &p);
    AcquireFor(Snapshots(), *consumer, &c);
    Check(Snapshots().subscribe(c, "mod.leaves/water_touches", &sub) == SHIP_NATIVE_OK, "assinatura antes do recurso");
    ShipOotSnapshotInfoV1 info{};
    info.size = sizeof(info);
    Check(Snapshots().info(c, sub, &info) == SHIP_NATIVE_UNSUPPORTED, "sem recurso → UNSUPPORTED");
    const auto desc = BytesDesc(64);
    Check(Snapshots().declare_resource(p, "mod.leaves/water_touches", &desc, &resource) == SHIP_NATIVE_OK, "declare");
    uint32_t requested = 0;
    Snapshots().is_requested(p, resource, &requested);
    Check(requested == 1, "is_requested com assinatura");
    uint8_t record[80] = {};
    Check(Snapshots().publish(p, resource, record, 80, gEpoch) == SHIP_NATIVE_LIMIT, "acima da capacidade → LIMIT");
    Check(Snapshots().publish(p, resource, record, 0, gEpoch) == SHIP_NATIVE_OK, "zero bytes = nenhum toque");
    Check(Snapshots().publish(p, resource, record, 32, gEpoch - 1) == SHIP_NATIVE_FAILURE, "época antiga → FAILURE");
    Check(Snapshots().publish(p, resource, record, 32, gEpoch) == SHIP_NATIVE_OK, "publish 32");
    Check(Snapshots().info(c, sub, &info) == SHIP_NATIVE_OK && info.desc.byte_count == 32 && info.revision,
          "info devolve o tamanho publicado");
    uint32_t required = 0;
    Check(Snapshots().read(c, sub, 0, nullptr, 0, &required) == SHIP_NATIVE_OK && required == 32, "consulta tamanho");
    uint8_t out[32];
    Check(Snapshots().read(c, sub, info.revision + 1, out, sizeof(out), &required) == SHIP_NATIVE_FAILURE,
          "revisão trocada → FAILURE");
    Check(Snapshots().read(c, sub, info.revision, out, 16, &required) == SHIP_NATIVE_LIMIT, "capacidade curta");
    Check(Snapshots().read(c, sub, info.revision, out, sizeof(out), &required) == SHIP_NATIVE_OK, "leitura exata");
    ++gEpoch; // troca de cena
    Check(Snapshots().info(c, sub, &info) == SHIP_NATIVE_UNSUPPORTED, "troca de cena invalida o snapshot");
    // Tipos de tamanho fixo.
    ShipOotSnapshotDescV1 grid{};
    grid.size = sizeof(grid);
    grid.kind = LINKSPAN_OOT_SNAPSHOT_RGBA16F_TEXTURE;
    grid.schema_version = 1;
    grid.width = grid.height = 4;
    grid.byte_count = 4 * 4 * 8;
    Check(Snapshots().declare_resource(p, "mod.leaves/field", &grid, &resource) == SHIP_NATIVE_OK, "textura 4x4");
    grid.byte_count = 100;
    Check(Snapshots().declare_resource(p, "mod.leaves/bad", &grid, &resource) == SHIP_NATIVE_INVALID_ARGUMENT,
          "byte_count incoerente");
}

void TestMaterials() {
    FreshRegistry();
    auto a = Provider("mod.labpbr");
    auto b = Provider("mod.other");
    uint64_t ha = 0, hb = 0, m1 = 0, m2 = 0;
    const auto& materials = GetOotNativeMaterialsService();
    AcquireFor(materials, *a, &ha);
    AcquireFor(materials, *b, &hb);
    ShipOotMaterialV1 wood{};
    wood.size = sizeof(wood);
    wood.texture_path = "scenes/shared/spot04_scene/spot04_room_0Tex_00D508";
    wood.scene_id = 85;
    wood.width = 16;
    wood.height = 32;
    wood.flags_mask = LINKSPAN_OOT_MATERIAL_CLAMP_V | LINKSPAN_OOT_MATERIAL_ALPHA_CUTOUT;
    wood.flags_value = LINKSPAN_OOT_MATERIAL_CLAMP_V | LINKSPAN_OOT_MATERIAL_ALPHA_CUTOUT;
    wood.normal_map_path = "mod.labpbr/materials/kokiri-wood_n.png";
    wood.specular_map_path = "mod.labpbr/materials/kokiri-wood_s.png";
    Check(materials.register_material(ha, &wood, &m1) == SHIP_NATIVE_OK && m1, "registro");
    const uint64_t revision = OotSurfaceMaterialsRevision();
    auto conflict = wood;
    conflict.scene_id = LINKSPAN_OOT_MATERIAL_ANY_SCENE;
    Check(materials.register_material(hb, &conflict, &m2) == SHIP_NATIVE_INVALID_ARGUMENT,
          "conflito entre donos → INVALID_ARGUMENT");
    Check(OotSurfaceMaterialsRevision() == revision, "conflito não muda o registro");
    auto disjoint = wood;
    disjoint.flags_value = LINKSPAN_OOT_MATERIAL_ALPHA_CUTOUT; // CLAMP_V = 0: critérios disjuntos
    Check(materials.register_material(hb, &disjoint, &m2) == SHIP_NATIVE_OK, "critério disjunto aceito");
    const uint32_t flags = LINKSPAN_OOT_MATERIAL_CLAMP_V | LINKSPAN_OOT_MATERIAL_ALPHA_CUTOUT;
    const auto* found = FindOotSurfaceMaterial(85, wood.texture_path, 16, 32, flags);
    Check(found && found->owner == "mod.labpbr", "match pelo caminho, cena, tamanho e flags");
    Check(!FindOotSurfaceMaterial(86, wood.texture_path, 16, 32, flags), "outra cena não casa");
    auto otr = wood;
    otr.texture_path = "__OTR__scenes/x";
    Check(materials.register_material(ha, &otr, &m2) == SHIP_NATIVE_INVALID_ARGUMENT, "caminho com __OTR__");
    // Transmissão: no máximo 4 por cena.
    ShipOotTransmissionMaterialV1 glass{};
    glass.size = sizeof(glass);
    glass.scene_id = 73;
    const float tint[4] = { 0.035f, 0.46f, 0.95f, 0.95f };
    const float light[4] = { 122.0f, 73.0f, 1300.0f, 155.0f };
    std::memcpy(glass.tint, tint, sizeof(tint));
    std::memcpy(glass.light, light, sizeof(light));
    const char* textures[5] = { "objects/a", "objects/b", "objects/c", "objects/d", "objects/e" };
    uint64_t t = 0;
    for (int i = 0; i < 4; ++i) {
        glass.texture_path = textures[i];
        Check(materials.register_transmission(ha, &glass, &t) == SHIP_NATIVE_OK, "transmissão dentro do limite");
    }
    glass.texture_path = textures[4];
    Check(materials.register_transmission(ha, &glass, &t) == SHIP_NATIVE_LIMIT, "quinta na cena → LIMIT");
    glass.texture_path = textures[0];
    Check(materials.register_transmission(hb, &glass, &t) == SHIP_NATIVE_INVALID_ARGUMENT, "cena+textura repetida");
    Check(OotTransmissionMaterialsForScene(73).size() == 4, "quatro materiais na cena 73");
    Unload("mod.labpbr");
    Check(OotTransmissionMaterialsForScene(73).empty() && !FindOotSurfaceMaterial(85, wood.texture_path, 16, 32, flags),
          "unload remove os materiais do dono");
}

// Executor de mentira: registra o que recebeu.
int gActivations = 0, gDeactivations = 0;
bool gFailCompile = false;
float gParameters[4] = {};
bool ExecutorActivate(const OotWorldGraph&, std::string& error) {
    if (gFailCompile) {
        error = "erro de compilação";
        return false;
    }
    ++gActivations;
    return true;
}
void ExecutorDeactivate() {
    ++gDeactivations;
}
void ExecutorParameters(const float* values, uint32_t count) {
    std::fill(std::begin(gParameters), std::end(gParameters), 0.0f);
    if (count)
        std::copy_n(values, count, gParameters);
}
const OotWorldGraphExecutor gExecutor{ ExecutorActivate,
                                       ExecutorDeactivate,
                                       ExecutorParameters,
                                       1u << LINKSPAN_OOT_GRAPH_SHADER_HLSL,
                                       LINKSPAN_OOT_GRAPH_FEATURE_PACK_TEXTURES |
                                           LINKSPAN_OOT_GRAPH_FEATURE_PROVIDER_PARAMETERS,
                                       16,
                                       16,
                                       8,
                                       6,
                                       6 };

struct GraphFixture {
    ShipOotGraphSourceV1 source{ sizeof(ShipOotGraphSourceV1), "main.hlsl", "float4 main() : SV_Target { return 0; }",
                                 41 };
    ShipOotGraphInputV1 inputs[2]{};
    ShipOotGraphBindingV1 binding{ sizeof(ShipOotGraphBindingV1), "mod.weather/frame", 1,
                                   LINKSPAN_OOT_GRAPH_CB_WEATHER, 64 };
    ShipOotGraphPassV1 pass{};
    ShipOotWorldGraphV1 graph{};
    GraphFixture() {
        inputs[0] = { sizeof(ShipOotGraphInputV1), LINKSPAN_OOT_GRAPH_INPUT_SCENE_COLOR, 0, 0, nullptr, 0 };
        inputs[1] = { sizeof(ShipOotGraphInputV1), LINKSPAN_OOT_GRAPH_INPUT_SCENE_SHADOW, 0, 0, "sun", 0 };
        pass.size = sizeof(pass);
        pass.name = "final";
        pass.fragment_source = "main.hlsl";
        pass.entry_point = "main";
        pass.language = LINKSPAN_OOT_GRAPH_SHADER_HLSL;
        pass.shader_model = 4;
        pass.divisor = 1;
        pass.output_count = 1;
        pass.output_format = LINKSPAN_OOT_GRAPH_FORMAT_RGBA8;
        pass.inputs = inputs;
        pass.input_count = 2;
        pass.bindings = &binding;
        pass.binding_count = 1;
        graph.size = sizeof(graph);
        graph.name = "teste";
        graph.sources = &source;
        graph.source_count = 1;
        graph.passes = &pass;
        graph.pass_count = 1;
    }
};

void TestWorldGraph() {
    FreshRegistry();
    SetOotWorldGraphExecutor(&gExecutor);
    gActivations = gDeactivations = 0;
    auto a = Provider("mod.policroma");
    auto b = Provider("mod.rival");
    auto weather = Provider("mod.weather");
    const auto& graphs = GetOotNativeWorldGraphsService();
    Check(graphs.max_passes == 16 && graphs.max_bindings == 6 &&
              (graphs.features & LINKSPAN_OOT_GRAPH_FEATURE_PROVIDER_PARAMETERS),
          "limites e features do executor");
    uint64_t ha = 0, hb = 0, hw = 0, resource = 0;
    AcquireFor(graphs, *a, &ha);
    AcquireFor(graphs, *b, &hb);
    AcquireFor(Snapshots(), *weather, &hw);
    const auto desc = BytesDesc(64);
    Snapshots().declare_resource(hw, "mod.weather/frame", &desc, &resource);
    uint32_t requested = 0;
    Snapshots().is_requested(hw, resource, &requested);
    Check(requested == 0, "sem grafo e sem assinatura, ninguém pede");
    GraphFixture fixture;
    char error[128];
    Check(graphs.activate(ha, &fixture.graph, error, sizeof(error)) == SHIP_NATIVE_OK && gActivations == 1,
          "ativação válida");
    Snapshots().is_requested(hw, resource, &requested);
    Check(requested == 1, "is_requested conta o binding do grafo ativo");
    Check(graphs.activate(hb, &fixture.graph, error, sizeof(error)) == SHIP_NATIVE_LIMIT && error[0],
          "segundo dono → LIMIT com diagnóstico");
    // Validação: cada erro mantém o grafo anterior.
    GraphFixture bad;
    bad.inputs[0].sampler_flags = 1;
    Check(graphs.activate(ha, &bad.graph, error, sizeof(error)) == SHIP_NATIVE_INVALID_ARGUMENT,
          "sampler_flags != 0 → INVALID_ARGUMENT");
    GraphFixture slot;
    slot.binding.slot = LINKSPAN_OOT_GRAPH_CB_CAMERA;
    Check(graphs.activate(ha, &slot.graph, error, sizeof(error)) == SHIP_NATIVE_INVALID_ARGUMENT,
          "binding em slot do host → INVALID_ARGUMENT");
    GraphFixture size;
    size.binding.byte_count = 32;
    Check(graphs.activate(ha, &size.graph, error, sizeof(error)) == SHIP_NATIVE_INVALID_ARGUMENT,
          "b6 com tamanho diferente de 64 B");
    GraphFixture shadow;
    shadow.inputs[1].name = "moon";
    Check(graphs.activate(ha, &shadow.graph, error, sizeof(error)) == SHIP_NATIVE_INVALID_ARGUMENT,
          "nome de sombra desconhecido");
    gFailCompile = true;
    Check(graphs.activate(ha, &fixture.graph, error, sizeof(error)) == SHIP_NATIVE_FAILURE &&
              std::strstr(error, "compila"),
          "falha do executor devolve o diagnóstico");
    gFailCompile = false;
    Check(OotWorldGraphActive() && gDeactivations == 0, "falhas mantêm o grafo anterior");
    const float values[2] = { 1.5f, 2.0f };
    Check(graphs.set_parameters(ha, values, 2) == SHIP_NATIVE_OK && gParameters[0] == 1.5f && gParameters[2] == 0.0f,
          "parâmetros do provider");
    const float otherValues[4] = { 8.0f, 7.0f, 6.0f, -1.0f };
    Check(graphs.set_parameters(hb, otherValues, 4) == SHIP_NATIVE_INVALID_ARGUMENT &&
              gParameters[0] == values[0] && gParameters[3] == 0.0f,
          "um segundo dono não altera os parâmetros do grafo ativo");
    Check(graphs.set_parameters(ha, otherValues, 4) == SHIP_NATIVE_OK && gParameters[3] == -1.0f,
          "o dono pode ativar um parâmetro negativo");
    const float nan[1] = { std::nanf("") };
    Check(graphs.set_parameters(ha, nan, 1) == SHIP_NATIVE_INVALID_ARGUMENT, "parâmetro não finito");
    Unload("mod.policroma");
    Check(!OotWorldGraphActive() && gDeactivations == 1, "unload desativa o grafo do dono");
    Check(gParameters[0] == 0.0f && gParameters[3] == 0.0f &&
              graphs.set_parameters(hb, values, 2) == SHIP_NATIVE_INVALID_ARGUMENT,
          "unload limpa os parâmetros e impede escrita sem grafo ativo");
    Check(graphs.activate(hb, &fixture.graph, error, sizeof(error)) == SHIP_NATIVE_OK, "outro dono assume depois");
    SetOotWorldGraphExecutor(nullptr);
}

// M1 da revisão: o WorldPass instala o executor depois da policy; a tabela já entregue precisa refletir isso.
void TestLateExecutor() {
    FreshRegistry();
    SetOotWorldGraphExecutor(nullptr);
    const auto& graphs = GetOotNativeWorldGraphsService();
    Check(graphs.max_passes == 0 && graphs.features == 0, "sem executor: limites e features zerados");
    SetOotWorldGraphExecutor(&gExecutor);
    Check(graphs.max_passes == 16 && graphs.max_bindings == 6 && graphs.max_textures == 6 &&
              (graphs.features & LINKSPAN_OOT_GRAPH_FEATURE_PACK_TEXTURES),
          "executor tardio atualiza a mesma tabela");
    SetOotWorldGraphExecutor(nullptr);
    Check(graphs.max_passes == 0, "executor removido zera a tabela");
}

// Cópia imutável dos materiais para o resolver da LUS (thread do replay).
void TestSurfaceSnapshot() {
    FreshRegistry();
    auto provider = Provider("mod.labpbr");
    uint64_t owner = 0, material = 0;
    const auto& materials = GetOotNativeMaterialsService();
    AcquireFor(materials, *provider, &owner);
    const auto before = OotSurfaceMaterialsSnapshot();
    Check(before && before->empty(), "snapshot vazio no começo");
    ShipOotMaterialV1 floor{};
    floor.size = sizeof(floor);
    floor.texture_path = "scenes/shared/spot04_scene/spot04_sceneTex_010618";
    floor.scene_id = 85;
    floor.normal_map_path = "mod.labpbr/materials/floor_n.png";
    floor.specular_map_path = "mod.labpbr/materials/floor_s.png";
    materials.register_material(owner, &floor, &material);
    const auto after = OotSurfaceMaterialsSnapshot();
    Check(after && after->size() == 1 && (*after)[0].id == material && (*after)[0].material.normalMap == floor.normal_map_path,
          "snapshot publica o registro novo");
    Check(before->empty(), "a cópia antiga não muda (quem a lê não vê corrida)");
    Unload("mod.labpbr");
    Check(OotSurfaceMaterialsSnapshot()->empty() && after->size() == 1, "unload publica cópia vazia; a anterior segue válida");
}

void TestFogBox() {
    FreshRegistry();
    int play = 0, otherPlay = 0;
    ShipOotFogBoxV1 box{};
    box.size = sizeof(box);
    const float minimum[3] = { -215.0f, -12.0f, 935.0f }, maximum[3] = { 535.0f, 85.0f, 1845.0f };
    std::memcpy(box.minimum, minimum, sizeof(minimum));
    std::memcpy(box.maximum, maximum, sizeof(maximum));
    box.color[0] = 0.73f;
    box.extinction = 0.019f;
    box.height_falloff = 30.0f;
    box.edge_feather = 100.0f;
    box.mode = LINKSPAN_OOT_FOG_BOX_WORLD;
    const auto& service = GetOotNativeFogBoxService();
    Check(service.submit(&play, &box) == SHIP_NATIVE_UNSUPPORTED, "fora da janela → UNSUPPORTED");
    OpenOotFogBoxWindow(&play);
    Check(service.submit(&otherPlay, &box) == SHIP_NATIVE_UNSUPPORTED, "outro PlayState");
    Check(service.submit(&play, &box) == SHIP_NATIVE_OK, "caixa copiada");
    Check(service.submit(&play, &box) == SHIP_NATIVE_LIMIT, "segunda caixa → LIMIT");
    ShipOotFogBoxV1 taken{};
    Check(!TakeOotFogBox(&play, true, taken), "grid submetido no quadro vence a caixa");
    Check(TakeOotFogBox(&play, false, taken) && taken.extinction == box.extinction && taken.mode == 1,
          "sem grid, a caixa é desenhada");
    CloseOotFogBoxWindow();
    Check(!TakeOotFogBox(&play, false, taken), "janela fechada: nada a desenhar");
    OpenOotFogBoxWindow(&play);
    box.mode = 4;
    Check(service.submit(&play, &box) == SHIP_NATIVE_INVALID_ARGUMENT, "modo inválido");
    box.mode = LINKSPAN_OOT_FOG_BOX_DEPTH_DEBUG;
    box.minimum[0] = 600.0f;
    Check(service.submit(&play, &box) == SHIP_NATIVE_INVALID_ARGUMENT, "mínimo acima do máximo");
    CloseOotFogBoxWindow();
}

int gResidentSlot = 3;
bool Resident(void*, const ShipOotDisplayListRefV1& ref) {
    return ref.object_slot == gResidentSlot;
}

void TestDisplayListResident() {
    FreshRegistry();
    int play = 0;
    const auto& environment = GetOotNativeEnvironmentService();
    ShipOotDisplayListRefV1 ref{};
    ref.size = sizeof(ref);
    ref.object_id = 2;
    ref.object_slot = 3;
    ref.scene_epoch = gEpoch;
    ref.display_list = "__OTR__objects/gameplay_field_keep/gFieldKakeraDL";
    uint32_t resident = 9;
    Check(environment.display_list_resident(&play, &ref, &resident) == SHIP_NATIVE_UNSUPPORTED && resident == 0,
          "sem ponte do jogo → UNSUPPORTED");
    OotGraphicsGameBridge bridge;
    bridge.displayListResident = Resident;
    SetOotGraphicsGameBridge(bridge);
    Check(environment.display_list_resident(&play, &ref, &resident) == SHIP_NATIVE_OK && resident == 1,
          "mesma época, mesmo slot e segmento");
    ++gEpoch;
    Check(environment.display_list_resident(&play, &ref, &resident) == SHIP_NATIVE_OK && resident == 0,
          "época antiga → não residente");
    ref.scene_epoch = gEpoch;
    ref.object_slot = -1;
    Check(environment.display_list_resident(&play, &ref, &resident) == SHIP_NATIVE_OK && resident == 0,
          "slot -1 nunca é retido");
    ref.object_slot = 4;
    Check(environment.display_list_resident(&play, &ref, &resident) == SHIP_NATIVE_OK && resident == 0,
          "objeto saiu do slot");
    ref.size = 8;
    Check(environment.display_list_resident(&play, &ref, &resident) == SHIP_NATIVE_INVALID_ARGUMENT, "ref sem size");
    SetOotGraphicsGameBridge({});
}

// Faixas do contrato em oot.play.update (OBSERVE/AFTER): vento → consumidores → água → superfície.
std::vector<int> gOrder;
ShipNativeStatus SHIP_NATIVE_CALL Tick(void* user, const ShipNativeHookCall*) {
    gOrder.push_back(static_cast<int>(reinterpret_cast<intptr_t>(user)));
    return SHIP_NATIVE_OK;
}

void TestTickPriority() {
    FreshRegistry();
    gOrder.clear();
    const int32_t bands[4] = { LINKSPAN_OOT_TICK_PRIORITY_SURFACE, LINKSPAN_OOT_TICK_PRIORITY_WATER,
                               LINKSPAN_OOT_TICK_PRIORITY_WIND, LINKSPAN_OOT_TICK_PRIORITY_CONSUMERS };
    const char* owners[4] = { "mod.decals", "mod.water", "mod.wind", "mod.leaves" };
    for (int i = 0; i < 4; ++i) {
        const ShipNativeHookSpec spec{ sizeof(spec), LINKSPAN_OOT_HOOK_PLAY_UPDATE, 1, sizeof(ShipOotPlayHookV1),
                                       SHIP_NATIVE_HOOK_OBSERVE, SHIP_NATIVE_HOOK_AFTER, bands[i], Tick,
                                       reinterpret_cast<void*>(static_cast<intptr_t>(bands[i])) };
        uint64_t hook = 0;
        Check(gRegistry->Register(owners[i], spec, &hook) == SHIP_NATIVE_OK, "hook de tick");
    }
    ShipOotPlayHookV1 payload{ sizeof(payload), nullptr };
    gRegistry->Dispatch(gPoints.playUpdate, &payload, sizeof(payload), nullptr, nullptr);
    const std::vector<int> expected{ LINKSPAN_OOT_TICK_PRIORITY_WIND, LINKSPAN_OOT_TICK_PRIORITY_CONSUMERS,
                                     LINKSPAN_OOT_TICK_PRIORITY_WATER, LINKSPAN_OOT_TICK_PRIORITY_SURFACE };
    Check(gOrder == expected, "ordem vento → consumidores → água → superfície");
}

void TestParentMatrixConvention() {
    MtxF parent{};
    parent.xz = 1.0f;
    parent.yy = 1.0f;
    parent.zx = -1.0f;
    parent.xw = 100.0f;
    parent.yw = 40.0f;
    parent.zw = 200.0f;
    parent.ww = 1.0f;
    ShipOotLimbTransformHookV1 payload{};
    std::memcpy(payload.parent_matrix, &parent, sizeof(payload.parent_matrix));
    MatrixTestVec input{ 2.0f, 3.0f, 5.0f }, actual{};
    Matrix_MultVec3fExt(&input, &actual, &parent);
    const float* m = payload.parent_matrix;
    Check(actual.x == 105.0f && actual.y == 43.0f && actual.z == 198.0f &&
              actual.x == input.x * m[0] + input.y * m[4] + input.z * m[8] + m[12] &&
              actual.y == input.x * m[1] + input.y * m[5] + input.z * m[9] + m[13] &&
              actual.z == input.x * m[2] + input.y * m[6] + input.z * m[10] + m[14],
          "MtxF do jogo: vetor linha, rotacao assimetrica e translacao 12/13/14");
}

void TestRealPartialInit(const char* fixturePath) {
    FreshRegistry();
    std::error_code ec;
    const std::filesystem::path canonicalFixture = std::filesystem::canonical(fixturePath, ec);
    const std::filesystem::path fixture = ec ? std::filesystem::path(fixturePath) : canonicalFixture;
    ShipLua::Manifest manifest;
    manifest.id = "fixture.partial";
    manifest.provider.emplace();
    manifest.provider->abiVersion = "1.2";
    manifest.provider->win64 = manifest.provider->linux64 = manifest.provider->macos = fixture.filename().generic_string();
    ShipLua::NativeProviderPolicy policy;
    policy.enabled = true;
    policy.hooks = gRegistry;
    const auto& snapshots = Snapshots();
    policy.services.push_back({ LINKSPAN_OOT_SNAPSHOTS_SERVICE, LINKSPAN_OOT_GRAPHICS_SERVICE_VERSION,
                                sizeof(snapshots), &snapshots });
    bool callbackCalled = false, publishedBeforeCleanup = false, hooksRemoved = false;
    policy.onProviderUnload = [&](std::string_view owner) {
        callbackCalled = owner == manifest.id;
        OotSnapshotView view;
        publishedBeforeCleanup = ReadOotSnapshot("fixture.partial/frame", view) && view.bytes &&
                                 view.bytes->size() == 4 && (*view.bytes)[0] == 7;
        hooksRemoved = gRegistry->Snapshot(gPoints.graphicsOwnerProbe).empty();
        Unload(owner);
    };
    const auto loaded = ShipLua::NativeProvider::Load(manifest, fixture.parent_path(), policy);
    Check(!loaded.isOk(), "provider real falha no init");
    Check(callbackCalled && publishedBeforeCleanup && hooksRemoved, "init parcial real passa pelo cleanup");
    OotSnapshotView view;
    Check(!ReadOotSnapshot("fixture.partial/frame", view), "init parcial real nao deixa recurso orfao");
}

} // namespace

int main(int argc, char** argv) {
    TestAcquire();
    TestAcquireInDispatch();
    TestUnload();
    TestSnapshots();
    TestMaterials();
    TestWorldGraph();
    TestLateExecutor();
    TestSurfaceSnapshot();
    TestFogBox();
    TestDisplayListResident();
    TestTickPriority();
    TestParentMatrixConvention();
    if (argc == 2)
        TestRealPartialInit(argv[1]);
    else
        Check(false, "fixture de init parcial ausente");
    if (failures) {
        std::cerr << failures << " falha(s)\n";
        return 1;
    }
    std::cout << "graphics services: OK\n";
    return 0;
}
