[English](README.md) · **Português (Brasil)**

# Provider mínimo para a prova do SDK

Compile em Release conforme o guia de autor. Exporta `ShipNative_Query`, consulta
`linkspan.oot.engine` v1 e recusa layout ou valores de `sizeof` incompatíveis. O manifesto declara
`api = ">=1.0.0 <2.0.0"`, `engine = "upstream"`, `abi_version = "1.4"` e recebe o `host_layout_id`
portátil do SDK na configuração; a versão do descriptor vem dos macros do header distribuído
(`nativeProviderAbi` em `linkspan-sdk.json`). Não instala patches, não carrega assets e não altera o
jogo. `doctor` analisa o PE sem carregar a DLL.

Este probe é um ponto de partida mínimo e gate de compilação externa. Não é uma suíte completa de
conformidade nativa: execução no host e negativos de ABI, rollback, hooks/unload, lifetime e conflito
entre serviços são validados à parte. Não instalar junto de variantes com o mesmo ID. A presença do
ZIP nunca prova execução em jogo.
