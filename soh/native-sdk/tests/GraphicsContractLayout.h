#ifndef LINKSPAN_GRAPHICS_CONTRACT_LAYOUT_H
#define LINKSPAN_GRAPHICS_CONTRACT_LAYOUT_H

/* HOST-SLIM-002 A1: frozen x64 layout of the graphics contract V1. Included by
 * the C and the C++ test, so a layout drift fails both compilers. */
#include "oot_graphics_hooks.h"
#include "oot_graphics_services.h"

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
#define LS_LAYOUT(expr, message) static_assert(expr, message)
#else
#define LS_LAYOUT(expr, message) _Static_assert(expr, message)
#endif

#define LS_SIZE(type, bytes) LS_LAYOUT(sizeof(type) == (bytes), #type " size")
#define LS_AT(type, field, bytes) LS_LAYOUT(offsetof(type, field) == (bytes), #type "." #field " offset")

LS_AT(ShipOotEffectHookV1, size, 0);
LS_AT(ShipOotLimbTransformHookV1, size, 0);
LS_AT(ShipOotWorldDrawHookV1, size, 0);
LS_AT(ShipOotEnvironmentV1, size, 0);
LS_AT(ShipOotSnapshotsV1, size, 0);
LS_AT(ShipOotMaterialsV1, size, 0);
LS_AT(ShipOotWorldGraphsV1, size, 0);
LS_AT(ShipOotFogBoxServiceV1, size, 0);

/* Pointer-free structs: same layout on every supported target. */
LS_SIZE(ShipOotBushCutEventV1, 24);
LS_SIZE(ShipOotTreeLeafEventV1, 16);
LS_AT(ShipOotExplosionEventV1, scale, 36);
LS_AT(ShipOotExplosionEventV1, layered, 40);
LS_SIZE(ShipOotExplosionEventV1, 44);
LS_AT(ShipOotSwordSweepEventV1, weapon_action, 24);
LS_SIZE(ShipOotSwordSweepEventV1, 28);
LS_AT(ShipOotWaterEventV1, radius, 12);
LS_AT(ShipOotWaterEventV1, splash_type, 18);
LS_AT(ShipOotWaterEventV1, primary_rgba, 22);
LS_AT(ShipOotWaterEventV1, environment_rgba, 26);
LS_AT(ShipOotWaterEventV1, has_primary, 30);
LS_AT(ShipOotWaterEventV1, reserved, 32);
LS_SIZE(ShipOotWaterEventV1, 36);
LS_AT(ShipOotSnapshotDescV1, byte_count, 24);
LS_AT(ShipOotSnapshotDescV1, minimum, 28);
LS_AT(ShipOotSnapshotDescV1, maximum, 40);
LS_SIZE(ShipOotSnapshotDescV1, 52);
LS_AT(ShipOotFogBoxV1, minimum, 4);
LS_AT(ShipOotFogBoxV1, color, 28);
LS_AT(ShipOotFogBoxV1, extinction, 40);
LS_AT(ShipOotFogBoxV1, mode, 52);
LS_SIZE(ShipOotFogBoxV1, 56);

#if UINTPTR_MAX == UINT64_MAX
#define LS_X64_LAYOUT_CHECKED 1
LS_AT(ShipOotDisplayListRefV1, object_id, 4);
LS_AT(ShipOotDisplayListRefV1, object_slot, 6);
LS_AT(ShipOotDisplayListRefV1, scene_epoch, 8);
LS_AT(ShipOotDisplayListRefV1, object_segment, 16);
LS_AT(ShipOotDisplayListRefV1, display_list, 24);
LS_SIZE(ShipOotDisplayListRefV1, 32);

LS_AT(ShipOotFragmentEventV1, gravity, 36);
LS_AT(ShipOotFragmentEventV1, life, 52);
LS_AT(ShipOotFragmentEventV1, color_index, 56);
LS_AT(ShipOotFragmentEventV1, object_id, 58);
LS_AT(ShipOotFragmentEventV1, display_list, 64);
LS_SIZE(ShipOotFragmentEventV1, 96);

