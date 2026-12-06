**English** · [Português (Brasil)](README.pt-BR.md)

# Minimal provider for SDK validation

Build in Release following the author guide. Exports `ShipNative_Query`, queries
`linkspan.oot.engine` v1 and rejects incompatible layouts or `sizeof` values. The manifest declares
`api = ">=1.0.0 <2.0.0"`, `engine = "upstream"`, `abi_version = "1.4"` and receives the portable
`host_layout_id` from the SDK at configure time; the descriptor version comes from the bundled header
macros (`nativeProviderAbi` in `linkspan-sdk.json`). It installs no patches, loads no assets and does
not alter the game. `doctor` analyzes the PE without loading the DLL.

This probe is a minimal starting point and external build gate. It is not a complete native
conformance suite: host execution and negative tests for ABI, rollback, hooks/unload, lifetime and
service conflicts are validated separately. Do not install it alongside variants with the same ID.
The presence of the ZIP never proves in-game execution.
