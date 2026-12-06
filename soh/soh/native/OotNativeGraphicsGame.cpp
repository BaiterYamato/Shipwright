// HOST-SLIM-002 A2: lado do jogo do contrato gráfico V1. Despacha oot.graphics.effect, oot.player.limb_transform
// e oot.graphics.world_draw a partir do código C do jogo, e liga environment/display_list_resident ao PlayState.
// Sem hook registrado, cada entrada devolve "não consumido" sem copiar nada: o jogo segue o caminho original.
#include "OotNativeGraphics.h"
#include "OotNativeHooks.h"
#include "OotNativePlayerAction.h"
#include "OotNativeView.h"

#include <atomic>
#include <cmath>
#include <cstring>
#include <vector>

#include <ship/Context.h>
#include <ship/resource/ResourceManager.h>
#include <ship/resource/archive/ArchiveManager.h>
#if defined(_WIN32) && defined(ENABLE_DX11)
#include <fast/surface_materials.h>
#endif

#include "z64.h"
#include "macros.h"

extern "C" {
#include "functions.h"
#include "variables.h"
#include "../../src/code/linkspan_graphics.h"
extern PlayState* gPlayState;
}

namespace ShipLuaHost {
// OotNativeInputPad.cpp: chamado no começo de cada quadro do padmgr, depois do boot.
void SetOotFrameListener(void (*listener)());
} // namespace ShipLuaHost