LS_AT(ShipOotEffectHookV1, kind, 4);
LS_AT(ShipOotEffectHookV1, play_state, 8);
LS_AT(ShipOotEffectHookV1, actor, 16);
LS_AT(ShipOotEffectHookV1, consumed, 24);
LS_AT(ShipOotEffectHookV1, event, 32);
LS_SIZE(ShipOotEffectHookV1, 128);

LS_AT(ShipOotLimbTransformHookV1, path, 4);
LS_AT(ShipOotLimbTransformHookV1, play_state, 8);
LS_AT(ShipOotLimbTransformHookV1, player, 16);
LS_AT(ShipOotLimbTransformHookV1, limb, 24);
LS_AT(ShipOotLimbTransformHookV1, pos, 28);
LS_AT(ShipOotLimbTransformHookV1, rot, 40);
LS_AT(ShipOotLimbTransformHookV1, parent_matrix, 48);
LS_SIZE(ShipOotLimbTransformHookV1, 112);

LS_AT(ShipOotWorldDrawHookV1, layer, 4);
LS_AT(ShipOotWorldDrawHookV1, play_state, 8);
LS_AT(ShipOotWorldDrawHookV1, scene_epoch, 16);
LS_AT(ShipOotWorldDrawHookV1, frame, 24);
LS_SIZE(ShipOotWorldDrawHookV1, 32);

LS_AT(ShipOotEnvironmentFrameV1, frame, 4);
LS_AT(ShipOotEnvironmentFrameV1, scene_epoch, 8);
LS_AT(ShipOotEnvironmentFrameV1, delta_seconds, 16);
LS_AT(ShipOotEnvironmentFrameV1, scene_id, 24);
LS_AT(ShipOotEnvironmentFrameV1, player_position, 32);
LS_AT(ShipOotEnvironmentFrameV1, wind_direction, 56);
LS_AT(ShipOotEnvironmentFrameV1, wind_speed, 68);
LS_AT(ShipOotEnvironmentFrameV1, ambient_rgb, 76);
LS_AT(ShipOotEnvironmentFrameV1, sun_direction, 88);
LS_AT(ShipOotEnvironmentFrameV1, day_fraction, 100);
LS_SIZE(ShipOotEnvironmentFrameV1, 104);
LS_AT(ShipOotEnvironmentV1, read, 8);
LS_AT(ShipOotEnvironmentV1, display_list_resident, 16);
LS_SIZE(ShipOotEnvironmentV1, 24);

LS_AT(ShipOotSnapshotInfoV1, desc, 4);
LS_AT(ShipOotSnapshotInfoV1, revision, 56);
LS_AT(ShipOotSnapshotInfoV1, scene_epoch, 64);
LS_SIZE(ShipOotSnapshotInfoV1, 72);
LS_AT(ShipOotSnapshotsV1, acquire, 8);
LS_AT(ShipOotSnapshotsV1, publish, 40);
LS_AT(ShipOotSnapshotsV1, is_requested, 64);
LS_AT(ShipOotSnapshotsV1, read, 80);
LS_SIZE(ShipOotSnapshotsV1, 88);

LS_AT(ShipOotMaterialV1, texture_path, 8);
LS_AT(ShipOotMaterialV1, scene_id, 16);
LS_AT(ShipOotMaterialV1, flags_value, 32);
LS_AT(ShipOotMaterialV1, normal_map_path, 40);
LS_AT(ShipOotMaterialV1, specular_map_path, 48);
LS_SIZE(ShipOotMaterialV1, 56);
LS_AT(ShipOotTransmissionMaterialV1, scene_id, 4);
LS_AT(ShipOotTransmissionMaterialV1, texture_path, 8);
LS_AT(ShipOotTransmissionMaterialV1, tint, 16);
LS_AT(ShipOotTransmissionMaterialV1, light, 32);
LS_SIZE(ShipOotTransmissionMaterialV1, 48);
LS_AT(ShipOotMaterialsV1, register_material, 24);
LS_AT(ShipOotMaterialsV1, register_transmission, 40);
LS_AT(ShipOotMaterialsV1, unregister_transmission, 48);
LS_SIZE(ShipOotMaterialsV1, 56);

