# Contrato gráfico genérico V1

HOST-SLIM-002 A1 define a interface; A2 implementa os pontos e os serviços
antes de qualquer mod depender deles. O SDK usa tabelas com `size`, versão 1 e
obtenção por `get_service`, sem mudar `ship_native_abi.h`. Código cliente
verifica versão e tamanho, e trata serviço ou ponto ausente como `UNSUPPORTED`.
Os tamanhos e offsets x64 de todas as estruturas ficam fixados em
`tests/GraphicsContractLayout.h`, compilado em C e em C++.

## Hooks

Cada ponto tem a própria versão (`LINKSPAN_OOT_HOOK_*_VERSION`, todas 1), como
em `oot_hooks.h`. Todos são despachados sincronicamente na thread do jogo, com
`register_hook` da ABI 1.2. O host copia o payload antes de cada TRANSFORM e
descarta alterações de callbacks que retornem algo diferente de `OK`. OBSERVE
recebe os mesmos dados somente para leitura. Ponteiros de atores, display lists
e `PlayState` valem só durante o callback, com uma exceção: a display list do
fragmento (ver Retenção).

- `oot.graphics.effect` recebe `ShipOotEffectHookV1`. OBSERVE e TRANSFORM
  são permitidos. O TRANSFORM altera apenas `consumed`, de 0 para 1 após
  assumir o trabalho com sucesso. Fragmento, pontas de arbusto, folha de
  árvore, ripple e splash podem ser consumidos. Explosão e varrida da espada
  são observações e nunca suprimem a operação original. A ABI executa todos
  os TRANSFORMs em ordem. Cada consumidor que recebe `consumed=1` deve
  preservar esse valor e não assumir o evento novamente. Sem consumo
  confirmado, ou em falha, o host executa o caminho original uma única vez.
  O ponto não oferece REPLACE, pois o REPLACE da ABI suprime o original ao
  retornar OK sem condição de consumo.
- No corte do arbusto, consumo substitui apenas as pontas. Caules, drops,
  chamadas e quantidade de RNG permanecem no caminho original, inclusive
  quando as pontas são assumidas. No nascimento de folha, consumo substitui
  somente a folha e não a árvore. Para um fragmento, o callback recebe todos
  os argumentos do spawn e a referência retida da display list.
- `oot.player.limb_transform` recebe `ShipOotLimbTransformHookV1` antes da
  composição da matriz local com a matriz pai. OBSERVE e TRANSFORM são
  permitidos. Apenas posição e rotação podem mudar. A V1 despacha só
  `path = LINKSPAN_OOT_LIMB_PATH_GAMEPLAY`: o desenho normal de gameplay
  (callbacks de limb de gameplay). Pausa, inventário, primeira pessoa e outros
  desenhos do esqueleto não são despachados; outros valores de `path` ficam
  reservados. A matriz pai é uma cópia em ordem de linhas e dá cabeça e
  tronco. O host valida valores finitos e devolve a pose original em falha.
  O hook `oot.player.limb_draw` continua observador.
- `oot.graphics.world_draw` recebe `ShipOotWorldDrawHookV1`, OBSERVE, uma vez
  em cada camada OPA/XLU, depois de cena, salas e `Actor_DrawAll`, **dentro da
  captura de geometria do mundo**. O que for desenhado aqui entra no world
  pass: sombras e oclusão de névoa do grafo ativo. O despacho precede o
  consumo da névoa, a composição e o HUD. O escopo permite
  `linkspan.oot.render` V3. Matriz, interpolação e estado gráfico devem ser
  restaurados ao sair.

### Retenção da display list do fragmento

`ShipOotFragmentEventV1.display_list` é uma `ShipOotDisplayListRefV1`: id e
slot do objeto, base do segmento e `scene_epoch` em que a lista foi vista.

- O consumidor pode guardar a cópia e desenhar a lista em quadros seguintes
  só dentro de `oot.graphics.world_draw`.
- Antes de cada desenho, no mesmo quadro, ele precisa chamar
  `linkspan.oot.environment` `display_list_resident`, que precisa devolver
  `resident=1`: mesma época e objeto ainda carregado no mesmo slot e segmento.