namespace {

using namespace ShipLuaHost;

ShipLua::NativeHookRegistry* Hooked(uint64_t point) {
    auto* registry = GetOotHookRegistry();
    return registry && point && registry->HasHooks(point) ? registry : nullptr;
}

void Copy3(float* out, const Vec3f* in) {
    if (!in)
        return;
    out[0] = in->x;
    out[1] = in->y;
    out[2] = in->z;
}

float Linear(u8 value) {
    return std::pow(value / 255.0f, 2.2f);
}

ShipNativeStatus ReadEnvironment(void* opaque, ShipOotEnvironmentFrameV1* out) {
    auto* play = static_cast<PlayState*>(opaque);
    if (!play || play != gPlayState || gSaveContext.gameMode != GAMEMODE_NORMAL)
        return SHIP_NATIVE_UNSUPPORTED;
    out->frame = play->gameplayFrames;
    out->scene_epoch = OotSceneEpoch();
    out->paused = play->pauseCtx.state != 0 || play->pauseCtx.debugState != 0 ? 1u : 0u;
    out->delta_seconds = out->paused ? 0.0f : 1.0f / 20.0f;
    out->scene_id = play->sceneNum;
    out->room_id = play->roomCtx.curRoom.num;
    if (Player* player = GET_PLAYER(play))
        Copy3(out->player_position, &player->actor.world.pos);
    Copy3(out->camera_position, &play->view.eye);
    out->wind_direction[0] = play->envCtx.windDirection.x;
    out->wind_direction[1] = play->envCtx.windDirection.y;
    out->wind_direction[2] = play->envCtx.windDirection.z;
    out->wind_speed = play->envCtx.windSpeed;
    // Chuva: contador atual de gotas (unk_EE[1]) sobre o máximo do modo; neve (unk_EE[2]) zera.
    const float fullRain = gWeatherMode == 4 ? 20.0f : 30.0f;
    out->rain = play->envCtx.unk_EE[2] ? 0.0f : std::fmin(1.0f, play->envCtx.unk_EE[1] / fullRain);
    for (int i = 0; i < 3; ++i)
        out->ambient_rgb[i] = Linear(play->lightCtx.ambientColor[i]);
    const Vec3f& sun = play->envCtx.sunPos;
    const float length = std::sqrt(sun.x * sun.x + sun.y * sun.y + sun.z * sun.z);
    if (length > 0.0f && std::isfinite(length)) {
        out->sun_direction[0] = sun.x / length;
        out->sun_direction[1] = sun.y / length;
        out->sun_direction[2] = sun.z / length;
    }
    out->day_fraction = gSaveContext.dayTime / 65536.0f;
    return SHIP_NATIVE_OK;
}

bool DisplayListResident(void* opaque, const ShipOotDisplayListRefV1& ref) {
    auto* play = static_cast<PlayState*>(opaque);
    if (!play || play != gPlayState)
        return false;
    const s32 slot = Object_GetIndex(&play->objectCtx, ref.object_id);
    return slot >= 0 && slot == ref.object_slot && Object_IsLoaded(&play->objectCtx, slot) &&
           play->objectCtx.status[slot].segment == ref.object_segment;
}

#if defined(_WIN32) && defined(ENABLE_DX11)
// linkspan.oot.materials → caminho LabPBR genérico da LUS. Lê a cópia imutável do registro: o replay pode rodar fora
// da thread do jogo. Sem material registrado, o z_play.c não emite marcador e nada disto roda.
static_assert(Fast::SurfaceMaterialClampU == LINKSPAN_OOT_MATERIAL_CLAMP_U &&
                  Fast::SurfaceMaterialClampV == LINKSPAN_OOT_MATERIAL_CLAMP_V &&
                  Fast::SurfaceMaterialCutout == LINKSPAN_OOT_MATERIAL_ALPHA_CUTOUT,
              "flags de material da LUS e do contrato");

const OotSurfaceMaterial* SnapshotMaterial(const std::vector<OotSurfaceMaterialEntry>& entries, uint64_t id) {
    for (const auto& entry : entries)
        if (entry.id == id)
            return &entry.material;
    return nullptr;
}

std::atomic<int32_t> gSurfaceMaterialScene{ -1 };

Fast::SurfaceMaterialId ResolveSurfaceMaterial(const Fast::SurfaceMaterialQuery& query) {
    const auto entries = OotSurfaceMaterialsSnapshot();
    const int32_t scene = gSurfaceMaterialScene.load(std::memory_order_relaxed);
    if (!entries || entries->empty() || scene < 0)
        return 0;
    for (const auto& entry : *entries) {
        const auto& material = entry.material;
        if (material.texture == query.texture &&
            (material.scene == LINKSPAN_OOT_MATERIAL_ANY_SCENE || material.scene == scene) &&
            (!material.width || material.width == query.width) &&
            (!material.height || material.height == query.height) &&
            (query.flags & material.flagsMask) == material.flagsValue)
            return entry.id;
    }
    return 0;
}

// PNG do mapa no VFS montado pelo pacote do mod dono; nunca uma pasta ao lado do executável.
bool LoadSurfaceMaterialMap(Fast::SurfaceMaterialId id, bool specular, std::vector<uint8_t>& png) {
    const auto entries = OotSurfaceMaterialsSnapshot();
    const auto* material = entries ? SnapshotMaterial(*entries, id) : nullptr;
    const std::string& path = material ? (specular ? material->specularMap : material->normalMap) : std::string();
    auto* context = Ship::Context::GetRawInstance();
    if (path.empty() || !context || !context->GetResourceManager())
        return false;
    const auto file = context->GetResourceManager()->GetArchiveManager()->LoadFile(path);
    if (!file || !file->IsLoaded || !file->Buffer || file->BufferOffset > file->Buffer->size())
        return false;
    png.assign(file->Buffer->begin() + static_cast<std::ptrdiff_t>(file->BufferOffset), file->Buffer->end());
    return true;
}
#endif

void OnFrame() {
    // Todos os providers iniciam no boot, antes do primeiro quadro: daqui em diante acquire devolve UNSUPPORTED.
    CloseOotGraphicsAcquireWindow();
    SetOotFrameListener(nullptr);
}

struct Install {
    Install() {
        OotGraphicsGameBridge bridge;
        bridge.readEnvironment = ReadEnvironment;
        bridge.displayListResident = DisplayListResident;
        SetOotGraphicsGameBridge(bridge);
        SetOotFrameListener(OnFrame);
#if defined(_WIN32) && defined(ENABLE_DX11)
        Fast::SurfaceMaterialProvider provider;
        provider.resolve = ResolveSurfaceMaterial;
        provider.loadMap = LoadSurfaceMaterialMap;
        Fast::SetSurfaceMaterialProvider(provider);
#endif
    }
} gInstall;

// TRANSFORM só pode mudar consumed; o resto da cópia é descartado.
bool DispatchEffect(PlayState* play, Actor* actor, uint32_t kind, ShipOotEffectHookV1& payload) {
    auto* registry = Hooked(GetOotHookPoints().graphicsEffect);
    if (!registry)
        return false;
    payload.size = sizeof(payload);
    payload.kind = kind;
    payload.play_state = play;
    payload.actor = actor;
    payload.consumed = 0;
    registry->Dispatch(GetOotHookPoints().graphicsEffect, &payload, sizeof(payload), nullptr, nullptr);
    const bool consumable = kind == LINKSPAN_OOT_EFFECT_FRAGMENT || kind == LINKSPAN_OOT_EFFECT_BUSH_CUT ||
                            kind == LINKSPAN_OOT_EFFECT_TREE_LEAF || kind == LINKSPAN_OOT_EFFECT_RIPPLE ||
                            kind == LINKSPAN_OOT_EFFECT_SPLASH;
    return consumable && payload.consumed != 0;
}

void Rgba(uint8_t* out, const Color_RGBA8* in) {
    if (!in)
        return;
    out[0] = in->r;
    out[1] = in->g;
    out[2] = in->b;
    out[3] = in->a;
}

} // namespace

