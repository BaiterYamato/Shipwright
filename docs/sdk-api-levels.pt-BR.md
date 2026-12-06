[English](sdk-api-levels.md) · **Português (Brasil)**

# Níveis de estabilidade do SDK e API 1.0

Situação: corte SDK v1 (decisões D3, D6, D7, D13, D15 e D18). Esta página diz em que um mod pode confiar. A
fonte que a máquina lê são os headers: `shiplua/native/ship_api_stability.h` (níveis, marcador de depreciação e
membros do runtime) e `soh/soh/native/oot_api_levels.h` (cada ponto de hook e serviço do OoT). O CTest
`linkspan_api_levels` falha quando esta página, os headers e os nomes publicados não batem.

## Níveis

| Nível | Garantia | Quem pode usar |
|---|---|---|
| **Estável** | Não quebra fora de major. Remoção só em major, depois da janela de depreciação (abaixo) e com substituto estável já publicado. Nunca entrega ponteiro bruto para struct do jogo, nem opaco (D3). Não depende do layout id (D4). | Qualquer mod |
| **Experimental** | Suportado e testado, mas pode mudar em minor com nota no changelog. Fora da janela de depreciação. | Qualquer mod. Mod nativo que converte ponteiro do jogo (`play_state`, `actor`, `player`…) ou usa o catálogo público de símbolos declara `host_layout_id` (qualquer provider com ABI 1.4, D15) e é desligado num host com outro layout |
| **Interno** | Nenhuma garantia; pode mudar a cada build. | Só o host e as core extensions |

O que um header não marca é interno.

Um item experimental sobe a estável quando deixa de entregar ponteiro do jogo (accessor ou id no lugar). Os
accessors entram por demanda, fora do corte v1.

## Versões e depreciação (D6, D7)

- Linhas: API Lua (`api` no manifesto), ABI nativa (`[provider].abi_version`, hoje 1.4), tabela de cada serviço
  (vN) e layout id (identidade, não versão).
- **Patch:** correção sem mudar assinatura nem significado. **Minor:** só acréscimo (campo no fim da tabela,
  serviço novo, hook novo); o consumidor confere `size` antes de ler campo novo. **Major:** remoção, mudança de
  assinatura ou de significado, reordenação. A tabela do serviço ganha vN+1, e a vN segue servida durante a janela.
- **Depreciação:** `LINKSPAN_API_DEPRECATED("use X; remoção em sdk-vM.0.0")` no header, uma linha nesta página e
  um aviso no log por mod e por sessão. Janela mínima: **2 minors do SDK e 90 dias**, valendo o mais longo.
  Remoção só em major. Experimental e interno ficam fora da janela.
- Tags: `sdk-vX.Y.Z[-alpha.N]`. Pré-releases (`-alpha.N`, `-beta.N`) podem quebrar. `sdk-v1.0.0` marca o corte.

## API Lua 1.0

A API 1.0 é o conjunto das funções e eventos Lua **estáveis** abaixo, mais o formato do manifesto. As garantias
valem a partir da tag `sdk-v1.0.0`. A fonte é o campo `stability` do schema (`schema/api.yml`); `preview` conta
como experimental.

Até o corte, `api_version` fica `0.5.0` no `schema/api.yml`: os 13 mods atuais declaram `<0.6.0`, e qualquer 0.6
ou 1.0 os desligaria (D6). A troca para `1.0.0` acontece uma vez, no rebuild único, junto com a faixa nova dos
mods, `>=1.0 <2.0`.

| Função ou evento | Nível |
|---|---|
| `ship.api.version` | estável |
| `ship.runtime.version` | estável |
| `ship.game.id` | estável |
| `ship.game.host_version` | estável |
| `ship.capabilities.has` | estável |
| `ship.capabilities.list` | estável |
| `ship.events.on` | estável |
| `ship.events.off` | estável |
| `ship.log.debug` | estável |
| `ship.log.info` | estável |
| `ship.log.warn` | estável |
| `ship.log.error` | estável |
| `game.ready` (evento) | estável |
| `game.frame` (evento) | estável |
| `game.shutdown` (evento) | estável |
| demais funções `ship.*` (actor, attributes, audio, hud, hotkeys, menu, native, oot.*, player, save, storage, timer, world…) | experimental |
| demais eventos (`actor.*`, `hook.*`, `input.*`, `save.*`, `scene.enter`, `text.open`, `audio.sequence_started`) | experimental |