- Fora disso a cópia é inválida e deve ser descartada.
- `object_slot = -1` indica objeto não carregado; a lista não pode ser
  retida.
- O host nunca libera nem move a lista enquanto a época e o objeto continuam
  os mesmos.
- **Como o host preenche e confere (vira teste da A2).** No SoH, a display list
  é um caminho `__OTR__` estático, não um ponteiro dentro do segmento (ex.:
  `gFieldKakeraDL`, `soh/assets/objects/gameplay_field_keep/gameplay_field_keep.h:132-133`).
  - No evento: `object_slot = Object_GetIndex(&play->objectCtx, object_id)`.
  - `object_segment = play->objectCtx.status[object_slot].segment`, que pode
    ser NULL.
  - `scene_epoch` = época atual.
  - `display_list_resident` devolve 1 só com:
    - a mesma época;
    - `Object_GetIndex(object_id) == object_slot`;
    - `Object_IsLoaded(object_slot)`;
    - `status[object_slot].segment == object_segment`.

    É a mesma checagem do `PersistentDebris` atual (`Cull`).

### Ordem de tick

O trabalho por tick roda como OBSERVE, fase `SHIP_NATIVE_HOOK_AFTER`, em
`oot.play.update`, com as faixas de prioridade do header. Prioridade maior roda
antes; empate segue a ordem de registro.

| Faixa | Prioridade | Exemplos |
|---|---|---|
| `WIND` | 3000 | publica o vento do tick |
| `CONSUMERS` | 2000 | destroços, folhas, gorro: leem o vento e emitem toques de água |
| `WATER` | 1000 | integra os toques do tick e publica a água |
| `SURFACE` | 0 | decals, umidade |

Assim, no mesmo tick, o vento precede os consumidores e os eventos de água
precedem a publicação da água, sem um quadro de atraso. Um mod de uma faixa não
pode depender de outro da mesma faixa.

## Serviços

As chamadas são na thread do jogo.

### Dono das tabelas (acquire)

- `acquire(runtime)` só vale no init do provider e fora de qualquer despacho
  de hook; dentro de um despacho, devolve `UNSUPPORTED`.
- O runtime é o recebido pelo próprio provider.
- Um segundo `acquire` do mesmo provider devolve o mesmo handle com `OK`.
- Os handles são opacos, de 64 bits, não nulos e nunca reutilizados no
  processo, nem depois de recarregar o provider.
- Depois do unload do provider, toda chamada com o seu handle devolve
  `INVALID_ARGUMENT` sem efeito, inclusive no shutdown.
- `release` e unload removem todos os objetos do dono.

### Obrigação de implementação da A2: identificação do dono

Condição mínima, a provar com teste antes de qualquer mod usar os serviços:

1. **(a)** O host identifica o dono pelo nonce `user` de um hook interno
   registrado com o runtime e lido por `Snapshot(ponto)` do
   `NativeHookRegistry`. Nunca pelo handle devolvido nem pelo conteúdo do
   runtime: um runtime forjado pode devolver o handle de outro mod.
2. **(b)** `acquire` chamado dentro de um `Dispatch` devolve `UNSUPPORTED`,
   porque o registro de hooks fica adiado durante o despacho. O acquire só
   vale no init.
3. **(c)** No `acquire`, o host grava handle → dono. `RemoveOwner` roda antes de
   `onProviderUnload` (`extern/ship-lua/src/native/NativeProvider.cpp:315→344`), e a limpeza não pode
   depender do registro já removido.
4. **(d)** Depois de `onProviderUnload`, o dono fica bloqueado. O shutdown do
   provider roda depois (`NativeProvider.cpp:346-349`): `release`, `declare` ou `publish` nesse
   momento devolvem `INVALID_ARGUMENT` sem efeito.
5. **(e)** O init parcial já passa por Unload → `onProviderUnload` (`NativeProvider.cpp:268-269`).
   Um teste cobre acquire seguido de falha de init, sem objeto órfão.

### `linkspan.oot.environment` V1

