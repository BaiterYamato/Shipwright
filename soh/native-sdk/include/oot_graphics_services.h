#ifndef LINKSPAN_OOT_GRAPHICS_SERVICES_H
#define LINKSPAN_OOT_GRAPHICS_SERVICES_H

#include <shiplua/native/ship_native_abi.h>

#include "oot_graphics_hooks.h"

/* SDK v1 (D3): environment is EXPERIMENTAL (it takes play_state), as are
 * snapshots and fog_box; materials and world_graph are STABLE. Levels:
 * oot_api_levels.h. */
#define LINKSPAN_OOT_ENVIRONMENT_SERVICE "linkspan.oot.environment"
#define LINKSPAN_OOT_SNAPSHOTS_SERVICE "linkspan.oot.snapshots"
#define LINKSPAN_OOT_MATERIALS_SERVICE "linkspan.oot.materials"
#define LINKSPAN_OOT_WORLD_GRAPH_SERVICE "linkspan.oot.world_graph"
#define LINKSPAN_OOT_FOG_BOX_SERVICE "linkspan.oot.fog_box"
#define LINKSPAN_OOT_GRAPHICS_SERVICE_VERSION 1u

/* All service calls run on the game thread unless explicitly stated otherwise.
 * Owner handles (acquire/release):
 * - acquire is valid only during the provider's init, outside any hook
 *   dispatch; inside a dispatch it returns UNSUPPORTED;
 * - the runtime must be the one the provider received; the host resolves the
 *   manifest mod id from the hook registry, not from the runtime contents;
 * - a second acquire by the same provider returns the same handle with OK;
 * - handles are opaque, nonzero 64-bit values that are never reused in the
 *   process, including after a provider reload;
 * - after the provider's unload every call with its handle returns
 *   INVALID_ARGUMENT without effect, including calls made from shutdown;
 * - release and unload remove every owned object.
 * Returned tables belong to the host and follow get_service's lifetime. Input
 * strings are NUL-terminated UTF-8. Arrays and their nested data are borrowed
 * during a call and copied on success. */
#define LINKSPAN_OOT_GRAPHICS_MAX_NAME 128u
#define LINKSPAN_OOT_GRAPHICS_MAX_PATH 512u
#define LINKSPAN_OOT_SNAPSHOT_MAX_BYTES (4u * 1024u * 1024u)
#define LINKSPAN_OOT_GRAPH_MAX_PASSES 16u
#define LINKSPAN_OOT_GRAPH_MAX_INPUTS 16u
#define LINKSPAN_OOT_GRAPH_MAX_OUTPUTS 8u
#define LINKSPAN_OOT_GRAPH_MAX_TEXTURES 6u
#define LINKSPAN_OOT_GRAPH_MAX_SOURCES 64u
/* Bindings target b5..b7 or b11..b13. */
#define LINKSPAN_OOT_GRAPH_MAX_BINDINGS 6u
#define LINKSPAN_OOT_GRAPH_MAX_SOURCE_BYTES (1024u * 1024u)

typedef struct ShipOotEnvironmentFrameV1 {
    uint32_t size;
    uint32_t frame;
    uint64_t scene_epoch;
    float delta_seconds; /* gameplay time; zero when paused */
    uint32_t paused;
    int32_t scene_id, room_id;
    float player_position[3], camera_position[3];
    float wind_direction[3]; /* raw scene direction; zero if absent */
    float wind_speed;        /* raw scene value 0..255 */
    float rain;              /* 0..1 */
    float ambient_rgb[3];    /* linear 0..1 */
    float sun_direction[3];  /* unit vector toward sun; zero if unavailable */
    float day_fraction;      /* 0..1 */
} ShipOotEnvironmentFrameV1;

typedef struct ShipOotEnvironmentV1 {
    uint32_t size;
    ShipNativeStatus (SHIP_NATIVE_CALL* read)(void* play_state, ShipOotEnvironmentFrameV1* output);
    /* resident=1 when ref->scene_epoch is the current epoch and object_id is
     * still loaded in object_slot at object_segment. Valid from world_draw. */
    ShipNativeStatus (SHIP_NATIVE_CALL* display_list_resident)(void* play_state, const ShipOotDisplayListRefV1* ref,
                                                                uint32_t* resident);
} ShipOotEnvironmentV1;

