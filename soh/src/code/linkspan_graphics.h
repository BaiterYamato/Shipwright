#ifndef LINKSPAN_GRAPHICS_H
#define LINKSPAN_GRAPHICS_H

// SOH [Link-Span] HOST-SLIM-002 A2. Interno ao host, fora de soh/include para não entrar no layout id. Entradas do
// contrato gráfico V1 (soh/native-sdk/include/oot_graphics_hooks.h), definidas em
// soh/soh/native/OotNativeGraphicsGame.cpp. Incluir depois de global.h. Sem hook registrado, as funções que
// devolvem s32 devolvem 0 e o chamador segue o caminho original.

#ifdef __cplusplus
extern "C" {
#endif

// Consumíveis: 1 = um mod assumiu o efeito; o chamador pula só a parte vanilla substituída.
s32 LinkSpan_EffectFragment(PlayState* play, Vec3f* pos, Vec3f* velocity, Vec3f* accel, s16 gravity, s16 flags,
                            s16 arg6, s16 arg7, s16 arg8, s16 scale, s16 arg10, s16 arg11, s32 life, s16 colorIdx,
                            s16 objectId, Gfx* dList);
s32 LinkSpan_EffectBushCut(PlayState* play, Actor* actor, Vec3f* pos, Vec3f* scale);
s32 LinkSpan_EffectTreeLeaf(PlayState* play, Actor* actor, Vec3f* pos, s16 yaw, s16 leafType);
s32 LinkSpan_EffectRipple(PlayState* play, Vec3f* pos, s16 radius, s16 radiusMax, s16 life);
s32 LinkSpan_EffectSplash(PlayState* play, Vec3f* pos, Color_RGBA8* primColor, Color_RGBA8* envColor, s16 type,
                          s16 scale);
// Observações: nunca suprimem o original.
void LinkSpan_EffectExplosion(PlayState* play, Vec3f* pos, Vec3f* velocity, Vec3f* accel, s16 scale, s16 scaleStep,
                              u32 layered);
void LinkSpan_EffectSwordSweep(PlayState* play, Actor* actor, Vec3f* from, Vec3f* to, s32 weaponAction);

// Antes de o limb compor a matriz local com a pai; só no desenho de gameplay.
void LinkSpan_PlayerLimbTransform(PlayState* play, Player* player, s32 limb, Vec3f* pos, Vec3s* rot);

// 0 = OPA, 1 = XLU; dentro da captura do mundo, depois de Actor_DrawAll.
void LinkSpan_GraphicsWorldDraw(PlayState* play, u32 layer);

// linkspan.oot.materials: 1 quando há material registrado para a cena (marcadores em volta de Room_Draw).
s32 LinkSpan_SceneHasSurfaceMaterials(s32 sceneNum);

#ifdef __cplusplus
}
#endif

#endif