- `read` copia a amostra de frame, cena, pausa, chuva, vento bruto da cena,
  tempo e posição. `scene_epoch` é `uint64_t`, como em todos os pontos e
  serviços. Fora de gameplay, `read` retorna `UNSUPPORTED`. O host não
  calcula rajadas nem valores de um mod.
- `display_list_resident` aplica a regra de retenção acima.

### `linkspan.oot.snapshots` V1

- **Nomes e publicação**
  - O nome é global, `<mod-id>/<recurso>`. O host valida o prefixo contra o
    id do manifesto do dono; outro prefixo devolve `INVALID_ARGUMENT`.
  - Há bytes, buffer f32, textura RGBA16F e grade XYZ f32.
  - `declare_resource` rejeita nome duplicado ou descriptor inválido.
  - `publish` copia todos os bytes em operação atômica e incrementa a
    revisão. Com `scene_epoch` diferente da época atual, devolve `FAILURE`
    e mantém a revisão anterior.
  - Tamanho publicado:
    - `LINKSPAN_OOT_SNAPSHOT_BYTES` tem tamanho variável. O
      `desc.byte_count` declarado é a capacidade.
    - `publish` aceita de 0 até essa capacidade; acima dela, devolve
      `LIMIT`.
    - `info` devolve em `desc.byte_count` o tamanho da revisão publicada, e
      `read` devolve esse tamanho em `required`.
    - Nos outros tipos, `byte_count` é exato.
    - Um binding de grafo só usa a revisão cujo tamanho publicado é igual ao
      `byte_count` do binding; senão, o buffer vai zerado.
- **Leitura**
  - Descritores e dados de uma revisão são imutáveis.
  - `info` e `read` permitem consultar o tamanho e ler com revisão exata.
    Revisão alterada entre as chamadas retorna `FAILURE`, sem leitura
    parcial.
  - Falta de recurso ou de snapshot retorna `UNSUPPORTED`; o consumidor usa
    valor neutro.
- **Interesse**
  - A assinatura pode existir antes do recurso.
  - `is_requested` devolve 1 enquanto houver uma assinatura, ou uma entrada
    ou binding do grafo ativo que nomeie o recurso. É assim que o pack ativo
    liga, por exemplo, a água sem ser um mod assinante.
- **Troca de cena:** o host invalida os snapshots da cena anterior.

**Convenção mod→mod para toque na água** (folha, destroço). O emissor publica
`<mod-id>/water_touches`:

- tipo `LINKSPAN_OOT_SNAPSHOT_BYTES`, `schema_version = 1`;
- registros de 16 bytes `{f32 x, y, z; i16 radius; i16 radius_max}`;
- o snapshot é reescrito a cada tick, vazio quando não há toque.

Tamanho:
- `desc.byte_count` declarado = capacidade, múltiplo de 16.
- Cada `publish` tem `byte_count` ≤ capacidade e múltiplo de 16. Zero é
  permitido e significa "nenhum toque".
- O leitor obtém o tamanho publicado por `info` (`desc.byte_count`) ou pelo
  `required` de `read`, e ignora um tamanho que não seja múltiplo de 16.

O mod de água assina e lê na faixa `WATER` do mesmo tick. Sem mod de água, não
há ondulação: o emissor não chama o caminho vanilla de ripple.

Emissores V1 (fatia B), aos quais o mod de água (fatia C) assina:
- `detached-leaves`, em `link-span-examples/oot-native/detached-leaves/`, que
  hoje é o único com toque na água (`soh/soh/Enhancements/Graphics/Leaves/DetachedLeaves.cpp:146-151`);
- `persistent-debris`, em `link-span-examples/oot-native/persistent-debris/`.
  Hoje não gera toque; se passar a gerar, usa esta mesma convenção.

Os ids do manifesto são os nomes dessas pastas. Se a B escolher outro id, o
manifesto do mod de água declara o emissor como dependência opcional com o id
real. A falta de um emissor não é erro: a assinatura sem recurso devolve
`UNSUPPORTED` e o mod segue sem toques dele.

### `linkspan.oot.materials` V1