#define LINKSPAN_OOT_SNAPSHOT_BYTES 1u
#define LINKSPAN_OOT_SNAPSHOT_F32_BUFFER 2u
#define LINKSPAN_OOT_SNAPSHOT_RGBA16F_TEXTURE 3u
#define LINKSPAN_OOT_SNAPSHOT_VECTOR3_GRID_F32 4u

/* Bytes are row-major, tightly packed. F32 values and IEEE binary16 channels
 * use host little-endian encoding. A vector grid has dimensions width*height*
 * depth with XYZ components per cell, X fastest, then Y, then Z. Bounds are
 * world-space sample centers. Unknown kind/version must be rejected. */
typedef struct ShipOotSnapshotDescV1 {
    uint32_t size;
    uint32_t kind, schema_version;
    uint32_t width, height, depth;
    uint32_t byte_count;
    float minimum[3], maximum[3];
} ShipOotSnapshotDescV1;

typedef struct ShipOotSnapshotInfoV1 {
    uint32_t size;
    ShipOotSnapshotDescV1 desc;
    uint64_t revision; /* host-assigned, nonzero, changes after every publish */
    uint64_t scene_epoch;
} ShipOotSnapshotInfoV1;

typedef struct ShipOotSnapshotsV1 {
    uint32_t size;
    ShipNativeStatus (SHIP_NATIVE_CALL* acquire)(const ShipNativeRuntime* runtime, uint64_t* owner_handle);
    ShipNativeStatus (SHIP_NATIVE_CALL* release)(uint64_t owner_handle);
    /* name is globally unique as '<mod-id>/<resource>'; the host rejects with
     * INVALID_ARGUMENT a prefix other than the owner's manifest id. */
    ShipNativeStatus (SHIP_NATIVE_CALL* declare_resource)(uint64_t owner_handle, const char* name,
                                                          const ShipOotSnapshotDescV1* desc, uint64_t* resource);
    ShipNativeStatus (SHIP_NATIVE_CALL* remove_resource)(uint64_t owner_handle, uint64_t resource);
    /* scene_epoch must be the current epoch; an older one returns FAILURE and
     * leaves the previous revision in place. */
    ShipNativeStatus (SHIP_NATIVE_CALL* publish)(uint64_t owner_handle, uint64_t resource,
                                                  const void* bytes, uint32_t byte_count, uint64_t scene_epoch);
    /* subscribe marks interest; release or unsubscribe removes it. */
    ShipNativeStatus (SHIP_NATIVE_CALL* subscribe)(uint64_t owner_handle, const char* name, uint64_t* subscription);
    ShipNativeStatus (SHIP_NATIVE_CALL* unsubscribe)(uint64_t owner_handle, uint64_t subscription);
    /* requested=1 while any subscription, or any input or binding of the
     * active world graph, names the resource. */
    ShipNativeStatus (SHIP_NATIVE_CALL* is_requested)(uint64_t owner_handle, uint64_t resource, uint32_t* requested);
    /* read copies one coherent version. NULL/0 queries required size; revision
     * 0 accepts latest, otherwise FAILURE if changed since info was read. */
    ShipNativeStatus (SHIP_NATIVE_CALL* info)(uint64_t owner_handle, uint64_t subscription,
                                              ShipOotSnapshotInfoV1* output);
    ShipNativeStatus (SHIP_NATIVE_CALL* read)(uint64_t owner_handle, uint64_t subscription, uint64_t revision,
                                              void* output, uint32_t capacity, uint32_t* required);
} ShipOotSnapshotsV1;

#define LINKSPAN_OOT_MATERIAL_ANY_SCENE (-1)
/* Tile state of the matched texture: CLAMP_U = cms clamp, CLAMP_V = cmt
 * clamp. ALPHA_CUTOUT = the draw uses the texture-edge cutout combiner (holes
 * discarded, surviving alpha 1); it is not alpha blending. */