extern "C" s32 LinkSpan_EffectFragment(PlayState* play, Vec3f* pos, Vec3f* velocity, Vec3f* accel, s16 gravity,
                                       s16 flags, s16 arg6, s16 arg7, s16 arg8, s16 scale, s16 arg10, s16 arg11,
                                       s32 life, s16 colorIdx, s16 objectId, Gfx* dList) {
    if (!Hooked(GetOotHookPoints().graphicsEffect) || !play)
        return 0;
    ShipOotEffectHookV1 payload{};
    auto& event = payload.event.fragment;
    Copy3(event.position, pos);
    Copy3(event.velocity, velocity);
    Copy3(event.acceleration, accel);
    event.gravity = gravity;
    event.flags = flags;
    event.arg6 = arg6;
    event.arg7 = arg7;
    event.arg8 = arg8;
    event.scale = scale;
    event.arg10 = arg10;
    event.arg11 = arg11;
    event.life = life;
    event.color_index = colorIdx;
    event.object_id = objectId;
    auto& ref = event.display_list;
    ref.size = sizeof(ref);
    ref.object_id = objectId;
    // D1 do contrato: slot pelo Object_GetIndex e segmento do status; no SoH a DL é um caminho __OTR__ estático.
    const s32 slot = Object_GetIndex(&play->objectCtx, objectId);
    const bool loaded = slot >= 0 && Object_IsLoaded(&play->objectCtx, slot);
    ref.object_slot = loaded ? static_cast<int16_t>(slot) : -1;
    ref.object_segment = loaded ? play->objectCtx.status[slot].segment : nullptr;
    ref.scene_epoch = OotSceneEpoch();
    ref.display_list = dList;
    return DispatchEffect(play, nullptr, LINKSPAN_OOT_EFFECT_FRAGMENT, payload) ? 1 : 0;
}

extern "C" s32 LinkSpan_EffectBushCut(PlayState* play, Actor* actor, Vec3f* pos, Vec3f* scale) {
    if (!Hooked(GetOotHookPoints().graphicsEffect) || !play)
        return 0;
    ShipOotEffectHookV1 payload{};
    Copy3(payload.event.bush_cut.position, pos);
    Copy3(payload.event.bush_cut.scale, scale);
    return DispatchEffect(play, actor, LINKSPAN_OOT_EFFECT_BUSH_CUT, payload) ? 1 : 0;
}

extern "C" s32 LinkSpan_EffectTreeLeaf(PlayState* play, Actor* actor, Vec3f* pos, s16 yaw, s16 leafType) {
    if (!Hooked(GetOotHookPoints().graphicsEffect) || !play)
        return 0;
    ShipOotEffectHookV1 payload{};
    Copy3(payload.event.tree_leaf.position, pos);
    payload.event.tree_leaf.yaw = yaw;
    payload.event.tree_leaf.leaf_type = leafType;
    return DispatchEffect(play, actor, LINKSPAN_OOT_EFFECT_TREE_LEAF, payload) ? 1 : 0;
}

extern "C" void LinkSpan_EffectExplosion(PlayState* play, Vec3f* pos, Vec3f* velocity, Vec3f* accel, s16 scale,
                                         s16 scaleStep, u32 layered) {
    if (!Hooked(GetOotHookPoints().graphicsEffect) || !play)
        return;
    ShipOotEffectHookV1 payload{};
    auto& event = payload.event.explosion;
    Copy3(event.position, pos);
    Copy3(event.velocity, velocity);
    Copy3(event.acceleration, accel);
    event.scale = scale;
    event.scale_step = scaleStep;
    event.layered = layered;
    DispatchEffect(play, nullptr, LINKSPAN_OOT_EFFECT_EXPLOSION, payload);
}

extern "C" void LinkSpan_EffectSwordSweep(PlayState* play, Actor* actor, Vec3f* from, Vec3f* to, s32 weaponAction) {
    if (!Hooked(GetOotHookPoints().graphicsEffect) || !play)
        return;
    ShipOotEffectHookV1 payload{};
    Copy3(payload.event.sword_sweep.from, from);
    Copy3(payload.event.sword_sweep.to, to);
    payload.event.sword_sweep.weapon_action = weaponAction;
    DispatchEffect(play, actor, LINKSPAN_OOT_EFFECT_SWORD_SWEEP, payload);
}