LS_AT(ShipOotGraphSourceV1, text_bytes, 24);
LS_SIZE(ShipOotGraphSourceV1, 32);
LS_AT(ShipOotGraphInputV1, name, 16);
LS_AT(ShipOotGraphInputV1, sampler_flags, 24);
LS_SIZE(ShipOotGraphInputV1, 32);
LS_AT(ShipOotGraphTextureV1, byte_count, 24);
LS_SIZE(ShipOotGraphTextureV1, 32);
LS_AT(ShipOotGraphBindingV1, schema_version, 16);
LS_AT(ShipOotGraphBindingV1, slot, 20);
LS_AT(ShipOotGraphBindingV1, byte_count, 24);
LS_SIZE(ShipOotGraphBindingV1, 32);
LS_AT(ShipOotGraphPassV1, language, 40);
LS_AT(ShipOotGraphPassV1, fog_after, 72);
LS_AT(ShipOotGraphPassV1, inputs, 80);
LS_AT(ShipOotGraphPassV1, input_count, 88);
LS_AT(ShipOotGraphPassV1, bindings, 96);
LS_AT(ShipOotGraphPassV1, binding_count, 104);
LS_SIZE(ShipOotGraphPassV1, 112);
LS_AT(ShipOotWorldGraphV1, passes, 48);
LS_SIZE(ShipOotWorldGraphV1, 64);
LS_AT(ShipOotWorldGraphsV1, set_parameters, 40);
LS_AT(ShipOotWorldGraphsV1, max_passes, 48);
LS_AT(ShipOotWorldGraphsV1, max_bindings, 64);
LS_AT(ShipOotWorldGraphsV1, features, 68);
LS_SIZE(ShipOotWorldGraphsV1, 72);
LS_AT(ShipOotFogBoxServiceV1, submit, 8);
LS_SIZE(ShipOotFogBoxServiceV1, 16);
#endif
#ifndef LS_X64_LAYOUT_CHECKED
/* A 64-bit target must never skip the block above. */
LS_LAYOUT(sizeof(void*) != 8, "x64 layout checks skipped");
#endif

/* Constants that the host shaders and the Policroma V3 bridge already use. */
LS_LAYOUT(LINKSPAN_OOT_GRAPH_CB_TRANSMISSION_VECTORS == 153u, "b3 vectors");
LS_LAYOUT(LINKSPAN_OOT_GRAPH_CB_DECALS_VECTORS == 1u + 32u * 3u, "b7 vectors");
LS_LAYOUT(LINKSPAN_OOT_GRAPH_CB_IRIS == 10u && LINKSPAN_OOT_GRAPH_CB_FIRST_FREE == 11u, "slot ranges");
LS_LAYOUT(LINKSPAN_OOT_GRAPH_MAX_BINDINGS == 3u + (LINKSPAN_OOT_GRAPH_CB_LAST - LINKSPAN_OOT_GRAPH_CB_FIRST_FREE + 1u),
          "binding slots");
LS_LAYOUT(LINKSPAN_OOT_GRAPH_FEATURE_SKY_EXPOSURE == 32u, "Policroma V3 feature bits");
LS_LAYOUT(LINKSPAN_OOT_GRAPH_SAMPLER_LINEAR_CLAMP == 0u && LINKSPAN_OOT_GRAPH_SAMPLER_LINEAR_WRAP == 1u,
          "fixed s0/s1 samplers");
LS_LAYOUT(LINKSPAN_OOT_TICK_PRIORITY_WIND > LINKSPAN_OOT_TICK_PRIORITY_CONSUMERS &&
              LINKSPAN_OOT_TICK_PRIORITY_CONSUMERS > LINKSPAN_OOT_TICK_PRIORITY_WATER &&
              LINKSPAN_OOT_TICK_PRIORITY_WATER > LINKSPAN_OOT_TICK_PRIORITY_SURFACE,
          "tick bands");

#endif