- **Registro de materiais**
  - Cada registro casa caminho de textura, cena, dimensões e máscara de flags.
    Interseção de critérios entre registros devolve `INVALID_ARGUMENT` e
    preserva os anteriores.
  - Flags do tile: `CLAMP_U` é `cms` clamp e `CLAMP_V` é `cmt` clamp.
  - `ALPHA_CUTOUT` é o combiner de recorte por `texture_edge` (furos
    descartados, alpha restante 1, `interpreter.cpp:2637,2650`). Não é
    blending.
- **Mapas normal/specular**
  - São caminhos do VFS montado pelo pacote do dono, nunca uma pasta ao lado
    do executável.
  - O host copia os descritores, resolve os mapas e usa normal/specular
    neutros quando faltarem. Textura sem registro usa o material original.
- **Formato dos mapas (LabPBR 1.3, o que o renderer atual decodifica)**
  - PNG de 8 bits por canal, decodificado como RGBA8 UNORM linear (sem sRGB).
  - Até 2048×2048 e 1 MiB por arquivo. Os dois mapas são obrigatórios: sem
    o par, o material fica neutro.
  - `_n`:
    - RG = normal XY do espaço tangente, em [0,1] → [-1,1], com Y seguindo
      V para baixo;
    - B = oclusão ambiente;
    - A = altura, ignorada na V1.
  - `_s`:
    - R = suavidade perceptual (rugosidade = 1 − R);
    - G = F0: códigos 0–229 são dielétrico e ≥ 230 é metal com F0 = albedo;
    - B = porosidade/SSS, ignorado na V1;
    - A = emissão, com 255 = nenhuma.
- **Materiais de transmissão** (`register_transmission`, vidro e afins)
  - Cada um tem cena concreta, caminho de textura, `tint` (RGB linear e força
    em w) e `light` (âncora XYZ no mundo e raio em w) da luz que projeta a
    sombra.
  - No máximo 4 por cena. Os triângulos com essa textura, até 48 por quadro,
    vão para `LinkSpanTransmission` (b3).
  - O `transmission-materials.json` atual traduz assim: `tint` = cor +
    `strength`, `light` = `light`.
  - Cena e textura repetidas devolvem `INVALID_ARGUMENT`; o quinto material
    na cena devolve `LIMIT`.
  - Sem material de transmissão, b3 vai zerado.

### `linkspan.oot.world_graph` V1

- **Cópia e conflito**
  - O host copia fontes, includes, texturas codificadas, descritores de
    passes e conexões.
  - Existe um grafo ativo exclusivo. Conflito retorna `LIMIT`, com
    diagnóstico.
  - A tabela publica `max_passes`, `max_inputs`, `max_outputs`,
    `max_textures`, `max_bindings` e `features`, nunca acima dos macros do
    header. Os seis primeiros bits de `features` têm os valores da ponte
    Policroma V3; um grafo que dependa de feature ausente é rejeitado.
- **Validação**
  - Rejeita referências inválidas, ciclos, tamanhos fora dos limites,
    shader/language não suportado e histórico sem saída persistente.
  - Entradas de passe anterior apontam para passes anteriores; os índices de
    histórico usam a saída persistente do frame anterior.
  - Passes, entradas de textura e saídas são indexados a partir de zero.
  - Cada textura nomeada é única no grafo.
  - `fog_after` admite no máximo um passe e indica que a névoa é composta
    depois dele.
  - O último passe produz uma saída do tamanho da tela.
- **Entradas de sombra** (`INPUT_SCENE_SHADOW`): `name` é `sun`, `geometry`,
  `fog` ou `point`; outro nome é inválido.
- **Samplers**
  - São fixos para o passe inteiro, como na ponte Policroma V3: `s0`
    linear/clamp e `s1` linear/wrap.
  - O shader só pode declarar `s0` e `s1`, sem sampler de comparação.
  - `ShipOotGraphInputV1.sampler_flags` é reservado e precisa ser 0; outro
    valor devolve `INVALID_ARGUMENT`.
  - O host não liga um sampler por entrada. Os packs atuais declaram
    `SamplerState LinearClamp : register(s0)` e continuam válidos.