extern "C" s32 LinkSpan_EffectRipple(PlayState* play, Vec3f* pos, s16 radius, s16 radiusMax, s16 life) {
    if (!Hooked(GetOotHookPoints().graphicsEffect) || !play)
        return 0;
    ShipOotEffectHookV1 payload{};
    auto& event = payload.event.water;
    Copy3(event.position, pos);
    event.radius = radius;
    event.radius_max = radiusMax;
    event.life = life;
    return DispatchEffect(play, nullptr, LINKSPAN_OOT_EFFECT_RIPPLE, payload) ? 1 : 0;
}

extern "C" s32 LinkSpan_EffectSplash(PlayState* play, Vec3f* pos, Color_RGBA8* primColor, Color_RGBA8* envColor,
                                     s16 type, s16 scale) {
    if (!Hooked(GetOotHookPoints().graphicsEffect) || !play)
        return 0;
    ShipOotEffectHookV1 payload{};
    auto& event = payload.event.water;
    Copy3(event.position, pos);
    event.splash_type = type;
    event.scale = scale;
    Rgba(event.primary_rgba, primColor);
    Rgba(event.environment_rgba, envColor);
    event.has_primary = primColor ? 1 : 0;
    event.has_environment = envColor ? 1 : 0;
    return DispatchEffect(play, nullptr, LINKSPAN_OOT_EFFECT_SPLASH, payload) ? 1 : 0;
}

extern "C" void LinkSpan_PlayerLimbTransform(PlayState* play, Player* player, s32 limb, Vec3f* pos, Vec3s* rot) {
    const uint64_t point = GetOotHookPoints().playerLimbTransform;
    auto* registry = Hooked(point);
    if (!registry || !play || !player || !pos || !rot)
        return;
    ShipOotLimbTransformHookV1 payload{};
    payload.size = sizeof(payload);
    payload.path = LINKSPAN_OOT_LIMB_PATH_GAMEPLAY;
    payload.play_state = play;
    payload.player = player;
    payload.limb = limb;
    Copy3(payload.pos, pos);
    payload.rot[0] = rot->x;
    payload.rot[1] = rot->y;
    payload.rot[2] = rot->z;
    // Matriz pai: a do topo da pilha, antes do Matrix_TranslateRotateZYX do limb (SkelAnime_DrawFlexLimbLod).
    MtxF parent;
    Matrix_Get(&parent);
    std::memcpy(payload.parent_matrix, &parent, sizeof(payload.parent_matrix));
    registry->Dispatch(point, &payload, sizeof(payload), nullptr, nullptr);
    if (!std::isfinite(payload.pos[0]) || !std::isfinite(payload.pos[1]) || !std::isfinite(payload.pos[2]))
        return; // pose original
    pos->x = payload.pos[0];
    pos->y = payload.pos[1];
    pos->z = payload.pos[2];
    rot->x = payload.rot[0];
    rot->y = payload.rot[1];
    rot->z = payload.rot[2];
}

extern "C" void LinkSpan_GraphicsWorldDraw(PlayState* play, u32 layer) {
    const uint64_t point = GetOotHookPoints().graphicsWorldDraw;
    auto* registry = Hooked(point);
    if (!registry || !play)
        return;
    ShipOotWorldDrawHookV1 payload{};
    payload.size = sizeof(payload);
    payload.layer = layer;
    payload.play_state = play;
    payload.scene_epoch = OotSceneEpoch();
    payload.frame = play->state.frames;
    // Mesmo escopo de render dos outros pontos de desenho: linkspan.oot.render V3 vale aqui.
    EnterOotRenderScope(play->state.gfxCtx);
    registry->Dispatch(point, &payload, sizeof(payload), nullptr, nullptr);
    LeaveOotRenderScope();
}

// z_play.c: Room_Draw só ganha os marcadores de material quando a cena tem registro. Um registro trocado descarta os
// mapas que a LUS guardou (mod descarregado ou material removido).
extern "C" s32 LinkSpan_SceneHasSurfaceMaterials(s32 sceneNum) {
#if defined(_WIN32) && defined(ENABLE_DX11)
    gSurfaceMaterialScene.store(sceneNum, std::memory_order_relaxed);
#endif
    static uint64_t seenRevision = 0;
    const uint64_t revision = OotSurfaceMaterialsRevision();
    if (revision != seenRevision) {
        seenRevision = revision;
#if defined(_WIN32) && defined(ENABLE_DX11)
        Fast::InvalidateSurfaceMaterialMaps();
#endif
    }
    return OotSceneHasSurfaceMaterials(sceneNum) ? 1 : 0;
}
