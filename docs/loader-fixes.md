**English** · [Português (Brasil)](loader-fixes.pt-BR.md)

# Loader fixes (what the host changes without mods)

Status: SDK v1 cut, list version 1 (decisions D2, D9, D10 and D16). Base: Shipwright **9.3.0 `ecd889c2`**.

The promise of the SDK v1 is that with an empty `mods/` folder the host has the gameplay, save and image of the
base, **except for the items in this list**. Each item says what changes, why it stays in the host, and how it
was checked. Anything else that differs from the base without mods is a bug and blocks a release (the A/B gate
of the release QA). With a mod that declares `engine = "extended"`, the extended engine changes more; that is
not covered here (see [sdk-api-levels.md](sdk-api-levels.md)).

The list is versioned with the SDK: an item is added or removed only in a new SDK version, with a changelog line.

| ID | Fix | Where | Effect without mods | Decision and check | Status |
|---|---|---|---|---|---|
| LF-1 | `setlocale(LC_NUMERIC, "C")` | `soh/src/code/main.c:61` | Numbers always use a decimal point. Two visible effects: the host ImGui menus show `0.25`, not `0,25`, on a Windows set to a language with a decimal comma (pt-BR, for example); and XML/text read with the C runtime parses `"0.25"` as 0.25, where 9.3.0 on pt-BR Windows reads `XSpeed="0.25"` as 0. Mods that ship XML depend on this. | D2/D10 keep it in the host. VANILLA audit V2. Not visible in the A/B, which ran on one locale. Listed for the user to confirm (V2) | awaiting user decision |
| LF-2 | System heap enlarged in both engine modes (`SOH_SYSTEM_HEAP_SIZE`) | `soh/src/buffers/heap_sizes.h:11` | None observable: the Play heap requests the upstream size without mods (`heap_sizes.h:17`); only the system arena keeps room for the wider host structs. | D2/D10. No effect in the A/B | in host |
| LF-3 | `BGCHECK_SCENE` fixed at `0x7FFF` | `soh/include/z64bgcheck.h:28` | None observable: the scene collision sentinel is a constant instead of the table size, so the wider actor table does not move it. | D2/D10. No effect in the A/B | in host |
| LF-4 | HLSL 3-point filter `tex2D3PointFilter` with `g_pointSampler`, mipmap-aware | `libultraship/src/fast/shaders/directx/default.shader.hlsl:122` | No pixel changed: with 4+4 runs per side, 0 stable pixels differ in 7 of 8 scenes; the 1-level differences seen before were run-to-run noise. Mipmaps, dynamic resolution and upscale (V5) stay host options, off by default. | D16 (closes D11) and D5/V5 | in host |
| LF-5 | Horse position in the save (`horseData.pos`) written as the 9.3.0 integer form | `soh/soh/SaveManager.cpp` (SDK-V1-SAVECOMPAT) | The struct keeps the wider float, but without mods the file stores `-1840`, as 9.3.0 does, not `-1840.0`. A save from the host without mods opens in 9.3.0. Wide values go only to the `linkspanWide` section, with the extended engine. The same applies to the room in `sohStats.sceneTimestamps`. | D9. Byte-identical save in the SAVECOMPAT test against a 9.3.0 save. Whether it counts as a "loader fix" or as plain upstream behavior is listed for the user (V2) | awaiting user decision |
| LF-6 | C button cleanup: a mod item id (0xA0–0xEF) is never written to the base equipment | `soh/soh/SaveManager.cpp` (SDK-V1-SAVECOMPAT) | None for a save without mods. It stops 9.3.0 from crashing (`0xc0000005` in `ImportTextureRgba32`) on a save written with a mod item on a C button; with the mod present, the item comes back by name. Loading without mods also clears such ids from old saves. | D9. Cause found and fixed in SAVECOMPAT; enters with Integration 2 (D21) | in SAVECOMPAT |
| LF-7 | Upstream bug fixes from list F of OOT-VANILLA-001 (about 25): audio load bounds (`audio_load.c:1348-1386`, `OTRAudio.h:15`), `game.c:398-416`, save seed (`SaveManager.cpp:2921`, `SeedContext.cpp:73`), kaleido area 22, invalid entrance or scene, `Object_IsLoaded`, invalid actor id, atomic save, ExpandSRT, SSNode, `SHAPE_SORT_MAX`, UIWidgets, CrashHandlerExt, savestate, Grave Hole Jumps | as listed (VANILLA `RELATORIO.md:81`) | Only where 9.3.0 crashes, reads past an array or has undefined behavior. | Approved by the user on 2026-10-04; D2. Checked by the OOT-VANILLA-001 battery and the A/B; not every item has its own automated test yet | in host |

## Not loader fixes

- **Extended engine** (wider limits and types of Unbound): only with a mod that declares `engine = "extended"`
  (D1, D18). Without mods the host logs `Link-Span: motor do upstream`.
- **Free camera (F8) and the Kokiri fog**: no longer in the host (D5); they are the mods
  `linkspan.tools.fly_camera` and FogreMaster.
- **V5 graphics options** (mipmaps, dynamic resolution, upscale): host options, off by default (D5).

## Pending

- LF-1 and LF-5 wait for the user to decide whether they belong to this list (V2).
- LF-5 and LF-6 are in the SDK-V1-SAVECOMPAT slice and reach the host with Integration 2 (D21).
- No item has been proven in game on this build; the proof is the release QA (A/B against 9.3.0 with 4+4 runs).
