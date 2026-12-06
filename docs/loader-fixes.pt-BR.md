[English](loader-fixes.md) · **Português (Brasil)**

# Correções do loader (o que o host muda sem mods)

Situação: corte SDK v1, lista versão 1 (decisões D2, D9, D10 e D16). Base: Shipwright **9.3.0 `ecd889c2`**.

A promessa do SDK v1 é que, com a pasta `mods/` vazia, o host tem o gameplay, o save e a imagem da base, **menos
os itens desta lista**. Cada item diz o que muda, por que fica no host e como foi conferido. Qualquer outra
diferença da base sem mods é bug e bloqueia a release (gate A/B do QA de release). Com um mod que declara
`engine = "extended"`, o motor estendido muda mais; isso não está coberto aqui (veja
[sdk-api-levels.pt-BR.md](sdk-api-levels.pt-BR.md)).

A lista é versionada com o SDK: um item só entra ou sai numa versão nova do SDK, com linha no changelog.

| ID | Correção | Onde | Efeito sem mods | Decisão e conferência | Situação |
|---|---|---|---|---|---|
| LF-1 | `setlocale(LC_NUMERIC, "C")` | `soh/src/code/main.c:61` | Números sempre com ponto decimal. Dois efeitos visíveis: os menus ImGui do host mostram `0.25`, não `0,25`, num Windows em idioma com vírgula decimal (pt-BR, por exemplo); e XML/texto lido pelo runtime C entende `"0.25"` como 0,25, enquanto o 9.3.0 num Windows pt-BR lê `XSpeed="0.25"` como 0. Mods que trazem XML dependem disso. | D2/D10 mantêm no host. Auditoria VANILLA V2. Não aparece no A/B, que rodou num só locale. Listado para o usuário confirmar (V2) | aguarda decisão do usuário |
| LF-2 | Heap do sistema alargado nos dois modos do motor (`SOH_SYSTEM_HEAP_SIZE`) | `soh/src/buffers/heap_sizes.h:11` | Nenhum observável: sem mods o heap do Play pede o tamanho do upstream (`heap_sizes.h:17`); só a arena do sistema guarda espaço para as structs maiores do host. | D2/D10. Sem efeito no A/B | no host |
| LF-3 | `BGCHECK_SCENE` fixo em `0x7FFF` | `soh/include/z64bgcheck.h:28` | Nenhum observável: a sentinela de colisão da cena é constante, não o tamanho da tabela, então a tabela de atores maior não a desloca. | D2/D10. Sem efeito no A/B | no host |
| LF-4 | Filtro HLSL de 3 pontos `tex2D3PointFilter` com `g_pointSampler`, ciente de mipmap | `libultraship/src/fast/shaders/directx/default.shader.hlsl:122` | Nenhum pixel mudou: com 4+4 execuções por lado, 0 pixels estáveis diferem em 7 de 8 cenas; a diferença de 1 nível vista antes era ruído entre execuções. Mipmaps, resolução dinâmica e upscale (V5) seguem como opções do host, desligadas por padrão. | D16 (fecha a D11) e D5/V5 | no host |
| LF-5 | Posição do cavalo no save (`horseData.pos`) gravada na forma inteira do 9.3.0 | `soh/soh/SaveManager.cpp` (SDK-V1-SAVECOMPAT) | A struct mantém o float largo, mas sem mods o arquivo grava `-1840`, como o 9.3.0, e não `-1840.0`. Save do host sem mods abre no 9.3.0. Valor largo vai só para a seção `linkspanWide`, com o motor estendido. O mesmo vale para a sala em `sohStats.sceneTimestamps`. | D9. Save byte a byte igual no teste da SAVECOMPAT contra um save do 9.3.0. Se conta como "correção do loader" ou como comportamento do upstream fica com o usuário (V2) | aguarda decisão do usuário |
| LF-6 | Limpeza do botão C: id de item de mod (0xA0–0xEF) nunca vai para o equipamento base | `soh/soh/SaveManager.cpp` (SDK-V1-SAVECOMPAT) | Nenhum para save sem mods. Impede o 9.3.0 de cair (`0xc0000005` em `ImportTextureRgba32`) com um save gravado com item de mod no botão C; com o mod presente, o item volta pelo nome. Sem mods, o load também limpa esses ids de saves antigos. | D9. Causa achada e corrigida na SAVECOMPAT; entra com a Integração 2 (D21) | na SAVECOMPAT |
| LF-7 | Correções de bug do upstream da lista F de OOT-VANILLA-001 (cerca de 25): limites do carregamento de áudio (`audio_load.c:1348-1386`, `OTRAudio.h:15`), `game.c:398-416`, seed do save (`SaveManager.cpp:2921`, `SeedContext.cpp:73`), kaleido área 22, entrada ou cena inválida, `Object_IsLoaded`, id de ator inválido, save atômico, ExpandSRT, SSNode, `SHAPE_SORT_MAX`, UIWidgets, CrashHandlerExt, savestate, Grave Hole Jumps | como listado (VANILLA `RELATORIO.md:81`) | Só onde o 9.3.0 trava, lê fora de um array ou tem comportamento indefinido. | Aprovadas pelo usuário em 04/10/2026; D2. Conferidas pela bateria OOT-VANILLA-001 e pelo A/B; nem todo item tem ainda teste automático próprio | no host |

## O que não é correção do loader

- **Motor estendido** (limites e tipos alargados do Unbound): só com mod que declara `engine = "extended"` (D1,
  D18). Sem mods o host registra `Link-Span: motor do upstream`.
- **Câmera livre (F8) e névoa da Kokiri**: saíram do host (D5); são os mods `linkspan.tools.fly_camera` e
  FogreMaster.
- **Opções gráficas V5** (mipmaps, resolução dinâmica, upscale): opções do host, desligadas por padrão (D5).

## Pendências

- LF-1 e LF-5 aguardam o usuário decidir se entram nesta lista (V2).
- LF-5 e LF-6 estão na fatia SDK-V1-SAVECOMPAT e chegam ao host com a Integração 2 (D21).
- Nenhum item foi provado em jogo neste build; a prova é o QA de release (A/B contra o 9.3.0 com 4+4 execuções).