#define LINKSPAN_OOT_MATERIAL_CLAMP_U 1u
#define LINKSPAN_OOT_MATERIAL_CLAMP_V 2u
#define LINKSPAN_OOT_MATERIAL_ALPHA_CUTOUT 4u

/* The texture key is a VFS path without __OTR__. Zero width/height are
 * wildcards. Map paths point to the provider's mounted package, not the exe
 * directory; the PNG format is in graphics-contract.md. No map means neutral
 * normal/specular. Conflicting match keys are rejected, without changing the
 * current registry. A bit set in flags_mask must match flags_value; unset bits
 * are wildcards. */
typedef struct ShipOotMaterialV1 {
    uint32_t size;
    const char* texture_path;
    int32_t scene_id;
    uint32_t width, height, flags_mask, flags_value;
    const char* normal_map_path;
    const char* specular_map_path;
} ShipOotMaterialV1;

/* Transmissive surface, such as glass: triangles drawn with texture_path in
 * scene_id are captured per frame into LinkSpanTransmission (b3). tint is
 * linear RGB plus strength in w; light is the world-space anchor XYZ of the
 * shadowing light plus its radius in w. A strength of zero keeps the
 * transmission but no point shadow. */
/* At most 4 transmission materials per scene and 48 captured triangles per frame. */
#define LINKSPAN_OOT_MAX_TRANSMISSION_MATERIALS 4u
#define LINKSPAN_OOT_MAX_TRANSMISSION_TRIANGLES 48u
typedef struct ShipOotTransmissionMaterialV1 {
    uint32_t size;
    int32_t scene_id; /* a concrete scene; ANY_SCENE is rejected */
    const char* texture_path;
    float tint[4];
    float light[4];
} ShipOotTransmissionMaterialV1;

typedef struct ShipOotMaterialsV1 {
    uint32_t size;
    ShipNativeStatus (SHIP_NATIVE_CALL* acquire)(const ShipNativeRuntime* runtime, uint64_t* owner_handle);
    ShipNativeStatus (SHIP_NATIVE_CALL* release)(uint64_t owner_handle);
    ShipNativeStatus (SHIP_NATIVE_CALL* register_material)(uint64_t owner_handle,
                                                           const ShipOotMaterialV1* material, uint64_t* handle);
    ShipNativeStatus (SHIP_NATIVE_CALL* unregister_material)(uint64_t owner_handle, uint64_t handle);
    /* Same scene and texture twice, or a fifth material in a scene, is
     * rejected (INVALID_ARGUMENT / LIMIT) without changing the registry. */
    ShipNativeStatus (SHIP_NATIVE_CALL* register_transmission)(uint64_t owner_handle,
                                                               const ShipOotTransmissionMaterialV1* material,
                                                               uint64_t* handle);
    ShipNativeStatus (SHIP_NATIVE_CALL* unregister_transmission)(uint64_t owner_handle, uint64_t handle);
} ShipOotMaterialsV1;

#define LINKSPAN_OOT_GRAPH_INPUT_NONE 0u
#define LINKSPAN_OOT_GRAPH_INPUT_SCENE_COLOR 1u
#define LINKSPAN_OOT_GRAPH_INPUT_SCENE_DEPTH 2u
#define LINKSPAN_OOT_GRAPH_INPUT_SCENE_SHADOW 3u
#define LINKSPAN_OOT_GRAPH_INPUT_SCENE_MATERIAL_NORMAL 4u
#define LINKSPAN_OOT_GRAPH_INPUT_SCENE_MATERIAL_SPECULAR 5u
#define LINKSPAN_OOT_GRAPH_INPUT_PREVIOUS_PASS 6u
#define LINKSPAN_OOT_GRAPH_INPUT_HISTORY 7u
#define LINKSPAN_OOT_GRAPH_INPUT_TEXTURE 8u
#define LINKSPAN_OOT_GRAPH_INPUT_SNAPSHOT 9u
#define LINKSPAN_OOT_GRAPH_INPUT_ZERO 10u
#define LINKSPAN_OOT_GRAPH_INPUT_ONE 11u
#define LINKSPAN_OOT_GRAPH_INPUT_NOISE 12u

