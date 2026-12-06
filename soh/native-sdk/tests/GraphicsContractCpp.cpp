#include "GraphicsContractLayout.h"

#include <cstring>
#include <type_traits>

static_assert(std::is_standard_layout_v<ShipOotEffectHookV1>);
static_assert(std::is_standard_layout_v<ShipOotWorldGraphV1>);
static_assert(std::is_standard_layout_v<ShipOotDisplayListRefV1>);
static_assert(std::is_trivially_copyable_v<ShipOotEffectHookV1>);
static_assert(std::is_trivially_copyable_v<ShipOotLimbTransformHookV1>);
using AcquireOwnerFn = ShipNativeStatus (SHIP_NATIVE_CALL *)(const ShipNativeRuntime*, uint64_t*);
static_assert(std::is_same_v<decltype(ShipOotSnapshotsV1::acquire), AcquireOwnerFn>);
static_assert(std::is_same_v<decltype(ShipOotMaterialsV1::acquire), AcquireOwnerFn>);
static_assert(std::is_same_v<decltype(ShipOotWorldGraphsV1::acquire), AcquireOwnerFn>);
static_assert(std::is_same_v<decltype(ShipOotEnvironmentFrameV1::scene_epoch), uint64_t>);
static_assert(std::is_same_v<decltype(ShipOotSnapshotInfoV1::scene_epoch), uint64_t>);
static_assert(std::is_same_v<decltype(ShipOotDisplayListRefV1::scene_epoch), uint64_t>);
static_assert(std::is_same_v<decltype(ShipOotWorldDrawHookV1::scene_epoch), uint64_t>);

int main() {
    ShipOotSnapshotsV1 snapshots{};
    ShipOotMaterialsV1 materials{};
    ShipOotWorldGraphsV1 graphs{};
    ShipOotEnvironmentV1 environment{};
    snapshots.size = sizeof(snapshots);
    materials.size = sizeof(materials);
    graphs.size = sizeof(graphs);
    environment.size = sizeof(environment);
    const bool shadowNames = std::strcmp(LINKSPAN_OOT_GRAPH_SHADOW_SUN, "sun") == 0 &&
                             std::strcmp(LINKSPAN_OOT_GRAPH_SHADOW_GEOMETRY, "geometry") == 0 &&
                             std::strcmp(LINKSPAN_OOT_GRAPH_SHADOW_FOG, "fog") == 0 &&
                             std::strcmp(LINKSPAN_OOT_GRAPH_SHADOW_POINT, "point") == 0;
    return !(snapshots.size && materials.size && graphs.size && environment.size && shadowNames);
}
