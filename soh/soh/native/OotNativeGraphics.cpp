#include "OotNativeGraphics.h"

#include "OotNativeHooks.h"
#include "OotNativePlayerAction.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstring>
#include <atomic>
#include <set>
#include <thread>

namespace ShipLua {
const char* CurrentNativeInitOwner() noexcept;
}

// HOST-SLIM-002 A2. Regras em soh/native-sdk/graphics-contract.md; obrigações 1a–1e nos comentários de Acquire.

namespace ShipLuaHost {
namespace {

enum class Service : uint32_t { Snapshots, Materials, Graphs };

struct OwnerHandle {
    std::string owner;
    Service service;
};

struct Resource {
    uint64_t ownerHandle = 0;
    std::string owner, name;
    ShipOotSnapshotDescV1 desc{};
    std::shared_ptr<const std::vector<uint8_t>> bytes;
    uint64_t revision = 0;
    uint64_t epoch = 0;
    bool hasData = false;
};

struct Subscription {
    uint64_t ownerHandle = 0;
    std::string name;
};

struct Material {
    uint64_t ownerHandle = 0;
    OotSurfaceMaterial data;
};

struct Transmission {
    uint64_t ownerHandle = 0;
    OotTransmissionMaterial data;
};

struct State {
    std::thread::id thread = std::this_thread::get_id();
    bool windowOpen = true;
    uint64_t nextHandle = 1; // donos, recursos, assinaturas e materiais; nunca reutilizado no processo
    uintptr_t nextNonce = 1;
    std::map<uint64_t, OwnerHandle> owners;
    std::map<uint64_t, Resource> resources;
    std::map<uint64_t, Subscription> subscriptions;
    uint64_t nextRevision = 1;
    std::map<uint64_t, Material> materials;
    std::map<uint64_t, Transmission> transmissions;
    uint64_t materialsRevision = 1;
    uint64_t graphOwner = 0; // handle do dono do grafo ativo
    std::shared_ptr<const OotWorldGraph> activeGraph;
    void* fogPlay = nullptr;
    bool boxSubmitted = false;
    ShipOotFogBoxV1 box{};
    OotGraphicsGameBridge game;
    const OotWorldGraphExecutor* executor = nullptr;
};

State& S() {
    static State state;
    return state;
}

using SurfaceSnapshot = std::shared_ptr<const std::vector<OotSurfaceMaterialEntry>>;
// Fora de State: State é reatribuído nos testes, e std::atomic não copia.
std::atomic<SurfaceSnapshot>& Surfaces() {
    static std::atomic<SurfaceSnapshot> snapshot{ std::make_shared<const std::vector<OotSurfaceMaterialEntry>>() };
    return snapshot;
}

bool OnThread() {
    return S().thread == std::this_thread::get_id();
}

// Republica a cópia lida por outras threads; chamada a cada mudança do registro de materiais.
void PublishSurfaceMaterials() {
    auto& s = S();
    auto next = std::make_shared<std::vector<OotSurfaceMaterialEntry>>();
    next->reserve(s.materials.size());
    for (const auto& [id, material] : s.materials)
        next->push_back({ id, material.data });
    Surfaces().store(SurfaceSnapshot(std::move(next)));
    ++s.materialsRevision;
}

ShipNativeStatus SHIP_NATIVE_CALL ProbeHook(void*, const ShipNativeHookCall*) {
    return SHIP_NATIVE_OK;
}

bool ValidText(const char* text, size_t limit) {
    if (!text)
        return false;
    const size_t length = strnlen(text, limit);
    if (length == 0 || length >= limit)
        return false;
    for (size_t i = 0; i < length; ++i) {
        const auto c = static_cast<unsigned char>(text[i]);
        if (c < 0x20 || c == 0x7f)
            return false;
    }
    return true;
}

bool Finite(const float* values, size_t count) {
    for (size_t i = 0; i < count; ++i)
        if (!std::isfinite(values[i]))
            return false;
    return true;
}

// 1a–1e. O dono vem do registro de hooks: o host registra um hook interno com um nonce pelo runtime recebido e lê
// o dono da entrada (handle, nonce) no Snapshot do ponto. Um runtime forjado só consegue o próprio dono.
ShipNativeStatus Acquire(Service service, const ShipNativeRuntime* runtime, uint64_t* out) {
    if (!out)
        return SHIP_NATIVE_INVALID_ARGUMENT;
    *out = 0;
    if (!OnThread())
        return SHIP_NATIVE_FAILURE;
    auto& s = S();
    constexpr size_t kNeeded = offsetof(ShipNativeRuntime, unregister_hook) + sizeof(ShipNativeRuntime::unregister_hook);
    if (!runtime || runtime->size < kNeeded || !runtime->register_hook || !runtime->unregister_hook)
        return SHIP_NATIVE_INVALID_ARGUMENT;
    // Acquire requires both the boot window and this provider's init scope.
    const char* initOwner = ShipLua::CurrentNativeInitOwner();
    if (!s.windowOpen || !initOwner || !*initOwner)
        return SHIP_NATIVE_UNSUPPORTED;
    auto* registry = GetOotHookRegistry();
    const uint64_t probe = GetOotHookPoints().graphicsOwnerProbe;
    if (!registry || !probe)
        return SHIP_NATIVE_UNSUPPORTED;
    void* nonce = reinterpret_cast<void*>((s.nextNonce++ << 4) | 0x9u);
    const ShipNativeHookSpec spec{ sizeof(ShipNativeHookSpec), kOotGraphicsOwnerProbePoint, 1u, sizeof(uint32_t),
                                   SHIP_NATIVE_HOOK_OBSERVE,  SHIP_NATIVE_HOOK_BEFORE,      0,  ProbeHook,
                                   nonce };
    uint64_t hook = 0;
    const ShipNativeStatus registered = runtime->register_hook(runtime->context, &spec, &hook);
    if (registered != SHIP_NATIVE_OK)
        return registered == SHIP_NATIVE_UNSUPPORTED ? SHIP_NATIVE_UNSUPPORTED : SHIP_NATIVE_FAILURE;
    std::string owner;
    try {
        for (const auto& entry : registry->Snapshot(probe)) {
            if (entry.handle == hook && entry.user == nonce) {
                owner = entry.owner;
                break;
            }
        }
    } catch (...) { owner.clear(); }
    (void)runtime->unregister_hook(runtime->context, hook);
    // 1b: dentro de um Dispatch o registro fica adiado e a entrada não aparece no Snapshot.
    if (owner.empty() || owner != initOwner)
        return SHIP_NATIVE_UNSUPPORTED;
    // 1d: dono descarregado fica bloqueado até o fim do processo.
    if (!ValidOotServiceOwner(owner.c_str()) || OotServiceOwnerBlocked(owner))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    for (const auto& [handle, record] : s.owners) {
        if (record.owner == owner && record.service == service) {
            *out = handle;
            return SHIP_NATIVE_OK;
        }
    }
    // 1c: handle → dono gravado aqui; a limpeza do unload usa este mapa, não o registro de hooks.
    const uint64_t handle = s.nextHandle++;
    s.owners.emplace(handle, OwnerHandle{ owner, service });
    *out = handle;
    return SHIP_NATIVE_OK;
}

const OwnerHandle* Owner(uint64_t handle, Service service) {
    if (!OnThread())
        return nullptr;
    const auto found = S().owners.find(handle);
    if (found == S().owners.end() || found->second.service != service || OotServiceOwnerBlocked(found->second.owner))
        return nullptr;
    return &found->second;
}

void DeactivateGraph() {
    auto& s = S();
    if (!s.graphOwner && !s.activeGraph)
        return;
    s.graphOwner = 0;
    s.activeGraph.reset();
    if (s.executor && s.executor->setParameters)
        s.executor->setParameters(nullptr, 0);
    if (s.executor && s.executor->deactivate)
        s.executor->deactivate();
}

void RemoveObjects(uint64_t handle) {
    auto& s = S();
    std::erase_if(s.resources, [handle](const auto& item) { return item.second.ownerHandle == handle; });
    std::erase_if(s.subscriptions, [handle](const auto& item) { return item.second.ownerHandle == handle; });
    const size_t materials = s.materials.size() + s.transmissions.size();
    std::erase_if(s.materials, [handle](const auto& item) { return item.second.ownerHandle == handle; });
    std::erase_if(s.transmissions, [handle](const auto& item) { return item.second.ownerHandle == handle; });
    if (materials != s.materials.size() + s.transmissions.size())
        PublishSurfaceMaterials();
    if (s.graphOwner == handle)
        DeactivateGraph();
}

ShipNativeStatus Release(Service service, uint64_t handle) {
    if (!Owner(handle, service))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    RemoveObjects(handle);
    S().owners.erase(handle);
    return SHIP_NATIVE_OK;
}

// ---------------- environment ----------------
ShipNativeStatus SHIP_NATIVE_CALL EnvironmentRead(void* play, ShipOotEnvironmentFrameV1* output) {
    if (!OnThread())
        return SHIP_NATIVE_FAILURE;
    if (!play || !output || output->size < sizeof(ShipOotEnvironmentFrameV1))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    if (!S().game.readEnvironment)
        return SHIP_NATIVE_UNSUPPORTED;
    ShipOotEnvironmentFrameV1 frame{};
    frame.size = sizeof(frame);
    const auto status = S().game.readEnvironment(play, &frame);
    if (status == SHIP_NATIVE_OK)
        std::memcpy(output, &frame, sizeof(frame));
    return status;
}

ShipNativeStatus SHIP_NATIVE_CALL EnvironmentResident(void* play, const ShipOotDisplayListRefV1* ref,
                                                      uint32_t* resident) {
    if (!OnThread())
        return SHIP_NATIVE_FAILURE;
    if (!resident)
        return SHIP_NATIVE_INVALID_ARGUMENT;
    *resident = 0;
    if (!play || !ref || ref->size < sizeof(ShipOotDisplayListRefV1))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    if (!S().game.displayListResident)
        return SHIP_NATIVE_UNSUPPORTED;
    *resident = ref->object_slot >= 0 && ref->display_list && ref->scene_epoch == OotSceneEpoch() &&
                        S().game.displayListResident(play, *ref)
                    ? 1u
                    : 0u;
    return SHIP_NATIVE_OK;
}

// ---------------- snapshots ----------------
bool ValidResourceName(const char* name, std::string_view owner) {
    if (!ValidText(name, LINKSPAN_OOT_GRAPHICS_MAX_NAME))
        return false;
    const std::string_view text(name);
    return text.size() > owner.size() + 1 && text.substr(0, owner.size()) == owner && text[owner.size()] == '/';
}

bool ValidDesc(const ShipOotSnapshotDescV1* desc) {
    if (!desc || desc->size < sizeof(ShipOotSnapshotDescV1) || !desc->schema_version ||
        desc->byte_count > LINKSPAN_OOT_SNAPSHOT_MAX_BYTES || !Finite(desc->minimum, 3) || !Finite(desc->maximum, 3))
        return false;
    const uint64_t w = desc->width, h = desc->height, d = desc->depth;
    switch (desc->kind) {
        case LINKSPAN_OOT_SNAPSHOT_BYTES:
            return true; // byte_count = capacidade
        case LINKSPAN_OOT_SNAPSHOT_F32_BUFFER:
            return w && h <= 1 && d <= 1 && desc->byte_count == w * 4;
        case LINKSPAN_OOT_SNAPSHOT_RGBA16F_TEXTURE:
            return w && h && d <= 1 && desc->byte_count == w * h * 8;
        case LINKSPAN_OOT_SNAPSHOT_VECTOR3_GRID_F32:
            return w && h && d && desc->byte_count == w * h * d * 12;
        default:
            return false;
    }
}

Resource* FindResource(std::string_view name) {
    for (auto& [handle, resource] : S().resources)
        if (resource.name == name)
            return &resource;
    return nullptr;
}

bool Published(const Resource& resource) {
    return resource.hasData && resource.epoch == OotSceneEpoch();
}

ShipNativeStatus SHIP_NATIVE_CALL SnapshotsAcquire(const ShipNativeRuntime* runtime, uint64_t* owner) {
    return Acquire(Service::Snapshots, runtime, owner);
}

ShipNativeStatus SHIP_NATIVE_CALL SnapshotsRelease(uint64_t owner) {
    return Release(Service::Snapshots, owner);
}

ShipNativeStatus SHIP_NATIVE_CALL SnapshotsDeclare(uint64_t ownerHandle, const char* name,
                                                   const ShipOotSnapshotDescV1* desc, uint64_t* resource) {
    const auto* owner = Owner(ownerHandle, Service::Snapshots);
    if (!owner || !resource || !ValidResourceName(name, owner->owner) || !ValidDesc(desc))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    *resource = 0;
    if (FindResource(name))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    auto& s = S();
    Resource record;
    record.ownerHandle = ownerHandle;
    record.owner = owner->owner;
    record.name = name;
    std::memcpy(&record.desc, desc, sizeof(ShipOotSnapshotDescV1));
    record.desc.size = sizeof(ShipOotSnapshotDescV1);
    const uint64_t handle = s.nextHandle++;
    s.resources.emplace(handle, std::move(record));
    *resource = handle;
    return SHIP_NATIVE_OK;
}

Resource* OwnedResource(uint64_t ownerHandle, uint64_t resource) {
    if (!Owner(ownerHandle, Service::Snapshots))
        return nullptr;
    const auto found = S().resources.find(resource);
    return found != S().resources.end() && found->second.ownerHandle == ownerHandle ? &found->second : nullptr;
}

ShipNativeStatus SHIP_NATIVE_CALL SnapshotsRemove(uint64_t ownerHandle, uint64_t resource) {
    if (!OwnedResource(ownerHandle, resource))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    S().resources.erase(resource);
    return SHIP_NATIVE_OK;
}

ShipNativeStatus SHIP_NATIVE_CALL SnapshotsPublish(uint64_t ownerHandle, uint64_t resource, const void* bytes,
                                                   uint32_t byteCount, uint64_t sceneEpoch) {
    auto* record = OwnedResource(ownerHandle, resource);
    if (!record || (byteCount && !bytes))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    if (sceneEpoch != OotSceneEpoch())
        return SHIP_NATIVE_FAILURE;
    if (record->desc.kind == LINKSPAN_OOT_SNAPSHOT_BYTES) {
        if (byteCount > record->desc.byte_count)
            return SHIP_NATIVE_LIMIT;
    } else if (byteCount != record->desc.byte_count) {
        return SHIP_NATIVE_INVALID_ARGUMENT;
    }
    const auto* begin = static_cast<const uint8_t*>(bytes);
    auto copy = std::make_shared<const std::vector<uint8_t>>(begin, begin + byteCount);
    record->bytes = std::move(copy);
    record->revision = S().nextRevision++;
    record->epoch = sceneEpoch;
    record->hasData = true;
    return SHIP_NATIVE_OK;
}

ShipNativeStatus SHIP_NATIVE_CALL SnapshotsSubscribe(uint64_t ownerHandle, const char* name, uint64_t* subscription) {
    if (!Owner(ownerHandle, Service::Snapshots) || !subscription ||
        !ValidText(name, LINKSPAN_OOT_GRAPHICS_MAX_NAME))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    auto& s = S();
    const uint64_t handle = s.nextHandle++;
    s.subscriptions.emplace(handle, Subscription{ ownerHandle, name });
    *subscription = handle;
    return SHIP_NATIVE_OK;
}

Subscription* OwnedSubscription(uint64_t ownerHandle, uint64_t subscription) {
    if (!Owner(ownerHandle, Service::Snapshots))
        return nullptr;
    const auto found = S().subscriptions.find(subscription);
    return found != S().subscriptions.end() && found->second.ownerHandle == ownerHandle ? &found->second : nullptr;
}

ShipNativeStatus SHIP_NATIVE_CALL SnapshotsUnsubscribe(uint64_t ownerHandle, uint64_t subscription) {
    if (!OwnedSubscription(ownerHandle, subscription))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    S().subscriptions.erase(subscription);
    return SHIP_NATIVE_OK;
}

bool GraphNames(std::string_view name) {
    const auto& graph = S().activeGraph;
    if (!graph)
        return false;
    for (const auto& pass : graph->passes) {
        for (const auto& input : pass.inputs)
            if (input.kind == LINKSPAN_OOT_GRAPH_INPUT_SNAPSHOT && input.name == name)
                return true;
        for (const auto& binding : pass.bindings)
            if (binding.snapshot == name)
                return true;
    }
    return false;
}

ShipNativeStatus SHIP_NATIVE_CALL SnapshotsRequested(uint64_t ownerHandle, uint64_t resource, uint32_t* requested) {
    const auto* record = OwnedResource(ownerHandle, resource);
    if (!record || !requested)
        return SHIP_NATIVE_INVALID_ARGUMENT;
    bool wanted = GraphNames(record->name);
    for (const auto& [handle, subscription] : S().subscriptions)
        wanted = wanted || subscription.name == record->name;
    *requested = wanted ? 1u : 0u;
    return SHIP_NATIVE_OK;
}

ShipNativeStatus SHIP_NATIVE_CALL SnapshotsInfo(uint64_t ownerHandle, uint64_t subscription,
                                                ShipOotSnapshotInfoV1* output) {
    const auto* sub = OwnedSubscription(ownerHandle, subscription);
    if (!sub || !output || output->size < sizeof(ShipOotSnapshotInfoV1))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    const auto* record = FindResource(sub->name);
    if (!record || !Published(*record))
        return SHIP_NATIVE_UNSUPPORTED;
    ShipOotSnapshotInfoV1 info{};
    info.size = sizeof(info);
    info.desc = record->desc;
    info.desc.byte_count = static_cast<uint32_t>(record->bytes->size());
    info.revision = record->revision;
    info.scene_epoch = record->epoch;
    std::memcpy(output, &info, sizeof(info));
    return SHIP_NATIVE_OK;
}

ShipNativeStatus SHIP_NATIVE_CALL SnapshotsRead(uint64_t ownerHandle, uint64_t subscription, uint64_t revision,
                                                void* output, uint32_t capacity, uint32_t* required) {
    const auto* sub = OwnedSubscription(ownerHandle, subscription);
    if (!sub || (capacity && !output))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    const auto* record = FindResource(sub->name);
    if (!record || !Published(*record))
        return SHIP_NATIVE_UNSUPPORTED;
    if (revision && revision != record->revision)
        return SHIP_NATIVE_FAILURE;
    const auto size = static_cast<uint32_t>(record->bytes->size());
    if (required)
        *required = size;
    if (!output && !capacity)
        return SHIP_NATIVE_OK;
    if (capacity < size)
        return SHIP_NATIVE_LIMIT;
    if (size)
        std::memcpy(output, record->bytes->data(), size);
    return SHIP_NATIVE_OK;
}

// ---------------- materials ----------------
bool ValidTexturePath(const char* path) {
    return ValidText(path, LINKSPAN_OOT_GRAPHICS_MAX_PATH) && std::strncmp(path, "__OTR__", 7) != 0;
}

bool ValidOptionalPath(const char* path) {
    return !path || ValidText(path, LINKSPAN_OOT_GRAPHICS_MAX_PATH);
}

constexpr uint32_t kMaterialFlags =
    LINKSPAN_OOT_MATERIAL_CLAMP_U | LINKSPAN_OOT_MATERIAL_CLAMP_V | LINKSPAN_OOT_MATERIAL_ALPHA_CUTOUT;

bool Intersect(const OotSurfaceMaterial& a, const OotSurfaceMaterial& b) {
    const auto scene = [](int32_t x, int32_t y) {
        return x == LINKSPAN_OOT_MATERIAL_ANY_SCENE || y == LINKSPAN_OOT_MATERIAL_ANY_SCENE || x == y;
    };
    const auto size = [](uint32_t x, uint32_t y) { return !x || !y || x == y; };
    return a.texture == b.texture && scene(a.scene, b.scene) && size(a.width, b.width) &&
           size(a.height, b.height) && ((a.flagsMask & b.flagsMask) & (a.flagsValue ^ b.flagsValue)) == 0;
}

bool Matches(const OotSurfaceMaterial& material, int32_t scene, std::string_view texture, uint32_t width,
             uint32_t height, uint32_t flags) {
    return material.texture == texture &&
           (material.scene == LINKSPAN_OOT_MATERIAL_ANY_SCENE || material.scene == scene) &&
           (!material.width || material.width == width) && (!material.height || material.height == height) &&
           (flags & material.flagsMask) == material.flagsValue;
}

ShipNativeStatus SHIP_NATIVE_CALL MaterialsAcquire(const ShipNativeRuntime* runtime, uint64_t* owner) {
    return Acquire(Service::Materials, runtime, owner);
}

ShipNativeStatus SHIP_NATIVE_CALL MaterialsRelease(uint64_t owner) {
    return Release(Service::Materials, owner);
}

ShipNativeStatus SHIP_NATIVE_CALL MaterialsRegister(uint64_t ownerHandle, const ShipOotMaterialV1* material,
                                                    uint64_t* handle) {
    const auto* owner = Owner(ownerHandle, Service::Materials);
    if (!owner || !handle || !material || material->size < sizeof(ShipOotMaterialV1) ||
        !ValidTexturePath(material->texture_path) || material->scene_id < LINKSPAN_OOT_MATERIAL_ANY_SCENE ||
        (material->flags_mask & ~kMaterialFlags) || (material->flags_value & ~material->flags_mask) ||
        !ValidOptionalPath(material->normal_map_path) || !ValidOptionalPath(material->specular_map_path))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    *handle = 0;
    OotSurfaceMaterial data;
    data.owner = owner->owner;
    data.texture = material->texture_path;
    data.scene = material->scene_id;
    data.width = material->width;
    data.height = material->height;
    data.flagsMask = material->flags_mask;
    data.flagsValue = material->flags_value;
    data.normalMap = material->normal_map_path ? material->normal_map_path : "";
    data.specularMap = material->specular_map_path ? material->specular_map_path : "";
    auto& s = S();
    for (const auto& [id, existing] : s.materials)
        if (Intersect(existing.data, data))
            return SHIP_NATIVE_INVALID_ARGUMENT;
    const uint64_t id = s.nextHandle++;
    s.materials.emplace(id, Material{ ownerHandle, std::move(data) });
    PublishSurfaceMaterials();
    *handle = id;
    return SHIP_NATIVE_OK;
}

ShipNativeStatus SHIP_NATIVE_CALL MaterialsUnregister(uint64_t ownerHandle, uint64_t handle) {
    if (!Owner(ownerHandle, Service::Materials))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    const auto found = S().materials.find(handle);
    if (found == S().materials.end() || found->second.ownerHandle != ownerHandle)
        return SHIP_NATIVE_INVALID_ARGUMENT;
    S().materials.erase(found);
    PublishSurfaceMaterials();
    return SHIP_NATIVE_OK;
}

ShipNativeStatus SHIP_NATIVE_CALL TransmissionRegister(uint64_t ownerHandle,
                                                       const ShipOotTransmissionMaterialV1* material,
                                                       uint64_t* handle) {
    if (!Owner(ownerHandle, Service::Materials) || !handle || !material ||
        material->size < sizeof(ShipOotTransmissionMaterialV1) || material->scene_id < 0 ||
        !ValidTexturePath(material->texture_path) || !Finite(material->tint, 4) || !Finite(material->light, 4) ||
        material->tint[3] < 0.0f || material->light[3] <= 0.0f)
        return SHIP_NATIVE_INVALID_ARGUMENT;
    *handle = 0;
    auto& s = S();
    uint32_t inScene = 0;
    for (const auto& [id, existing] : s.transmissions) {
        if (existing.data.scene != material->scene_id)
            continue;
        if (existing.data.texture == material->texture_path)
            return SHIP_NATIVE_INVALID_ARGUMENT;
        ++inScene;
    }
    if (inScene >= LINKSPAN_OOT_MAX_TRANSMISSION_MATERIALS)
        return SHIP_NATIVE_LIMIT;
    OotTransmissionMaterial data;
    data.scene = material->scene_id;
    data.texture = material->texture_path;
    std::copy_n(material->tint, 4, data.tint.begin());
    std::copy_n(material->light, 4, data.light.begin());
    const uint64_t id = s.nextHandle++;
    s.transmissions.emplace(id, Transmission{ ownerHandle, std::move(data) });
    ++s.materialsRevision;
    *handle = id;
    return SHIP_NATIVE_OK;
}

ShipNativeStatus SHIP_NATIVE_CALL TransmissionUnregister(uint64_t ownerHandle, uint64_t handle) {
    if (!Owner(ownerHandle, Service::Materials))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    const auto found = S().transmissions.find(handle);
    if (found == S().transmissions.end() || found->second.ownerHandle != ownerHandle)
        return SHIP_NATIVE_INVALID_ARGUMENT;
    S().transmissions.erase(found);
    ++S().materialsRevision;
    return SHIP_NATIVE_OK;
}

// ---------------- world_graph ----------------
uint32_t Limit(uint32_t header, uint32_t executor) {
    return std::min(header, executor);
}

bool ShadowName(std::string_view name) {
    return name == LINKSPAN_OOT_GRAPH_SHADOW_SUN || name == LINKSPAN_OOT_GRAPH_SHADOW_GEOMETRY ||
           name == LINKSPAN_OOT_GRAPH_SHADOW_FOG || name == LINKSPAN_OOT_GRAPH_SHADOW_POINT;
}

uint32_t ReservedBindingBytes(uint32_t slot) {
    switch (slot) {
        case LINKSPAN_OOT_GRAPH_CB_WATER_RIPPLE:
            return LINKSPAN_OOT_GRAPH_CB_WATER_RIPPLE_VECTORS * 16u;
        case LINKSPAN_OOT_GRAPH_CB_WEATHER:
            return LINKSPAN_OOT_GRAPH_CB_WEATHER_VECTORS * 16u;
        case LINKSPAN_OOT_GRAPH_CB_DECALS:
            return LINKSPAN_OOT_GRAPH_CB_DECALS_VECTORS * 16u;
        default:
            return 0;
    }
}

bool BindableSlot(uint32_t slot) {
    return ReservedBindingBytes(slot) != 0 ||
           (slot >= LINKSPAN_OOT_GRAPH_CB_FIRST_FREE && slot <= LINKSPAN_OOT_GRAPH_CB_LAST);
}

bool CopyGraph(const ShipOotWorldGraphV1& in, OotWorldGraph& out, std::string& error) {
    const auto fail = [&error](std::string message) {
        error = std::move(message);
        return false;
    };
    if (!ValidText(in.name, LINKSPAN_OOT_GRAPHICS_MAX_NAME))
        return fail("nome do grafo inválido");
    out.name = in.name;
    if (in.source_count > LINKSPAN_OOT_GRAPH_MAX_SOURCES || (in.source_count && !in.sources))
        return fail("fontes fora do limite");
    if (in.texture_count > LINKSPAN_OOT_GRAPH_MAX_TEXTURES || (in.texture_count && !in.textures))
        return fail("texturas fora do limite");
    if (!in.pass_count || in.pass_count > LINKSPAN_OOT_GRAPH_MAX_PASSES || !in.passes)
        return fail("passes fora do limite");
    uint64_t totalBytes = 0;
    for (uint32_t i = 0; i < in.source_count; ++i) {
        const auto& source = in.sources[i];
        if (source.size < sizeof(ShipOotGraphSourceV1) || !ValidText(source.path, LINKSPAN_OOT_GRAPHICS_MAX_PATH) ||
            (source.text_bytes && !source.text))
            return fail("fonte " + std::to_string(i) + " inválida");
        totalBytes += source.text_bytes;
        if (totalBytes > LINKSPAN_OOT_GRAPH_MAX_SOURCE_BYTES)
            return fail("texto de shader acima de 1 MiB");
        if (!out.sources.emplace(source.path, std::string(source.text ? source.text : "", source.text_bytes)).second)
            return fail(std::string("fonte repetida: ") + source.path);
    }
    for (uint32_t i = 0; i < in.texture_count; ++i) {
        const auto& texture = in.textures[i];
        static constexpr unsigned char kPng[8] = { 0x89, 'P', 'N', 'G', '\r', '\n', 0x1a, '\n' };
        if (texture.size < sizeof(ShipOotGraphTextureV1) || !ValidText(texture.name, LINKSPAN_OOT_GRAPHICS_MAX_NAME) ||
            !texture.encoded_bytes || texture.byte_count < 8 || texture.byte_count > LINKSPAN_OOT_SNAPSHOT_MAX_BYTES ||
            std::memcmp(texture.encoded_bytes, kPng, 8) != 0)
            return fail("textura " + std::to_string(i) + " inválida (PNG)");
        const auto* bytes = static_cast<const char*>(texture.encoded_bytes);
        for (const auto& existing : out.textures)
            if (existing.name == texture.name)
                return fail(std::string("textura repetida: ") + texture.name);
        out.textures.push_back({ texture.name, std::string(bytes, texture.byte_count), texture.flip_y != 0 });
    }
    for (uint32_t p = 0; p < in.pass_count; ++p) {
        const auto& pass = in.passes[p];
        const std::string where = "passe " + std::to_string(p) + ": ";
        if (pass.size < sizeof(ShipOotGraphPassV1) || !ValidText(pass.name, LINKSPAN_OOT_GRAPHICS_MAX_NAME) ||
            !ValidText(pass.fragment_source, LINKSPAN_OOT_GRAPHICS_MAX_PATH) ||
            !ValidOptionalPath(pass.vertex_source) || !ValidText(pass.entry_point, LINKSPAN_OOT_GRAPHICS_MAX_NAME))
            return fail(where + "descritor inválido");
        if (pass.input_count > LINKSPAN_OOT_GRAPH_MAX_INPUTS || (pass.input_count && !pass.inputs) ||
            pass.binding_count > LINKSPAN_OOT_GRAPH_MAX_BINDINGS || (pass.binding_count && !pass.bindings))
            return fail(where + "entradas ou bindings fora do limite");
        OotGraphPass copy;
        copy.name = pass.name;
        copy.fragmentSource = pass.fragment_source;
        copy.vertexSource = pass.vertex_source ? pass.vertex_source : "";
        copy.entryPoint = pass.entry_point;
        copy.language = pass.language;
        copy.shaderModel = pass.shader_model;
        copy.divisor = pass.divisor;
        copy.width = pass.width;
        copy.height = pass.height;
        copy.outputCount = pass.output_count;
        copy.outputFormat = pass.output_format;
        copy.persistent = pass.persistent != 0;
        copy.fogAfter = pass.fog_after != 0;
        for (uint32_t i = 0; i < pass.input_count; ++i) {
            const auto& input = pass.inputs[i];
            if (input.size < sizeof(ShipOotGraphInputV1))
                return fail(where + "entrada " + std::to_string(i) + " sem size");
            if (input.sampler_flags != 0)
                return fail(where + "sampler_flags é reservado e precisa ser 0");
            const bool named = input.kind == LINKSPAN_OOT_GRAPH_INPUT_TEXTURE ||
                               input.kind == LINKSPAN_OOT_GRAPH_INPUT_SNAPSHOT ||
                               input.kind == LINKSPAN_OOT_GRAPH_INPUT_SCENE_SHADOW;
            if (named && !ValidText(input.name, LINKSPAN_OOT_GRAPHICS_MAX_NAME))
                return fail(where + "entrada " + std::to_string(i) + " sem nome");
            copy.inputs.push_back({ input.kind, input.pass_index, input.output_index, named ? input.name : "" });
        }
        for (uint32_t i = 0; i < pass.binding_count; ++i) {
            const auto& binding = pass.bindings[i];
            if (binding.size < sizeof(ShipOotGraphBindingV1) ||
                !ValidText(binding.snapshot_name, LINKSPAN_OOT_GRAPHICS_MAX_NAME))
                return fail(where + "binding " + std::to_string(i) + " inválido");
            copy.bindings.push_back(
                { binding.snapshot_name, binding.schema_version, binding.slot, binding.byte_count });
        }
        out.passes.push_back(std::move(copy));
    }
    return true;
}

} // namespace

std::string ValidateOotWorldGraph(const OotWorldGraph& graph, const OotWorldGraphExecutor& executor) {
    const uint32_t maxPasses = Limit(LINKSPAN_OOT_GRAPH_MAX_PASSES, executor.maxPasses);
    const uint32_t maxInputs = Limit(LINKSPAN_OOT_GRAPH_MAX_INPUTS, executor.maxInputs);
    const uint32_t maxOutputs = Limit(LINKSPAN_OOT_GRAPH_MAX_OUTPUTS, executor.maxOutputs);
    const uint32_t maxTextures = Limit(LINKSPAN_OOT_GRAPH_MAX_TEXTURES, executor.maxTextures);
    const uint32_t maxBindings = Limit(LINKSPAN_OOT_GRAPH_MAX_BINDINGS, executor.maxBindings);
    if (graph.passes.empty() || graph.passes.size() > maxPasses)
        return "quantidade de passes fora do limite do host";
    if (graph.textures.size() > maxTextures)
        return "quantidade de texturas fora do limite do host";
    if (!graph.textures.empty() && !(executor.features & LINKSPAN_OOT_GRAPH_FEATURE_PACK_TEXTURES))
        return "texturas próprias exigem a feature PACK_TEXTURES";
    bool fog = false;
    const uint32_t shaderModel = graph.passes.front().shaderModel;
    for (size_t p = 0; p < graph.passes.size(); ++p) {
        const auto& pass = graph.passes[p];
        const bool final = p + 1 == graph.passes.size();
        const std::string where = "passe " + std::to_string(p) + " (" + pass.name + "): ";
        if (!graph.sources.count(pass.fragmentSource))
            return where + "fragment_source ausente nas fontes";
        if (!pass.vertexSource.empty() && !graph.sources.count(pass.vertexSource))
            return where + "vertex_source ausente nas fontes";
        if (pass.language > 31 || !(executor.languages & (1u << pass.language)))
            return where + "linguagem de shader não suportada";
        if ((pass.shaderModel != 4 && pass.shaderModel != 5) || pass.shaderModel != shaderModel ||
            (pass.shaderModel == 5 && !(executor.features & LINKSPAN_OOT_GRAPH_FEATURE_SHADER_MODEL_5)))
            return where + "shader_model inválido";
        if (pass.outputCount < 1 || pass.outputCount > maxOutputs || (final && pass.outputCount != 1))
            return where + "output_count inválido";
        if (pass.outputFormat != LINKSPAN_OOT_GRAPH_FORMAT_RGBA8 && pass.outputFormat != LINKSPAN_OOT_GRAPH_FORMAT_RGBA16F)
            return where + "output_format inválido";
        if ((pass.divisor != 1 && pass.divisor != 2 && pass.divisor != 4) || (pass.width == 0) != (pass.height == 0) ||
            pass.width > 1024 || pass.height > 1024 || (pass.width && pass.divisor != 1))
            return where + "tamanho inválido";
        if (final && (pass.width || pass.persistent || pass.divisor != 1))
            return where + "o último passe precisa ter o tamanho da tela";
        if (pass.fogAfter) {
            if (fog || final || pass.width || pass.persistent || pass.outputCount != 1)
                return where + "fog_after inválido";
            fog = true;
        }
        if (pass.inputs.size() > maxInputs)
            return where + "entradas acima do limite do host";
        for (size_t i = 0; i < pass.inputs.size(); ++i) {
            const auto& input = pass.inputs[i];
            const std::string at = where + "entrada " + std::to_string(i) + ": ";
            switch (input.kind) {
                case LINKSPAN_OOT_GRAPH_INPUT_NONE:
                case LINKSPAN_OOT_GRAPH_INPUT_SCENE_COLOR:
                case LINKSPAN_OOT_GRAPH_INPUT_SCENE_DEPTH:
                case LINKSPAN_OOT_GRAPH_INPUT_SCENE_MATERIAL_NORMAL:
                case LINKSPAN_OOT_GRAPH_INPUT_SCENE_MATERIAL_SPECULAR:
                case LINKSPAN_OOT_GRAPH_INPUT_ZERO:
                case LINKSPAN_OOT_GRAPH_INPUT_ONE:
                case LINKSPAN_OOT_GRAPH_INPUT_NOISE:
                    break;
                case LINKSPAN_OOT_GRAPH_INPUT_SCENE_SHADOW:
                    if (!ShadowName(input.name))
                        return at + "sombra desconhecida (sun, geometry, fog, point)";
                    break;
                case LINKSPAN_OOT_GRAPH_INPUT_PREVIOUS_PASS:
                    if (input.passIndex >= p || input.outputIndex >= graph.passes[input.passIndex].outputCount)
                        return at + "passe anterior inválido";
                    break;
                case LINKSPAN_OOT_GRAPH_INPUT_HISTORY:
                    if (input.passIndex >= graph.passes.size() || !graph.passes[input.passIndex].persistent ||
                        input.outputIndex >= graph.passes[input.passIndex].outputCount)
                        return at + "histórico sem saída persistente";
                    break;
                case LINKSPAN_OOT_GRAPH_INPUT_TEXTURE:
                    if (std::none_of(graph.textures.begin(), graph.textures.end(),
                                     [&input](const auto& texture) { return texture.name == input.name; }))
                        return at + "textura não declarada no grafo";
                    break;
                case LINKSPAN_OOT_GRAPH_INPUT_SNAPSHOT:
                    break;
                default:
                    return at + "tipo desconhecido";
            }
        }
        if (pass.bindings.size() > maxBindings)
            return where + "bindings acima do limite do host";
        std::set<uint32_t> slots;
        for (const auto& binding : pass.bindings) {
            if (!BindableSlot(binding.slot) || !slots.insert(binding.slot).second)
                return where + "slot de binding reservado ou repetido";
            const uint32_t reserved = ReservedBindingBytes(binding.slot);
            if (!binding.schemaVersion || !binding.byteCount || binding.byteCount % 16 || binding.byteCount > 65536 ||
                (reserved && binding.byteCount != reserved))
                return where + "byte_count do binding inválido";
        }
    }
    return {};
}

namespace {

ShipNativeStatus SHIP_NATIVE_CALL GraphsAcquire(const ShipNativeRuntime* runtime, uint64_t* owner) {
    return Acquire(Service::Graphs, runtime, owner);
}

ShipNativeStatus SHIP_NATIVE_CALL GraphsRelease(uint64_t owner) {
    return Release(Service::Graphs, owner);
}

void WriteError(char* error, uint32_t capacity, std::string_view message) {
    if (!error || !capacity)
        return;
    const size_t length = std::min<size_t>(message.size(), capacity - 1);
    std::memcpy(error, message.data(), length);
    error[length] = '\0';
}

ShipNativeStatus SHIP_NATIVE_CALL GraphsActivate(uint64_t ownerHandle, const ShipOotWorldGraphV1* graph, char* error,
                                                 uint32_t capacity) {
    WriteError(error, capacity, "");
    const auto* owner = Owner(ownerHandle, Service::Graphs);
    if (!owner || !graph || graph->size < sizeof(ShipOotWorldGraphV1) || (capacity && !error))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    auto& s = S();
    if (s.graphOwner && s.graphOwner != ownerHandle) {
        WriteError(error, capacity, "outro mod já tem o grafo do mundo ativo");
        return SHIP_NATIVE_LIMIT;
    }
    if (!s.executor || !s.executor->activate) {
        WriteError(error, capacity, "este host não tem executor de grafo");
        return SHIP_NATIVE_UNSUPPORTED;
    }
    std::string message;
    auto copy = std::make_shared<OotWorldGraph>();
    copy->owner = owner->owner;
    try {
        if (!CopyGraph(*graph, *copy, message)) {
            WriteError(error, capacity, message);
            return SHIP_NATIVE_INVALID_ARGUMENT;
        }
        message = ValidateOotWorldGraph(*copy, *s.executor);
        if (!message.empty()) {
            WriteError(error, capacity, message);
            return SHIP_NATIVE_INVALID_ARGUMENT;
        }
        if (!s.executor->activate(*copy, message)) {
            WriteError(error, capacity, message.empty() ? "falha ao ativar o grafo" : message);
            return SHIP_NATIVE_FAILURE;
        }
    } catch (...) {
        WriteError(error, capacity, "falha ao copiar o grafo");
        return SHIP_NATIVE_FAILURE;
    }
    s.graphOwner = ownerHandle;
    s.activeGraph = std::move(copy);
    return SHIP_NATIVE_OK;
}

ShipNativeStatus SHIP_NATIVE_CALL GraphsDeactivate(uint64_t ownerHandle) {
    if (!Owner(ownerHandle, Service::Graphs))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    if (S().graphOwner == ownerHandle)
        DeactivateGraph();
    return SHIP_NATIVE_OK;
}

ShipNativeStatus SHIP_NATIVE_CALL GraphsParameters(uint64_t ownerHandle, const float* values, uint32_t count) {
    if (!Owner(ownerHandle, Service::Graphs) || count > 4 || (count && !values) || (count && !Finite(values, count)))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    auto& s = S();
    if (!s.graphOwner || s.graphOwner != ownerHandle)
        return SHIP_NATIVE_INVALID_ARGUMENT;
    if (!s.executor || !s.executor->setParameters ||
        !(s.executor->features & LINKSPAN_OOT_GRAPH_FEATURE_PROVIDER_PARAMETERS))
        return SHIP_NATIVE_UNSUPPORTED;
    s.executor->setParameters(values, count);
    return SHIP_NATIVE_OK;
}

// ---------------- fog_box ----------------
bool ValidBox(const ShipOotFogBoxV1& box) {
    return Finite(box.minimum, 3) && Finite(box.maximum, 3) && Finite(box.color, 3) && std::isfinite(box.extinction) &&
           std::isfinite(box.height_falloff) && std::isfinite(box.edge_feather) && box.minimum[0] < box.maximum[0] &&
           box.minimum[1] < box.maximum[1] && box.minimum[2] < box.maximum[2] && box.extinction >= 0.0f &&
           box.height_falloff >= 0.0f && box.edge_feather >= 0.0f && box.mode >= LINKSPAN_OOT_FOG_BOX_WORLD &&
           box.mode <= LINKSPAN_OOT_FOG_BOX_UNOCCLUDED_DEBUG;
}

ShipNativeStatus SHIP_NATIVE_CALL FogBoxSubmit(void* play, const ShipOotFogBoxV1* box) {
    if (!OnThread())
        return SHIP_NATIVE_FAILURE;
    if (!box || box->size < sizeof(ShipOotFogBoxV1) || !ValidBox(*box))
        return SHIP_NATIVE_INVALID_ARGUMENT;
    auto& s = S();
    if (!play || play != s.fogPlay)
        return SHIP_NATIVE_UNSUPPORTED;
    if (s.boxSubmitted)
        return SHIP_NATIVE_LIMIT;
    std::memcpy(&s.box, box, sizeof(ShipOotFogBoxV1));
    s.box.size = sizeof(ShipOotFogBoxV1);
    s.boxSubmitted = true;
    return SHIP_NATIVE_OK;
}

} // namespace

const ShipOotEnvironmentV1& GetOotNativeEnvironmentService() {
    static const ShipOotEnvironmentV1 service{ sizeof(ShipOotEnvironmentV1), EnvironmentRead, EnvironmentResident };
    return service;
}

const ShipOotSnapshotsV1& GetOotNativeSnapshotsService() {
    static const ShipOotSnapshotsV1 service{ sizeof(ShipOotSnapshotsV1), SnapshotsAcquire,   SnapshotsRelease,
                                             SnapshotsDeclare,          SnapshotsRemove,    SnapshotsPublish,
                                             SnapshotsSubscribe,        SnapshotsUnsubscribe, SnapshotsRequested,
                                             SnapshotsInfo,             SnapshotsRead };
    return service;
}

const ShipOotMaterialsV1& GetOotNativeMaterialsService() {
    static const ShipOotMaterialsV1 service{ sizeof(ShipOotMaterialsV1), MaterialsAcquire,    MaterialsRelease,
                                             MaterialsRegister,         MaterialsUnregister, TransmissionRegister,
                                             TransmissionUnregister };
    return service;
}

namespace {
// M1 da revisão: a tabela é única e reescrita por SetOotWorldGraphExecutor. O WorldPass instala o executor depois
// de montar a policy, e os providers que leram a tabela antes veem os limites e features atuais.
ShipOotWorldGraphsV1 worldGraphsService{};

void RefreshWorldGraphsService() {
    auto& service = worldGraphsService;
    const auto* executor = S().executor;
    service.size = sizeof(ShipOotWorldGraphsV1);
    service.acquire = GraphsAcquire;
    service.release = GraphsRelease;
    service.activate = GraphsActivate;
    service.deactivate = GraphsDeactivate;
    service.set_parameters = GraphsParameters;
    service.max_passes = executor ? Limit(LINKSPAN_OOT_GRAPH_MAX_PASSES, executor->maxPasses) : 0;
    service.max_inputs = executor ? Limit(LINKSPAN_OOT_GRAPH_MAX_INPUTS, executor->maxInputs) : 0;
    service.max_outputs = executor ? Limit(LINKSPAN_OOT_GRAPH_MAX_OUTPUTS, executor->maxOutputs) : 0;
    service.max_textures = executor ? Limit(LINKSPAN_OOT_GRAPH_MAX_TEXTURES, executor->maxTextures) : 0;
    service.max_bindings = executor ? Limit(LINKSPAN_OOT_GRAPH_MAX_BINDINGS, executor->maxBindings) : 0;
    service.features = executor ? executor->features : 0;
}
} // namespace

const ShipOotWorldGraphsV1& GetOotNativeWorldGraphsService() {
    RefreshWorldGraphsService();
    return worldGraphsService;
}

const ShipOotFogBoxServiceV1& GetOotNativeFogBoxService() {
    static const ShipOotFogBoxServiceV1 service{ sizeof(ShipOotFogBoxServiceV1), FogBoxSubmit };
    return service;
}

void ReleaseOotGraphicsOwner(std::string_view owner) {
    auto& s = S();
    for (auto it = s.owners.begin(); it != s.owners.end();) {
        if (it->second.owner == owner) {
            RemoveObjects(it->first);
            it = s.owners.erase(it);
        } else {
            ++it;
        }
    }
}

void InitializeOotGraphics(std::thread::id gameThread) {
    S().thread = gameThread;
    S().windowOpen = true;
}

void CloseOotGraphicsAcquireWindow() {
    S().windowOpen = false;
}

bool OotGraphicsAcquireWindowOpen() {
    return S().windowOpen;
}

void ResetOotGraphicsForTests() {
    auto& s = S();
    const auto* executor = s.executor;
    const auto game = s.game;
    const uint64_t nextHandle = s.nextHandle; // handles nunca se repetem, nem entre testes
    s = State{};
    s.executor = executor;
    s.game = game;
    s.nextHandle = nextHandle;
    Surfaces().store(std::make_shared<const std::vector<OotSurfaceMaterialEntry>>());
}

void SetOotGraphicsGameBridge(const OotGraphicsGameBridge& bridge) {
    S().game = bridge;
}

void SetOotWorldGraphExecutor(const OotWorldGraphExecutor* executor) {
    S().executor = executor;
    RefreshWorldGraphsService();
}

bool OotWorldGraphActive() {
    return S().activeGraph != nullptr;
}

bool ReadOotSnapshot(std::string_view name, OotSnapshotView& view) {
    const auto* record = FindResource(name);
    if (!record || !Published(*record))
        return false;
    view.bytes = record->bytes;
    view.revision = record->revision;
    view.desc = record->desc;
    view.desc.byte_count = static_cast<uint32_t>(record->bytes->size());
    return true;
}

const OotSurfaceMaterial* FindOotSurfaceMaterial(int32_t scene, std::string_view texture, uint32_t width,
                                                 uint32_t height, uint32_t flags) {
    for (const auto& [id, material] : S().materials)
        if (Matches(material.data, scene, texture, width, height, flags))
            return &material.data;
    return nullptr;
}

bool OotSceneHasSurfaceMaterials(int32_t scene) {
    for (const auto& [id, material] : S().materials)
        if (material.data.scene == LINKSPAN_OOT_MATERIAL_ANY_SCENE || material.data.scene == scene)
            return true;
    return false;
}

std::shared_ptr<const std::vector<OotSurfaceMaterialEntry>> OotSurfaceMaterialsSnapshot() {
    return Surfaces().load();
}

uint64_t OotSurfaceMaterialsRevision() {
    return S().materialsRevision;
}

std::vector<OotTransmissionMaterial> OotTransmissionMaterialsForScene(int32_t scene) {
    std::vector<OotTransmissionMaterial> result;
    for (const auto& [id, material] : S().transmissions)
        if (material.data.scene == scene)
            result.push_back(material.data);
    return result;
}

void OpenOotFogBoxWindow(void* play) {
    auto& s = S();
    s.fogPlay = play;
    s.boxSubmitted = false;
}

void CloseOotFogBoxWindow() {
    auto& s = S();
    s.fogPlay = nullptr;
    s.boxSubmitted = false;
}

bool TakeOotFogBox(void* play, bool gridSubmitted, ShipOotFogBoxV1& box) {
    auto& s = S();
    if (!play || play != s.fogPlay || !s.boxSubmitted || gridSubmitted)
        return false;
    box = s.box;
    return true;
}

} // namespace ShipLuaHost
