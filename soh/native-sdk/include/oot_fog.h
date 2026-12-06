#ifndef LINKSPAN_OOT_FOG_H
#define LINKSPAN_OOT_FOG_H

#include "shiplua/native/ship_native_abi.h"

#define LINKSPAN_OOT_FOG_SERVICE "linkspan.oot.fog"
#define LINKSPAN_OOT_FOG_VERSION 1u
#define LINKSPAN_OOT_FOG_VERSION_2 2u
#define LINKSPAN_OOT_FOG_MAX_SIDE 32u
/* RFC 0034 amendment: the nested detail grid may be finer than the main grid (fine solvers in the mod). */
#define LINKSPAN_OOT_FOG_DETAIL_MAX_SIDE 128u
#define LINKSPAN_OOT_FOG_FLOW_PARTICLES 1u
#define LINKSPAN_OOT_FOG_FLOW_BLOCKED_EDGES 2u
#define LINKSPAN_OOT_FOG_FLOW_VORTICES 4u
#define LINKSPAN_OOT_FOG_FLOW_LIFT 8u
/* A provider can translate the XZ bounds within the same generation. The host seeds the new
   grid from the submitted snapshot and keeps particles inside the shared area. */
#define LINKSPAN_OOT_FOG_FLOW_DOMAIN_SHIFT 16u
/* Sample the current play state's emissive point lights when rendering the volume. */
#define LINKSPAN_OOT_FOG_FLOW_LOCAL_LIGHTS 32u
#define LINKSPAN_OOT_FOG_FLOW_STACKED_SUPPORTS 64u
/* Blend distant fog with the current scene's atmospheric fog color. */
#define LINKSPAN_OOT_FOG_FLOW_ATMOSPHERE 128u
#define LINKSPAN_OOT_FOG_FLOW_VERTICAL_COMPUTE 256u
/* Render the submitted CPU field with the V2 volume and optional GPU particles. */
#define LINKSPAN_OOT_FOG_FLOW_CPU_FIELD 512u
/* RFC 0034 (draft): the flow carries a finer density/velocity grid nested inside the main one. */
#define LINKSPAN_OOT_FOG_FLOW_DETAIL_GRID 1024u
/* RFC 0034 amendment: the host accepts detail grids up to LINKSPAN_OOT_FOG_DETAIL_MAX_SIDE per side.
   Without it, keep detail width/depth <= LINKSPAN_OOT_FOG_MAX_SIDE. */
#define LINKSPAN_OOT_FOG_FLOW_DETAIL_WIDE 2048u
/* SDK v1 (SDK-V1-HOSTCLEAN, D5): the flow carries ShipOotFogAirProfileV1 in air_profile. The host keeps no
   scene-specific air or shaft values; the mod that submits upper_cells chooses all of them. */
#define LINKSPAN_OOT_FOG_FLOW_AIR_PROFILE 4096u
#define LINKSPAN_OOT_FOG_MAX_RAISED_FRACTION 0.70f
#define LINKSPAN_OOT_FOG_VORTEX_REST_DENSITY 0.60f
#define LINKSPAN_OOT_FOG_EDGE_NEGATIVE_X 1u
#define LINKSPAN_OOT_FOG_EDGE_POSITIVE_X 2u
#define LINKSPAN_OOT_FOG_EDGE_NEGATIVE_Z 4u
#define LINKSPAN_OOT_FOG_EDGE_POSITIVE_Z 8u

typedef struct ShipOotFogCellV1 {
    float floor_y;
    float density;
} ShipOotFogCellV1;

typedef struct ShipOotFogGridV1 {
    uint32_t size;
    uint32_t width, depth;
    float x_min, x_max, z_min, z_max;
    float layer_height, falloff, extinction, edge_feather;
    float color[3];
    const ShipOotFogCellV1* cells; /* row-major [z][x], normalized density in [0,1] */
} ShipOotFogGridV1;

typedef struct ShipOotFogV1 {
    uint32_t size;
    /* Game thread, inside the world draw hook. First valid submission per
       frame wins. The host copies the cells and consumes them before the HUD.
       UNSUPPORTED means the caller can use its geometry fallback. */
    ShipNativeStatus (SHIP_NATIVE_CALL* submit)(void* play_state, const ShipOotFogGridV1* grid);
} ShipOotFogV1;

typedef struct ShipOotFogImpulseV2 {
    float density_scale;
    float velocity_x, velocity_z;
    float min_x, max_x, min_z, max_z;
} ShipOotFogImpulseV2;

typedef struct ShipOotFogFlowCellV2 {
    float velocity_x, velocity_z; /* final CPU state used to seed a discontinuity */
    uint32_t open;
    ShipOotFogImpulseV2 before_step;
    ShipOotFogImpulseV2 after_step;
} ShipOotFogFlowCellV2;

typedef struct ShipOotFogVerticalCell {
    float raised_density;
    float vertical_speed;
    float before_step_lift;
} ShipOotFogVerticalCell;

