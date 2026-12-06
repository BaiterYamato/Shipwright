#include "GraphicsContractLayout.h"

static ShipNativeStatus SHIP_NATIVE_CALL acquire_owner(const ShipNativeRuntime* runtime, uint64_t* handle) {
    (void)runtime;
    (void)handle;
    return SHIP_NATIVE_UNSUPPORTED;
}

int main(void) {
    ShipOotEffectHookV1 effect = { 0 };
    ShipOotLimbTransformHookV1 limb = { 0 };
    ShipOotWorldDrawHookV1 draw = { 0 };
    ShipOotSnapshotDescV1 snapshot = { 0 };
    ShipOotMaterialV1 material = { 0 };
    ShipOotTransmissionMaterialV1 transmission = { 0 };
    ShipOotWorldGraphV1 graph = { 0 };
    ShipOotGraphInputV1 input = { 0 };
    ShipOotFogBoxV1 fog = { 0 };
    ShipOotSnapshotsV1 snapshots = { 0 };
    ShipOotMaterialsV1 materials = { 0 };
    ShipOotWorldGraphsV1 graphs = { 0 };
    effect.size = sizeof(effect);
    effect.event.fragment.display_list.size = sizeof(effect.event.fragment.display_list);
    effect.event.fragment.display_list.object_slot = -1;
    limb.size = sizeof(limb);
    limb.path = LINKSPAN_OOT_LIMB_PATH_GAMEPLAY;
    draw.size = sizeof(draw);
    snapshot.size = sizeof(snapshot);
    material.size = sizeof(material);
    material.flags_mask = LINKSPAN_OOT_MATERIAL_ALPHA_CUTOUT | LINKSPAN_OOT_MATERIAL_CLAMP_V;
    transmission.size = sizeof(transmission);
    graph.size = sizeof(graph);
    input.size = sizeof(input);
    input.sampler_flags = 0u;
    fog.size = sizeof(fog);
    snapshots.acquire = acquire_owner;
    materials.acquire = acquire_owner;
    graphs.acquire = acquire_owner;
    graphs.features = LINKSPAN_OOT_GRAPH_FEATURE_TRANSMISSION;
    return !(effect.size && effect.event.fragment.display_list.size && limb.size && limb.path && draw.size &&
             snapshot.size && material.size && material.flags_mask && transmission.size && graph.size && input.size &&
             !input.sampler_flags && fog.size && snapshots.acquire && materials.acquire && graphs.acquire &&
             graphs.features);
}