/* Names accepted by INPUT_SCENE_SHADOW. */
#define LINKSPAN_OOT_GRAPH_SHADOW_SUN "sun"
#define LINKSPAN_OOT_GRAPH_SHADOW_GEOMETRY "geometry"
#define LINKSPAN_OOT_GRAPH_SHADOW_FOG "fog"
#define LINKSPAN_OOT_GRAPH_SHADOW_POINT "point"

#define LINKSPAN_OOT_GRAPH_FORMAT_RGBA8 1u
#define LINKSPAN_OOT_GRAPH_FORMAT_RGBA16F 2u
#define LINKSPAN_OOT_GRAPH_SHADER_HLSL 1u
#define LINKSPAN_OOT_GRAPH_SHADER_GLSL 2u
#define LINKSPAN_OOT_GRAPH_SHADER_MSL 3u

/* Constant-buffer slots of a pass, with the HLSL block name and its size in
 * float4 vectors. The layout of each block is frozen per version in
 * graphics-contract.md. Host-owned blocks (b0..b4, b8..b10) are filled by the
 * host when the shader declares them and cannot be targeted by a binding.
 * b5..b7 keep their legacy names but are filled from a binding whose snapshot
 * has exactly that size. b11..b13 are free for bindings. */
/* b0 LinkSpanCamera */
#define LINKSPAN_OOT_GRAPH_CB_CAMERA 0u
#define LINKSPAN_OOT_GRAPH_CB_CAMERA_VECTORS 9u
/* b1 LinkSpanScene */
#define LINKSPAN_OOT_GRAPH_CB_SCENE 1u
#define LINKSPAN_OOT_GRAPH_CB_SCENE_VECTORS 36u
/* b2 LinkSpanSunShadow: three cascades, or the single-map prefix */
#define LINKSPAN_OOT_GRAPH_CB_SUN_SHADOW 2u
#define LINKSPAN_OOT_GRAPH_CB_SUN_SHADOW_VECTORS 15u
#define LINKSPAN_OOT_GRAPH_CB_SUN_SHADOW_SINGLE_VECTORS 4u
/* b3 LinkSpanTransmission */
#define LINKSPAN_OOT_GRAPH_CB_TRANSMISSION 3u
#define LINKSPAN_OOT_GRAPH_CB_TRANSMISSION_VECTORS \
    (1u + 2u * LINKSPAN_OOT_MAX_TRANSMISSION_MATERIALS + 3u * LINKSPAN_OOT_MAX_TRANSMISSION_TRIANGLES)
/* b4 LinkSpanPointShadow */
#define LINKSPAN_OOT_GRAPH_CB_POINT_SHADOW 4u
#define LINKSPAN_OOT_GRAPH_CB_POINT_SHADOW_VECTORS_PER_LIGHT 2u
#define LINKSPAN_OOT_GRAPH_MAX_POINT_SHADOW_LIGHTS 2u
/* b5 LinkSpanWaterRipple, snapshot-backed */
#define LINKSPAN_OOT_GRAPH_CB_WATER_RIPPLE 5u
#define LINKSPAN_OOT_GRAPH_CB_WATER_RIPPLE_VECTORS 2u
/* b6 LinkSpanWeather, snapshot-backed: wet frame + wind frame, or the wet prefix */
#define LINKSPAN_OOT_GRAPH_CB_WEATHER 6u
#define LINKSPAN_OOT_GRAPH_CB_WEATHER_VECTORS 4u
#define LINKSPAN_OOT_GRAPH_CB_WEATHER_WET_VECTORS 2u
/* b7 LinkSpanDecals, snapshot-backed */
#define LINKSPAN_OOT_GRAPH_CB_DECALS 7u
#define LINKSPAN_OOT_GRAPH_CB_DECALS_VECTORS 97u
/* b8 LinkSpanHistory */
#define LINKSPAN_OOT_GRAPH_CB_HISTORY 8u
#define LINKSPAN_OOT_GRAPH_CB_HISTORY_VECTORS 1u
/* b9 LinkSpanTemporal */
#define LINKSPAN_OOT_GRAPH_CB_TEMPORAL 9u
#define LINKSPAN_OOT_GRAPH_CB_TEMPORAL_VECTORS 10u
/* b10 LinkSpanIris; a shader may declare a prefix of at least MIN vectors */
#define LINKSPAN_OOT_GRAPH_CB_IRIS 10u
#define LINKSPAN_OOT_GRAPH_CB_IRIS_VECTORS 13u
#define LINKSPAN_OOT_GRAPH_CB_IRIS_MIN_VECTORS 10u
/* b11..b13 are free for bindings */
#define LINKSPAN_OOT_GRAPH_CB_FIRST_FREE 11u
#define LINKSPAN_OOT_GRAPH_CB_LAST 13u

