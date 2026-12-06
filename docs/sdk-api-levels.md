**English** · [Português (Brasil)](sdk-api-levels.pt-BR.md)

# SDK stability levels and API 1.0

Status: SDK v1 cut (decisions D3, D6, D7, D13, D15 and D18). This page says what a mod can rely on. The
machine-readable source is the headers: `shiplua/native/ship_api_stability.h` (levels, deprecation marker,
runtime members) and `soh/soh/native/oot_api_levels.h` (each OoT hook point and service). The CTest
`linkspan_api_levels` fails when this page, the headers and the published names disagree.

## Levels

| Level | Guarantee | Who may use it |
|---|---|---|
| **Stable** | No break outside a major version. Removal only in a major, after a deprecation window (below) and with a stable replacement already published. Never hands out a raw pointer to a game struct, not even an opaque one (D3). Does not depend on the layout id (D4). | Any mod |
| **Experimental** | Supported and tested, but may change in a minor version with a changelog note. Outside the deprecation window. | Any mod. A native mod that converts a game pointer (`play_state`, `actor`, `player`…) or uses the public symbol catalog declares `host_layout_id` (any provider with ABI 1.4, D15) and is disabled on a host with another layout |
| **Internal** | No guarantee; may change in any build. | The host and core extensions only |

Anything a header does not mark is internal.

An experimental item moves to stable when it stops handing out game pointers (an accessor or an id instead).
Accessors are added on demand, not in the v1 cut.

## Versions and deprecation (D6, D7)

- Lines: Lua API (`api` in the manifest), native ABI (`[provider].abi_version`, today 1.4), each service table
  (vN) and the layout id (an identity, not a version).
- **Patch:** a fix that changes no signature or meaning. **Minor:** additions only (a field at the end of a
  table, a new service, a new hook); consumers check `size` before reading a new field. **Major:** removal,
  signature or meaning change, reordering. A service table gets vN+1 and vN keeps being served through the window.
- **Deprecation:** `LINKSPAN_API_DEPRECATED("use X; removal in sdk-vM.0.0")` in the header, a line on this page
  and one log warning per mod and session. Minimum window: **2 SDK minors and 90 days**, whichever is longer.
  Removal only in a major. Experimental and internal items are outside the window.
- Tags: `sdk-vX.Y.Z[-alpha.N]`. Pre-releases (`-alpha.N`, `-beta.N`) may break. `sdk-v1.0.0` marks the cut.

## Lua API 1.0

API 1.0 is the set of **stable** Lua functions and events below, plus the manifest format. Its guarantees start
at the `sdk-v1.0.0` tag. The schema field `stability` (`schema/api.yml`) is the source; `preview` counts as
experimental.

Until the cut, `api_version` stays `0.5.0` in `schema/api.yml`: the 13 existing mods declare `<0.6.0`, and any
0.6 or 1.0 would disable them (D6). The switch to `1.0.0` happens once, in the single rebuild, together with the
mods' new range `>=1.0 <2.0`.

| Function or event | Level |
|---|---|
| `ship.api.version` | stable |
| `ship.runtime.version` | stable |
| `ship.game.id` | stable |
| `ship.game.host_version` | stable |
| `ship.capabilities.has` | stable |
| `ship.capabilities.list` | stable |
| `ship.events.on` | stable |
| `ship.events.off` | stable |
| `ship.log.debug` | stable |
| `ship.log.info` | stable |
| `ship.log.warn` | stable |
| `ship.log.error` | stable |
| `game.ready` (event) | stable |
| `game.frame` (event) | stable |
| `game.shutdown` (event) | stable |
| other `ship.*` functions (actor, attributes, audio, hud, hotkeys, menu, native, oot.*, player, save, storage, timer, world…) | experimental |
| other events (`actor.*`, `hook.*`, `input.*`, `save.*`, `scene.enter`, `text.open`, `audio.sequence_started`) | experimental |

`ship.hotkeys.register` and `ship.menu.register` are `preview` in the schema, so experimental.

## Manifest keys

| Key | Level |
|---|---|
| `id`, `name`, `version`, `api`, `entrypoint`, `description`, `authors`, `games` | stable |
| `engine` (top-level key only; D1, D17, D18) | stable |
| `[host]`, `[capabilities]`, `resources.required`, `dependencies`, `[load]`, `[permissions]`, `limits.actors` | stable |
| `[provider]` `abi_version`, `win64`, `linux64`, `macos` | stable |
| `requires_both_games`, `kind`, `load_phase` | experimental |
| `[provider].host_layout_id` (any provider with ABI 1.4, D15) | experimental |
| `[provider].internal_access`, `patch_pins`, `patch_pins_sha256` (D13) | internal |
| `[provider].host_fingerprints` (deprecated, D13/D7) | internal |