- **Slots de constant buffer**

  | Slot | Nome HLSL | float4 | Dono | Conteúdo V1 |
  |---|---|---|---|---|
  | b0 | `LinkSpanCamera` | 9 | host | projeção[4], view[4], info = near, far, fração de interpolação, flags de matriz substituída |
  | b1 | `LinkSpanScene` | 36 | host | info (cena, sala, tempo de render s, fração do dia), sol, contagens (luzes, water boxes, luzes com sombra), cor do sol, 8 posições + 8 cores de luz, 8 limites + 8 planos de água |
  | b2 | `LinkSpanSunShadow` | 15 ou 4 | host | 3 cascatas: [0..11] U, V, luz, {válido, texel do mundo, low, 1/depthSpan} por cascata; [12] fins xyz + near; [13] inícios do blend; [14] {ativas, colunas do atlas}. Ou um mapa único: matriz 4×4 |
  | b3 | `LinkSpanTransmission` | 153 | host | [0] {materiais, triângulos}; [1+2i] tint, [2+2i] light (i < 4); [9+3t..] vértices xyz + índice do material (t < 48) |
  | b4 | `LinkSpanPointShadow` | 2 por luz, até 2 | host | {fonte, luz} por luz |
  | b5 | `LinkSpanWaterRipple` | 2 | snapshot | schema do produtor; V1 legado: worldToUV, info |
  | b6 | `LinkSpanWeather` | 4 (binding sempre 64 B; shader pode declarar o prefixo de 2) | snapshot | V1 legado: umidade {chuva, molhamento, segundos, flash}, {vento xyz, exposição}; vento {velocidade xyz, relógio}, {deslocamento xyz, rajada} |
  | b7 | `LinkSpanDecals` | 97 | snapshot | V1 legado: cabeçalho + 32 marcas × 3 (`decal_pool.h`) |
  | b8 | `LinkSpanHistory` | 1 | host | {delta, histórico válido, 0, 0} |
  | b9 | `LinkSpanTemporal` | 10 | host | projeção[4], view[4], info, estado (`TemporalConstants` do host) |
  | b10 | `LinkSpanIris` | 13 (mínimo 10) | host | projeção e view anteriores, névoa, info, relógio (zw = rampa da névoa), parâmetros do provider, céu |
  | b11–b13 | livre | — | binding | bytes do snapshot ligado |

  - Os blocos do host são preenchidos quando o shader os declara, com nome e
    slot exatos, e nunca são alvo de binding (`INVALID_ARGUMENT`).
  - Em b5–b7, o host só copia o snapshot ligado, e o `byte_count` precisa
    ser o tamanho da tabela. O layout é o `schema_version` do produtor; a
    tabela registra o V1 legado que os packs atuais leem.
  - b6: o binding tem sempre 64 bytes (umidade + vento, 4 float4). O shader
    pode declarar só o prefixo de 2 float4 (umidade); o resto do buffer
    existe e é ignorado.
  - Texturas: t4 `LinkSpanWaterRippleField` vem de uma entrada snapshot
    RGBA16F; t5–t7 `LinkSpanTemporalColor`, `LinkSpanTemporalDepth` e
    `LinkSpanTemporalCurrentDepth` são do host. Com outro nome, esses slots
    são entradas comuns.
- **Bindings**
  - Um buffer ausente ou incompatível é preenchido com zero.
  - `set_parameters` alimenta `LinkSpanIris.parameters`.
- **Troca e falha**
  - Sem grafo, ou em falha, mantém-se o desenho normal.
  - A troca é transacional: qualquer falha de validação, compilação ou
    criação GPU conserva o grafo anterior.
  - Perda de dispositivo invalida apenas objetos GPU, que são recriados a
    partir das cópias ou desativados com diagnóstico.

### `linkspan.oot.fog_box` V1

- **O que copia:** uma caixa de diagnóstico com limites, cor, extinção,
  decaimento vertical, transição na borda e modo (mundo, profundidade, sem
  oclusão).
