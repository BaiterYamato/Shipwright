#ifndef LINKSPAN_OOT_GRAPHICS_HOOKS_H
#define LINKSPAN_OOT_GRAPHICS_HOOKS_H

#include <shiplua/native/ship_native_abi.h>

/* HOST-SLIM-002 A1: contract only. Each point is registered through ABI 1.2
 * register_hook with its own version below and at least the payload size of
 * that version. Callbacks run synchronously on the game thread. Pointer fields
 * are borrowed until the callback returns. The only exception is the display
 * list of a fragment, retained through ShipOotDisplayListRefV1 under the rule
 * in that struct. Layout sizes for x64 are fixed by tests/GraphicsContract*.
 * SDK v1 (D3): the three points below are EXPERIMENTAL, because their payloads
 * carry play_state/actor/player pointers (levels: oot_api_levels.h). */
#define LINKSPAN_OOT_HOOK_EFFECT "oot.graphics.effect"
#define LINKSPAN_OOT_HOOK_EFFECT_VERSION 1u
#define LINKSPAN_OOT_HOOK_LIMB_TRANSFORM "oot.player.limb_transform"
#define LINKSPAN_OOT_HOOK_LIMB_TRANSFORM_VERSION 1u
#define LINKSPAN_OOT_HOOK_WORLD_DRAW "oot.graphics.world_draw"
#define LINKSPAN_OOT_HOOK_WORLD_DRAW_VERSION 1u

/* Priority bands for per-tick graphics work registered as OBSERVE, phase
 * SHIP_NATIVE_HOOK_AFTER, on oot.play.update (higher runs first; ties keep
 * registration order). Within one gameplay tick: wind publishes, consumers
 * (debris, leaves, cloth) read wind and emit water touches, water integrates
 * those touches and publishes, then surface effects (decals, wetness). */
#define LINKSPAN_OOT_TICK_PRIORITY_WIND 3000
#define LINKSPAN_OOT_TICK_PRIORITY_CONSUMERS 2000
#define LINKSPAN_OOT_TICK_PRIORITY_WATER 1000
#define LINKSPAN_OOT_TICK_PRIORITY_SURFACE 0

#define LINKSPAN_OOT_EFFECT_FRAGMENT 1u
#define LINKSPAN_OOT_EFFECT_BUSH_CUT 2u
#define LINKSPAN_OOT_EFFECT_TREE_LEAF 3u
#define LINKSPAN_OOT_EFFECT_EXPLOSION 4u
#define LINKSPAN_OOT_EFFECT_SWORD_SWEEP 5u
#define LINKSPAN_OOT_EFFECT_RIPPLE 6u
#define LINKSPAN_OOT_EFFECT_SPLASH 7u

/* Retention of a game display list beyond the callback. display_list belongs to
 * object_id; object_slot and object_segment are that object's slot and status
 * segment at the event (the segment may be NULL in this port, where the list is
 * a static __OTR__ path), during scene_epoch. A consumer may keep this copy and
 * draw display_list in a later frame only from oot.graphics.world_draw, and
 * only after linkspan.oot.environment display_list_resident returned
 * resident=1 for it in the same frame (same epoch, object still loaded in the
 * same slot with the same segment). Otherwise the copy is stale and must be
 * dropped. object_slot is -1 when the object is not loaded; such a list cannot
 * be retained. */
typedef struct ShipOotDisplayListRefV1 {
    uint32_t size;
    int16_t object_id;
    int16_t object_slot;
    uint64_t scene_epoch;
    const void* object_segment;
    const void* display_list;
} ShipOotDisplayListRefV1;

typedef struct ShipOotFragmentEventV1 {
    float position[3], velocity[3], acceleration[3];
    int16_t gravity, flags, arg6, arg7, arg8, scale, arg10, arg11;
    int32_t life;
    int16_t color_index, object_id;
    uint32_t reserved;
    ShipOotDisplayListRefV1 display_list; /* see retention rule above */
} ShipOotFragmentEventV1;

