#pragma once

// SDK v1 (SDK-V1-HOSTCLEAN, D5): reads the optional upper-air profile of a fog flow submission. The host keeps no
// scene-specific air, phase, beam or shaft values; every value here comes from the submitting mod. Pure C++ so the
// contract can be tested without the game.

#include <cmath>
#include <cstddef>
#include <cstdint>

#include "../../native-sdk/include/oot_fog.h"

namespace LinkSpan::Fog {

struct AirProfile {
    bool present = false;     // the flow carried a valid profile
    bool solarGeometry = false;
    float halfHeight = 0.0f;  // 0 = upper supports keep their plain thickness
    float anisotropy = 0.0f;
    float beamGain = 1.0f;
    float shaftStrength = 0.0f;
    float shaftHeight = 0.0f;
    float shaftCenter[2] = {};
    float shaftRadius[2] = {};
};

enum class AirProfileRead { Absent, Ok, Invalid };

inline bool AirFinite(float value, float low, float high) {
    return std::isfinite(value) && value >= low && value <= high;
}

// Absent: the flag is clear (out is reset). Invalid: the flag is set but the tail, pointer or values are wrong; the
// caller rejects the submit. Ok: out holds the validated values.
inline AirProfileRead ReadAirProfile(const ShipOotFogFlowV2& flow, uint32_t flags, AirProfile& out) {
    out = AirProfile{};
    if (!(flags & LINKSPAN_OOT_FOG_FLOW_AIR_PROFILE)) return AirProfileRead::Absent;
    constexpr auto offset = offsetof(ShipOotFogFlowV2, air_profile);
    if (flow.size < offset + sizeof(flow.air_profile) || !flow.air_profile) return AirProfileRead::Invalid;
    const auto& air = *flow.air_profile;
    if (air.size < sizeof(ShipOotFogAirProfileV1) || (air.flags & ~LINKSPAN_OOT_FOG_AIR_SOLAR_GEOMETRY) != 0) {
        return AirProfileRead::Invalid;
    }
    if (!AirFinite(air.half_height, 0.0f, LINKSPAN_OOT_FOG_AIR_MAX_HALF_HEIGHT) ||
        !AirFinite(air.sun_anisotropy, 0.0f, LINKSPAN_OOT_FOG_AIR_MAX_ANISOTROPY) ||
        !AirFinite(air.beam_gain, 1.0f, LINKSPAN_OOT_FOG_AIR_MAX_BEAM_GAIN) ||
        !AirFinite(air.shaft_strength, 0.0f, LINKSPAN_OOT_FOG_AIR_MAX_SHAFT_STRENGTH) ||
        !AirFinite(air.shaft_height, -1000000.0f, 1000000.0f) ||
        !AirFinite(air.shaft_center[0], -1000000.0f, 1000000.0f) ||
        !AirFinite(air.shaft_center[1], -1000000.0f, 1000000.0f) ||
        !AirFinite(air.shaft_radius[0], 0.0f, 1000000.0f) || !AirFinite(air.shaft_radius[1], 0.0f, 1000000.0f)) {
        return AirProfileRead::Invalid;
    }
    if (air.shaft_strength > 0.0f && (air.shaft_radius[0] <= 0.0f || air.shaft_radius[1] <= 0.0f)) {
        return AirProfileRead::Invalid;
    }
    out.present = true;
    out.solarGeometry = (air.flags & LINKSPAN_OOT_FOG_AIR_SOLAR_GEOMETRY) != 0;
    out.halfHeight = air.half_height;
    out.anisotropy = air.sun_anisotropy;
    out.beamGain = air.beam_gain;
    out.shaftStrength = air.shaft_strength;
    out.shaftHeight = air.shaft_height;
    out.shaftCenter[0] = air.shaft_center[0];
    out.shaftCenter[1] = air.shaft_center[1];
    out.shaftRadius[0] = air.shaft_radius[0];
    out.shaftRadius[1] = air.shaft_radius[1];
    return AirProfileRead::Ok;
}

// The solar-geometry request holds for the frame it was submitted in and the next one, for the same play state.
inline bool AirSolarRequestActive(const void* requestPlay, uint32_t requestFrame, const void* play, uint32_t frame) {
    return requestPlay && requestPlay == play && frame - requestFrame <= 1u;
}

} // namespace LinkSpan::Fog
