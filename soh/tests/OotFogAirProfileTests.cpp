// SDK v1 (SDK-V1-HOSTCLEAN, D5): the fog V2 air profile. The host takes every upper-air, phase, beam and shaft value
// from the submitting mod and keeps no scene rule; these tests cover the contract without the game.

#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <limits>

#include "soh/native/OotFogAirProfile.h"

namespace {

using LinkSpan::Fog::AirProfile;
using LinkSpan::Fog::AirProfileRead;
using LinkSpan::Fog::AirSolarRequestActive;
using LinkSpan::Fog::ReadAirProfile;

// Payload layout: the tail grows by one pointer after detail; the profile is 11 four-byte fields.
static_assert(sizeof(ShipOotFogAirProfileV1) == 44);
static_assert(offsetof(ShipOotFogAirProfileV1, shaft_radius) == 36);
static_assert(offsetof(ShipOotFogFlowV2, air_profile) == offsetof(ShipOotFogFlowV2, detail) + sizeof(void*));
static_assert(sizeof(ShipOotFogFlowV2) == offsetof(ShipOotFogFlowV2, air_profile) + sizeof(void*));
static_assert(LINKSPAN_OOT_FOG_FLOW_AIR_PROFILE == 4096u);
static_assert((LINKSPAN_OOT_FOG_FLOW_AIR_PROFILE &
               (LINKSPAN_OOT_FOG_FLOW_PARTICLES | LINKSPAN_OOT_FOG_FLOW_BLOCKED_EDGES | LINKSPAN_OOT_FOG_FLOW_VORTICES |
                LINKSPAN_OOT_FOG_FLOW_LIFT | LINKSPAN_OOT_FOG_FLOW_DOMAIN_SHIFT | LINKSPAN_OOT_FOG_FLOW_LOCAL_LIGHTS |
                LINKSPAN_OOT_FOG_FLOW_STACKED_SUPPORTS | LINKSPAN_OOT_FOG_FLOW_ATMOSPHERE |
                LINKSPAN_OOT_FOG_FLOW_VERTICAL_COMPUTE | LINKSPAN_OOT_FOG_FLOW_CPU_FIELD |
                LINKSPAN_OOT_FOG_FLOW_DETAIL_GRID | LINKSPAN_OOT_FOG_FLOW_DETAIL_WIDE)) == 0);

int gFailures = 0;

void Check(bool condition, const char* message) {
    if (!condition) {
        std::cerr << "FAILED: " << message << '\n';
        ++gFailures;
    }
}

// The values FogreMaster (SDK v1 copy) submits by default for its canopy: the numbers the host and the renderer used
// to keep for one scene, now owned by the mod.
ShipOotFogAirProfileV1 ModCanopyProfile() {
    ShipOotFogAirProfileV1 air{};
    air.size = sizeof(air);
    air.flags = LINKSPAN_OOT_FOG_AIR_SOLAR_GEOMETRY;
    air.half_height = 56.0f;
    air.sun_anisotropy = 0.55f;
    air.beam_gain = 1.0f;
    air.shaft_strength = 0.0f;
    air.shaft_height = 285.0f;
    air.shaft_center[0] = 1100.0f;
    air.shaft_center[1] = 405.0f;
    air.shaft_radius[0] = 56.0f;
    air.shaft_radius[1] = 34.0f;
    return air;
}

ShipOotFogFlowV2 FlowWith(const ShipOotFogAirProfileV1* air) {
    ShipOotFogFlowV2 flow{};
    flow.size = sizeof(flow);
    flow.flags = LINKSPAN_OOT_FOG_FLOW_STACKED_SUPPORTS | LINKSPAN_OOT_FOG_FLOW_AIR_PROFILE;
    flow.air_profile = air;
    return flow;
}

AirProfileRead Read(const ShipOotFogFlowV2& flow, AirProfile& out) {
    return ReadAirProfile(flow, flow.flags, out);
}

void TestModProfileIsAccepted() {
    const auto air = ModCanopyProfile();
    auto flow = FlowWith(&air);
    AirProfile out;
    Check(Read(flow, out) == AirProfileRead::Ok, "mod canopy profile rejected");
    Check(out.present && out.solarGeometry, "profile not marked present/solar");
    Check(out.halfHeight == 56.0f && out.anisotropy == 0.55f && out.beamGain == 1.0f && out.shaftStrength == 0.0f,
          "air values changed");
    Check(out.shaftHeight == 285.0f && out.shaftCenter[0] == 1100.0f && out.shaftCenter[1] == 405.0f &&
              out.shaftRadius[0] == 56.0f && out.shaftRadius[1] == 34.0f,
          "shaft values changed");

    // Strongest settings the mod exposes (beam gain 300, shaft 300).
    auto strong = air;
    strong.beam_gain = 3.0f;
    strong.shaft_strength = 3.0f;
    flow = FlowWith(&strong);
    Check(Read(flow, out) == AirProfileRead::Ok && out.beamGain == 3.0f && out.shaftStrength == 3.0f,
          "strongest mod settings rejected");

    // Air profile off in the mod: half height 0, solar request only.
    auto plain = air;
    plain.half_height = 0.0f;
    plain.sun_anisotropy = 0.0f;
    flow = FlowWith(&plain);
    Check(Read(flow, out) == AirProfileRead::Ok && out.halfHeight == 0.0f && out.solarGeometry,
          "plain solar request rejected");
}

void TestAbsentWithoutFlag() {
    const auto air = ModCanopyProfile();
    auto flow = FlowWith(&air);
    flow.flags &= ~LINKSPAN_OOT_FOG_FLOW_AIR_PROFILE;
    AirProfile out;
    out.present = true;
    Check(Read(flow, out) == AirProfileRead::Absent && !out.present && out.halfHeight == 0.0f,
          "profile read without the flag");

    // A pre-v1 caller: the struct ends at detail and the flag is clear. Nothing past its size is read.
    ShipOotFogFlowV2 old{};
    old.size = static_cast<uint32_t>(offsetof(ShipOotFogFlowV2, air_profile));
    old.flags = LINKSPAN_OOT_FOG_FLOW_STACKED_SUPPORTS;
    old.air_profile = reinterpret_cast<const ShipOotFogAirProfileV1*>(static_cast<uintptr_t>(1));
    Check(Read(old, out) == AirProfileRead::Absent && !out.present, "old-size flow not treated as absent");
}

void TestInvalid() {
    AirProfile out;
    const auto good = ModCanopyProfile();

    auto shortFlow = FlowWith(&good);
    shortFlow.size = static_cast<uint32_t>(offsetof(ShipOotFogFlowV2, air_profile));
    Check(Read(shortFlow, out) == AirProfileRead::Invalid, "flag without the tail accepted");

    auto nullFlow = FlowWith(nullptr);
    Check(Read(nullFlow, out) == AirProfileRead::Invalid, "flag with null profile accepted");

    struct Case {
        const char* name;
        void (*mutate)(ShipOotFogAirProfileV1&);
    };
    const Case cases[] = {
        { "short profile size", [](ShipOotFogAirProfileV1& a) { a.size = sizeof(a) - 4; } },
        { "unknown profile flag", [](ShipOotFogAirProfileV1& a) { a.flags |= 2u; } },
        { "negative half height", [](ShipOotFogAirProfileV1& a) { a.half_height = -1.0f; } },
        { "half height over max",
          [](ShipOotFogAirProfileV1& a) { a.half_height = LINKSPAN_OOT_FOG_AIR_MAX_HALF_HEIGHT + 1.0f; } },
        { "anisotropy over max", [](ShipOotFogAirProfileV1& a) { a.sun_anisotropy = 1.0f; } },
        { "beam gain under 1", [](ShipOotFogAirProfileV1& a) { a.beam_gain = 0.5f; } },
        { "beam gain over max", [](ShipOotFogAirProfileV1& a) { a.beam_gain = 3.5f; } },
        { "shaft over max", [](ShipOotFogAirProfileV1& a) { a.shaft_strength = 3.5f; } },
        { "NaN half height",
          [](ShipOotFogAirProfileV1& a) { a.half_height = std::numeric_limits<float>::quiet_NaN(); } },
        { "infinite shaft height",
          [](ShipOotFogAirProfileV1& a) { a.shaft_height = std::numeric_limits<float>::infinity(); } },
        { "negative radius", [](ShipOotFogAirProfileV1& a) { a.shaft_radius[1] = -1.0f; } },
        { "shaft without radius",
          [](ShipOotFogAirProfileV1& a) {
              a.shaft_strength = 1.0f;
              a.shaft_radius[0] = 0.0f;
          } },
    };
    for (const auto& c : cases) {
        auto air = good;
        c.mutate(air);
        auto flow = FlowWith(&air);
        out.present = true;
        if (Read(flow, out) != AirProfileRead::Invalid || out.present) {
            std::cerr << "FAILED: accepted " << c.name << '\n';
            ++gFailures;
        }
    }

    // No shaft: a zero radius is fine.
    auto noShaft = good;
    noShaft.shaft_radius[0] = noShaft.shaft_radius[1] = 0.0f;
    auto flow = FlowWith(&noShaft);
    Check(Read(flow, out) == AirProfileRead::Ok, "zero radius without shaft rejected");
}

void TestSolarRequestWindow() {
    int playA = 0, playB = 0;
    Check(AirSolarRequestActive(&playA, 100, &playA, 100), "same frame not active");
    Check(AirSolarRequestActive(&playA, 100, &playA, 101), "next frame not active");
    Check(!AirSolarRequestActive(&playA, 100, &playA, 102), "request outlived two frames");
    Check(!AirSolarRequestActive(&playA, 100, &playA, 99), "request active before it was made");
    Check(!AirSolarRequestActive(&playA, 100, &playB, 100), "request crossed play states");
    Check(!AirSolarRequestActive(nullptr, 0, &playA, 0), "empty request active");
    Check(AirSolarRequestActive(&playA, 0xFFFFFFFFu, &playA, 0u), "frame counter wrap");
}

} // namespace

int main() {
    TestModProfileIsAccepted();
    TestAbsentWithoutFlag();
    TestInvalid();
    TestSolarRequestWindow();
    if (gFailures != 0) {
        std::cerr << gFailures << " failure(s)\n";
        return 1;
    }
    std::cout << "oot_fog_air_profile_tests: OK\n";
    return 0;
}