/* Texture slots with reserved names: t4 LinkSpanWaterRippleField is filled
 * from an RGBA16F snapshot input; t5..t7 LinkSpanTemporalColor,
 * LinkSpanTemporalDepth and LinkSpanTemporalCurrentDepth are host-owned. Under
 * any other name those slots are ordinary inputs. */
#define LINKSPAN_OOT_GRAPH_T_WATER_RIPPLE_FIELD 4u
#define LINKSPAN_OOT_GRAPH_T_TEMPORAL_FIRST 5u
#define LINKSPAN_OOT_GRAPH_T_TEMPORAL_LAST 7u

/* Feature bits of ShipOotWorldGraphsV1.features. The first six keep the
 * values of the Policroma V3 bridge. */
#define LINKSPAN_OOT_GRAPH_FEATURE_SHADER_MODEL_5 1u
#define LINKSPAN_OOT_GRAPH_FEATURE_IRIS_CONSTANTS 2u
#define LINKSPAN_OOT_GRAPH_FEATURE_PACK_TEXTURES 4u
#define LINKSPAN_OOT_GRAPH_FEATURE_PROVIDER_PARAMETERS 8u
#define LINKSPAN_OOT_GRAPH_FEATURE_FOG_RAMP 16u
#define LINKSPAN_OOT_GRAPH_FEATURE_SKY_EXPOSURE 32u
#define LINKSPAN_OOT_GRAPH_FEATURE_TRANSMISSION 64u
#define LINKSPAN_OOT_GRAPH_FEATURE_TEMPORAL 128u
#define LINKSPAN_OOT_GRAPH_FEATURE_SUN_CASCADES 256u
#define LINKSPAN_OOT_GRAPH_FEATURE_POINT_SHADOW 512u

typedef struct ShipOotGraphSourceV1 {
    uint32_t size;
    const char* path; /* virtual path for includes and diagnostics */
    const char* text;
    uint32_t text_bytes; /* excludes NUL */
} ShipOotGraphSourceV1;

/* Samplers are fixed for the whole pass, as in the Policroma V3 bridge: s0 is
 * linear/clamp and s1 is linear/wrap. A shader may declare only s0 and s1, and
 * no comparison sampler. sampler_flags is reserved and must be 0; any other
 * value is INVALID_ARGUMENT. */
#define LINKSPAN_OOT_GRAPH_SAMPLER_LINEAR_CLAMP 0u
#define LINKSPAN_OOT_GRAPH_SAMPLER_LINEAR_WRAP 1u

typedef struct ShipOotGraphInputV1 {
    uint32_t size;
    uint32_t kind;
    uint32_t pass_index, output_index; /* previous pass or history */
    const char* name;                  /* texture/snapshot key, or LINKSPAN_OOT_GRAPH_SHADOW_* */
    uint32_t sampler_flags;            /* reserved, must be 0 */
} ShipOotGraphInputV1;

typedef struct ShipOotGraphTextureV1 {
    uint32_t size;
    const char* name;
    const void* encoded_bytes; /* PNG bytes copied by host */
    uint32_t byte_count;
    uint32_t flip_y;
} ShipOotGraphTextureV1;

/* Snapshot bytes copied into the constant buffer at slot (b5..b7 or
 * b11..b13). A missing snapshot binds zero bytes padded to byte_count.
 * Snapshot schema_version and byte_count must match; byte_count is a multiple
 * of 16 and at most 65536; for b5..b7 it must equal the slot's vector count
 * times 16. */