typedef struct ShipOotBushCutEventV1 {
    float position[3];
    float scale[3];
} ShipOotBushCutEventV1;

typedef struct ShipOotTreeLeafEventV1 {
    float position[3];
    int16_t yaw;       /* binary angle: 0x8000 = 180 degrees */
    int16_t leaf_type; /* actor params, including its color */
} ShipOotTreeLeafEventV1;

typedef struct ShipOotExplosionEventV1 {
    float position[3];
    float velocity[3], acceleration[3];
    int16_t scale, scale_step;
    uint32_t layered;
} ShipOotExplosionEventV1;

typedef struct ShipOotSwordSweepEventV1 {
    float from[3], to[3];
    int32_t weapon_action; /* host action id, for filtering only */
} ShipOotSwordSweepEventV1;

typedef struct ShipOotWaterEventV1 {
    float position[3];
    int16_t radius, radius_max, life; /* ripple; zero for splash */
    int16_t splash_type, scale;       /* splash; zero for ripple */
    uint8_t primary_rgba[4], environment_rgba[4];
    uint8_t has_primary, has_environment;
    uint8_t reserved[2];
} ShipOotWaterEventV1;

/* OBSERVE or TRANSFORM. A TRANSFORM that sees consumed=1 must leave it set and
 * must not consume again. The host commits consumed=1 only after a TRANSFORM
 * returns OK, and skips vanilla only for consumable kinds. REPLACE is not
 * supported for this point; see graphics-contract.md for ordering and RNG. */
typedef struct ShipOotEffectHookV1 {
    uint32_t size;
    uint32_t kind;
    void* play_state;
    void* actor; /* source when available; otherwise NULL */
    /* TRANSFORM may only change consumed. The matching member is read-only. */
    uint32_t consumed;
    uint32_t reserved;
    union {
        ShipOotFragmentEventV1 fragment;
        ShipOotBushCutEventV1 bush_cut;
        ShipOotTreeLeafEventV1 tree_leaf;
        ShipOotExplosionEventV1 explosion;
        ShipOotSwordSweepEventV1 sword_sweep;
        ShipOotWaterEventV1 water;
    } event;
} ShipOotEffectHookV1;

/* Draw path of the player skeleton. Version 1 dispatches only GAMEPLAY: the
 * normal gameplay draw (gameplay override and post limb callbacks). Pause,
 * inventory, first person and other skeleton draws are not dispatched; other
 * values are reserved for later versions and must be ignored by consumers. */
#define LINKSPAN_OOT_LIMB_PATH_GAMEPLAY 1u

/* OBSERVE or TRANSFORM before the limb's local translation/rotation is
 * composed with its parent matrix. TRANSFORM may edit only pos and rot.
 * Parent matrix is row-major float[16], read-only, valid for this call. */
typedef struct ShipOotLimbTransformHookV1 {
    uint32_t size;
    uint32_t path; /* LINKSPAN_OOT_LIMB_PATH_* */
    void* play_state;
    void* player;
    int32_t limb;
    float pos[3];
    int16_t rot[3]; /* binary angles, Z/Y/X composition as in the host */
    uint16_t reserved;
    float parent_matrix[16];
} ShipOotLimbTransformHookV1;

#define LINKSPAN_OOT_WORLD_DRAW_OPAQUE 0u
#define LINKSPAN_OOT_WORLD_DRAW_TRANSLUCENT 1u
/* OBSERVE once per layer, after scene, rooms and Actor_DrawAll, inside the
 * world-geometry capture, so the geometry drawn here joins the world pass
 * (shadows, fog occlusion). It runs before fog consumption, composition and
 * HUD. Render V3 functions are valid inside this scope. */
typedef struct ShipOotWorldDrawHookV1 {
    uint32_t size;
    uint32_t layer;
    void* play_state;
    uint64_t scene_epoch;
    uint32_t frame;
    uint32_t reserved;
} ShipOotWorldDrawHookV1;

#endif