`ship.hotkeys.register` e `ship.menu.register` são `preview` no schema, portanto experimentais.

## Chaves do manifesto

| Chave | Nível |
|---|---|
| `id`, `name`, `version`, `api`, `entrypoint`, `description`, `authors`, `games` | estável |
| `engine` (só no topo; D1, D17, D18) | estável |
| `[host]`, `[capabilities]`, `resources.required`, `dependencies`, `[load]`, `[permissions]`, `limits.actors` | estável |
| `[provider]` `abi_version`, `win64`, `linux64`, `macos` | estável |
| `requires_both_games`, `kind`, `load_phase` | experimental |
| `[provider].host_layout_id` (qualquer provider com ABI 1.4, D15) | experimental |
| `[provider].internal_access`, `patch_pins`, `patch_pins_sha256` (D13) | interno |
| `[provider].host_fingerprints` (depreciado, D13/D7) | interno |

`engine`: `"upstream"` roda o motor do jogo sem mudança; `"extended"` pede o motor estendido (limites e tipos
alargados do Unbound). Declare `"extended"` só quando o mod precisa desses limites ou tipos (D18); mods
cosméticos, de interface, áudio, assets e ferramentas (por exemplo `linkspan.tools.fly_camera`) declaram
`"upstream"`. A chave fica no topo do manifesto, antes da primeira `[tabela]`; dentro de uma tabela é recusada.
`shipmod doctor` e `shipmod validate` conferem o valor e a posição.

## Runtime nativo (`ShipNativeRuntime`)

| Membro | Nível |
|---|---|
| `register_function` | estável |
| `get_service` | estável |
| `register_service` | estável |
| `register_hook` | estável |
| `unregister_hook` | estável |
| `declare_hook_point` | experimental |
| `dispatch_hook` | experimental |
| `get_host_fingerprint` | experimental |
| `resolve_symbol` (catálogo público, ABI 1.4) | experimental |
| `resolve_symbol` (nomes privados do `soh.symbols`) | interno |
| `install_patch`, `remove_patch` | interno |

O catálogo interno e os pins por função do NEI (D13, D20) são internos. As 70 exportações do libultraship no
`soh.exe` e os CVars do host são internos.

## Pontos de hook do OoT

A D3 passou a experimentais quatro pontos que a auditoria da superfície tinha como candidatos a estáveis:
`oot.graphics.effect`, `oot.graphics.world_draw`, `oot.light.fairy` e `oot.player.limb_transform`. O payload
deles leva ponteiro `play_state`, `actor`, `player` ou `light`.

| Ponto | Nível |
|---|---|
| `oot.save.loaded` | estável |
| `oot.save.saving` | estável |
| `oot.save.deleted` | estável |
| `oot.save.copied` | estável |
| `oot.anchor.state` | estável |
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

`oot.audio.mix` e `oot.mods.archives` não levam ponteiro do jogo, mas ainda não têm usuário nem revisão de
contrato.

## Serviços do OoT

A D3 também passa a experimental o `linkspan.oot.environment` (recebe `play_state`), e a mesma regra passa o
`linkspan.oot.lights` (`get_point_light_info` devolve o ponteiro `LightInfo`).

| Serviço | Nível |
|---|---|
| `linkspan.oot.anchor` | estável |
| `linkspan.oot.items` | estável |
| `linkspan.oot.materials` | estável |
| `linkspan.oot.randomizer` | estável |
| `linkspan.oot.resources` | estável |
| `linkspan.oot.save` | estável |
| `linkspan.oot.scenes` | estável |
| `linkspan.oot.text` | estável |
| `linkspan.oot.world` | estável |
| `linkspan.oot.world_graph` | estável |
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

Os serviços publicados por core extensions (`linkspan.nei.items`, `linkspan.unbound.json_factory`,
`linkspan.mm.audio`) são internos. O formato de shaderpack `linkspan-v2.json` fica experimental até ser
documentado.

## Sem mods

O que o host muda no jogo sem nenhum mod está em [loader-fixes.pt-BR.md](loader-fixes.pt-BR.md).