typedef struct ShipOotGraphBindingV1 {
    uint32_t size;
    const char* snapshot_name;
    uint32_t schema_version, slot, byte_count;
} ShipOotGraphBindingV1;

typedef struct ShipOotGraphPassV1 {
    uint32_t size;
    const char* name;
    const char* fragment_source; /* path in sources */
    const char* vertex_source;   /* optional; NULL selects fullscreen vertex */
    const char* entry_point;     /* UTF-8 shader entry */
    uint32_t language, shader_model;
    uint32_t divisor, width, height; /* divisor 1/2/4, or fixed width and height */
    uint32_t output_count, output_format, persistent, fog_after;
    const ShipOotGraphInputV1* inputs;
    uint32_t input_count;
    const ShipOotGraphBindingV1* bindings;
    uint32_t binding_count;
} ShipOotGraphPassV1;

typedef struct ShipOotWorldGraphV1 {
    uint32_t size;
    const char* name;
    const ShipOotGraphSourceV1* sources;
    uint32_t source_count;
    const ShipOotGraphTextureV1* textures;
    uint32_t texture_count;
    const ShipOotGraphPassV1* passes;
    uint32_t pass_count;
} ShipOotWorldGraphV1;

typedef struct ShipOotWorldGraphsV1 {
    uint32_t size;
    ShipNativeStatus (SHIP_NATIVE_CALL* acquire)(const ShipNativeRuntime* runtime, uint64_t* owner_handle);
    ShipNativeStatus (SHIP_NATIVE_CALL* release)(uint64_t owner_handle);
    /* Exclusive graph. Validate and copy transactionally before replacing the
     * owner's graph; return LIMIT on conflict. Error is UTF-8 and NUL-terminated
     * when capacity > 0. On failure the previous graph remains active. A graph
     * that needs a feature missing from features is rejected. */
    ShipNativeStatus (SHIP_NATIVE_CALL* activate)(uint64_t owner_handle, const ShipOotWorldGraphV1* graph,
                                                   char* error, uint32_t error_capacity);
    ShipNativeStatus (SHIP_NATIVE_CALL* deactivate)(uint64_t owner_handle);
    /* Up to four finite float values copied for the next frame, absent = 0. */
    ShipNativeStatus (SHIP_NATIVE_CALL* set_parameters)(uint64_t owner_handle, const float* values, uint32_t count);
    /* Limits and LINKSPAN_OOT_GRAPH_FEATURE_* of this host and backend. They
     * never exceed the LINKSPAN_OOT_GRAPH_MAX_* macros. */
    uint32_t max_passes, max_inputs, max_outputs, max_textures;
    uint32_t max_bindings, features;
} ShipOotWorldGraphsV1;

/* Diagnostic box, separate from Fog V2: its grid cannot express modes 2/3.
 * Submission window: from the start of the frame's world draw until fog
 * consumption, which follows the last oot.graphics.world_draw dispatch; outside
 * it submit returns UNSUPPORTED. A second box in the same frame returns LIMIT.
 * Arbitration happens at consumption, independent of submission order: a grid
 * submitted through linkspan.oot.fog V1/V2 in the frame always wins, and the
 * box is drawn only when no grid was submitted. OK means the box was copied. */
#define LINKSPAN_OOT_FOG_BOX_WORLD 1u
#define LINKSPAN_OOT_FOG_BOX_DEPTH_DEBUG 2u
#define LINKSPAN_OOT_FOG_BOX_UNOCCLUDED_DEBUG 3u
typedef struct ShipOotFogBoxV1 {
    uint32_t size;
    float minimum[3], maximum[3];
    float color[3];
    float extinction, height_falloff, edge_feather;
    uint32_t mode;
} ShipOotFogBoxV1;

typedef struct ShipOotFogBoxServiceV1 {
    uint32_t size;
    ShipNativeStatus (SHIP_NATIVE_CALL* submit)(void* play_state, const ShipOotFogBoxV1* box);
} ShipOotFogBoxServiceV1;

#endif