`engine`: `"upstream"` runs the unmodified game engine; `"extended"` asks for the extended engine (wider Unbound
limits and types). Declare `"extended"` only when the mod needs those limits or types (D18); cosmetic, UI,
audio, asset and tool mods (for example `linkspan.tools.fly_camera`) declare `"upstream"`. The key must be at
the top of the manifest, before the first `[table]`; inside a table it is refused. `shipmod doctor` and
`shipmod validate` check the value and the position.

## Native runtime (`ShipNativeRuntime`)

| Member | Level |
|---|---|
| `register_function` | stable |
| `get_service` | stable |
| `register_service` | stable |
| `register_hook` | stable |
| `unregister_hook` | stable |
| `declare_hook_point` | experimental |
| `dispatch_hook` | experimental |
| `get_host_fingerprint` | experimental |
| `resolve_symbol` (public catalog, ABI 1.4) | experimental |
| `resolve_symbol` (private `soh.symbols` names) | internal |
| `install_patch`, `remove_patch` | internal |

The internal catalog and per-function pins of the NEI (D13, D20) are internal. The 70 libultraship exports of
`soh.exe` and host CVars are internal.

## OoT hook points

D3 moved four points that the surface audit had as stable candidates to experimental: `oot.graphics.effect`,
`oot.graphics.world_draw`, `oot.light.fairy` and `oot.player.limb_transform`. Their payloads carry
`play_state`, `actor`, `player` or `light` pointers.

| Point | Level |
|---|---|
| `oot.save.loaded` | stable |
| `oot.save.saving` | stable |
| `oot.save.deleted` | stable |
| `oot.save.copied` | stable |
| `oot.anchor.state` | stable |
| `oot.graphics.effect` | experimental |
| `oot.graphics.world_draw` | experimental |
| `oot.light.fairy` | experimental |
| `oot.player.limb_transform` | experimental |
| `oot.play.update` | experimental |
| `oot.play.draw_end` | experimental |
| `oot.play.destroy` | experimental |
| `oot.actor.init` | experimental |
| `oot.actor.update` | experimental |
| `oot.actor.draw` | experimental |
| `oot.actor.damage` | experimental |
| `oot.player.limb_draw` | experimental |
| `oot.player.voice_sfx` | experimental |
| `oot.player.roll_allowed` | experimental |
| `oot.player.ledge_grab_allowed` | experimental |
| `oot.player.action` | experimental |
| `oot.player.update_end` | experimental |
| `oot.player.mask_draw` | experimental |
| `oot.room.actors` | experimental |
| `oot.render.actor_draw` | experimental |
| `oot.render.world_lights` | experimental |
| `oot.render.sky_gradient` | experimental |
| `oot.render.sky` | experimental |
| `oot.render.sky_clouds` | experimental |
| `oot.render.file_select_sky` | experimental |
| `oot.light.point_color` | experimental |
| `oot.input.pad` | experimental |
| `oot.audio.mix` | experimental |
| `oot.mods.archives` | experimental |

`oot.audio.mix` and `oot.mods.archives` carry no game pointer, but have no user yet and no contract review.

## OoT services

D3 also moves `linkspan.oot.environment` (it takes `play_state`) to experimental, and applying the same rule
moves `linkspan.oot.lights` (`get_point_light_info` returns the `LightInfo` pointer).

| Service | Level |
|---|---|
| `linkspan.oot.anchor` | stable |
| `linkspan.oot.items` | stable |
| `linkspan.oot.materials` | stable |
| `linkspan.oot.randomizer` | stable |
| `linkspan.oot.resources` | stable |
| `linkspan.oot.save` | stable |
| `linkspan.oot.scenes` | stable |
| `linkspan.oot.text` | stable |
| `linkspan.oot.world` | stable |
| `linkspan.oot.world_graph` | stable |
| `linkspan.oot.environment` | experimental |
| `linkspan.oot.lights` | experimental |
| `linkspan.oot.actor-models` | experimental |
| `linkspan.oot.actors` | experimental |
| `linkspan.oot.camera` | experimental |
| `linkspan.oot.colliders` | experimental |
| `linkspan.oot.engine` | experimental |
| `linkspan.oot.movement` | experimental |
| `linkspan.oot.fog` | experimental |
| `linkspan.oot.fog_box` | experimental |
| `linkspan.oot.ocarina` | experimental |
| `linkspan.oot.player-body` | experimental |
| `linkspan.oot.registry` | experimental |
| `linkspan.oot.render` | experimental |
| `linkspan.oot.scene_query` | experimental |
| `linkspan.oot.skeletons` | experimental |
| `linkspan.oot.snapshots` | experimental |

Services published by core extensions (`linkspan.nei.items`, `linkspan.unbound.json_factory`,
`linkspan.mm.audio`) are internal. The shaderpack format `linkspan-v2.json` stays experimental until it is
documented.

## Without mods

What the host changes in the game without any mod is listed in [loader-fixes.md](loader-fixes.md).