- **Mapeamento em `FastFogVolume`:**
  - `eye.w` = modo;
  - `forward.w` = extinção;
  - `minimum.w` = decaimento;
  - `maximum.w` = transição na borda.
- **Janela de submissão:** do início do desenho do mundo no quadro até o
  consumo da névoa, que vem depois do último despacho de
  `oot.graphics.world_draw`. Fora dela, `submit` devolve `UNSUPPORTED`. A
  segunda caixa no quadro devolve `LIMIT`.
- **Arbitragem:** decidida no consumo, sem depender da ordem de submissão.
  - Um grid submetido por `linkspan.oot.fog` V1/V2 no quadro sempre vence.
  - A caixa só é desenhada quando nenhum grid foi submetido.
  - A caixa nunca impede o grid. `OK` só indica que a caixa foi copiada.
- **Modos de debug sobre o grid:** os modos 2/3 aplicados ao grid dinâmico
  deixam de existir. Hoje `z_play.c` copia o `eye.w` da sonda para o volume
  dinâmico; um grid V1/V2 passa a ser desenhado sempre no modo 1.
  `FogVolumeQuality` e `FogFlowAudit` continuam opções do renderer de grid;
  a A2 decide se viram parâmetro do submissor.
- **Sem suporte:** `UNSUPPORTED` permite ao mod usar a sua geometria de
  fallback.

## Lifetime, conflitos e limites

- **O que o host guarda**
  - Copia os dados de entrada antes de retornar sucesso.
  - Nunca guarda ponteiros da DLL, recursos GPU ou buffers de frame do mod.
  - Fixa os snapshots por revisão para a thread de render, sem chamar o
    provider de volta.
  - Os handles são opacos e pertencem ao dono que os criou.
- **No unload**
  1. impede novos callbacks;
  2. espera as chamadas e renderizações em curso;
  3. desregistra os hooks;
  4. remove assinaturas, snapshots, materiais e grafo;
  5. libera os recursos GPU na sua thread;
  6. só então descarrega a DLL.

  Um recurso que deixa de existir é neutro no frame seguinte.
- **Robustez:** ausência, conflito, erro, pausa e troca de cena não podem
  introduzir acesso após unload nem alterar o RNG vanilla.
- **Tetos do header** (nomes e caminhos contam o NUL):
  - 4 MiB por snapshot;
  - 16 passes, 16 entradas e 6 bindings por passe;
  - 8 saídas, 6 texturas e 64 fontes;
  - 1 MiB de texto de shader e includes por grafo.
- **Erros:** recurso excedido retorna `LIMIT`; argumento malformado retorna
  `INVALID_ARGUMENT`.
- **Compatibilidade:** campos não reconhecidos por `size` não são lidos. O
  consumidor inicializa o `size` de cada estrutura. Todas as coordenadas são
  unidades do mundo.

## Layout e compatibilidade

- **Material do `host_layout_id`**
  - `ExportSdk.cmake` passa a incluir todos os `*.h` de
    `soh/native-sdk/include`: `oot_fog.h` e `oot_scene_query.h`, que já
    existiam, e os dois headers novos.
  - O cálculo também usa compilador, configuração e headers anteriores. Por
    isso o id muda ao gerar o SDK com a mesma configuração, e o hash final
    só sai configurando essa build.
- **Reconstrução dos mods**
  - Todo mod nativo que exige `provider.host_layout_id` do SDK anterior
    precisa ser reconstruído e reempacotado com o novo id.
  - Fontes conferidas que geram esse campo: FogreMaster, Dynamic Movement
    Remake, as cascas MM-base, MM-forms e puppets, o agente de playtest e os
    probes de body, resources, quad, movement e símbolos públicos.
  - O inventário dos pacotes instalados e de outras worktrees não foi
    comprovado nesta etapa.
- **Fingerprints**
  - NEI e Mic Ocarina geram `host_fingerprints` e precisam de fingerprint
    novo quando a A2 alterar o binário. Outros providers com fingerprint
    têm a mesma exigência.
  - Mods Lua puros, sem layout, não têm essa dependência.