typedef struct ShipOotFogDetailCellV1 {
    float density;                /* same unit as ShipOotFogCellV1.density */
    float velocity_x, velocity_z; /* u/s, drives the flow map */
} ShipOotFogDetailCellV1;

/* RFC 0034 (draft). Density and velocity only: floor, thickness and color still come from the main grid.
   The bounds must lie inside the main grid, and at least one main cell must have density > 0
   (the floor comes from the main grid; otherwise the submit is rejected). Requires LINKSPAN_OOT_FOG_FLOW_CPU_FIELD. */
typedef struct ShipOotFogDetailV1 {
    uint32_t size;
    uint32_t width, depth; /* 2..LINKSPAN_OOT_FOG_DETAIL_MAX_SIDE */
    float x_min, x_max, z_min, z_max;
    float blend; /* u: band inside the bounds that fades to the main grid */
    const ShipOotFogDetailCellV1* cells; /* row-major [z][x] */
} ShipOotFogDetailV1;

/* Ask the host to capture solar occluders for this play state even without the normal sky (shader packs with
   lights_fog). The request holds for the frame it is submitted in and the next one. */
#define LINKSPAN_OOT_FOG_AIR_SOLAR_GEOMETRY 1u
#define LINKSPAN_OOT_FOG_AIR_MAX_HALF_HEIGHT 512.0f
#define LINKSPAN_OOT_FOG_AIR_MAX_ANISOTROPY 0.95f
#define LINKSPAN_OOT_FOG_AIR_MAX_BEAM_GAIN 3.0f
#define LINKSPAN_OOT_FOG_AIR_MAX_SHAFT_STRENGTH 3.0f

/* SDK v1 (SDK-V1-HOSTCLEAN). Upper-air lighting for the stacked supports of the same flow. Read only with
   LINKSPAN_OOT_FOG_FLOW_AIR_PROFILE. Without upper_cells only flags is used. Out-of-range values reject the submit. */
typedef struct ShipOotFogAirProfileV1 {
    uint32_t size;
    uint32_t flags;         /* LINKSPAN_OOT_FOG_AIR_* */
    float half_height;      /* 0 = upper supports keep their plain thickness; else (0, MAX_HALF_HEIGHT] u */
    float sun_anisotropy;   /* forward-scattering g in the air band, [0, MAX_ANISOTROPY]; 0 = isotropic */
    float beam_gain;        /* sunlight gain in the air band, [1, MAX_BEAM_GAIN] */
    float shaft_strength;   /* [0, MAX_SHAFT_STRENGTH]; 0 = no light shaft */
    float shaft_height;     /* world Y of the canopy opening the shaft passes through */
    float shaft_center[2];  /* world X, Z of the opening */
    float shaft_radius[2];  /* X, Z radii in u; > 0 when shaft_strength > 0 */
} ShipOotFogAirProfileV1;

typedef struct ShipOotFogFlowV2 {
    uint32_t size;
    uint32_t generation; /* change on reset or when switching simulation modes */
    uint32_t tick;       /* one increment per simulated tick, identical on redraw */
    float step_seconds;
    const ShipOotFogFlowCellV2* cells; /* same dimensions and order as the grid */
    uint32_t flags; /* optional tail; zero selects the simulation without particle detail */
    /* Optional row-major masks. One bit per neighbor, with matching bits on both sides of an edge. */
    const uint8_t* blocked_edges;
    /* Optional row-major fraction of the column density carried in the raised band.
       Read only with LINKSPAN_OOT_FOG_FLOW_LIFT. Zero is entirely ground fog. */
    const float* raised_fraction;
    /* Optional upper support per column, in the same order as the base grid.
       Zero density means the column has only its base support. */
    const ShipOotFogCellV1* upper_cells;
    /* Optional raised fractions for upper_cells. Read when both features are enabled. */
    const float* upper_raised_fraction;
    /* Final base-band seed state and one tick of vertical forcing, in grid order.
       The CPU fractions remain available to hosts without vertical compute. */
    const ShipOotFogVerticalCell* vertical_cells;
    /* Read only with LINKSPAN_OOT_FOG_FLOW_DETAIL_GRID. */
    const ShipOotFogDetailV1* detail;
    /* SDK v1: read only with LINKSPAN_OOT_FOG_FLOW_AIR_PROFILE (feature bit of the same name). */
    const ShipOotFogAirProfileV1* air_profile;
} ShipOotFogFlowV2;

typedef struct ShipOotFogV2 {
    uint32_t size;
    /* The grid is the final CPU snapshot. With consecutive ticks the host can
       advance its GPU state using the two impulse batches. All inputs are copied. */
    ShipNativeStatus (SHIP_NATIVE_CALL* submit_flow)(void* play_state, const ShipOotFogGridV1* grid,
                                                    const ShipOotFogFlowV2* flow);
    uint32_t features; /* optional capability bits for extended flow submissions */
} ShipOotFogV2;

#endif
