#pragma once
// SOH [Link-Span] SDK-V1-SAVECOMPAT (D9). Dos campos que o substrato Unbound alargou em z64save.h, dois vão para o
// save: posição do cavalo (Vec3s -> Vec3f, em "base") e sala dos sceneTimestamps (u8 -> s16, em "sohStats").
// RespawnData.roomIndex e stats.roomNum não são gravados; FaroresWindData.roomIndex continua s32 como no upstream.
// As seções do 9.3.0 gravam sempre os tipos do upstream; o valor largo vai só para a seção própria kSectionName,
// registrada só com o motor estendido. Funções puras, sem SaveContext, para o teste sem jogo.
#include <cstddef>
#include <cstdint>
#include <vector>

#include <nlohmann/json.hpp>

namespace LinkSpanSaveWide {

inline constexpr const char* kSectionName = "linkspanWide";
inline constexpr int kSectionVersion = 1;

// float -> s16 como a atribuição do upstream compilada pelo MSVC: trunca para 32 bits (fora da faixa, 0x80000000)
// e fica com os 16 de baixo.
int16_t NarrowS16(float value);
// s16 -> u8 do upstream: fica com os 8 de baixo.
uint8_t NarrowU8(int16_t value);

// Campos alargados de um SaveContext.
struct Fields {
    float horsePos[3] = { 0.0f, 0.0f, 0.0f };
    std::vector<int16_t> timestampRooms; // um por sceneTimestamps[i]
};

// Dados da seção: só o que a forma do upstream perde. Objeto vazio quando nada perde.
nlohmann::json Encode(const Fields& wide);
// Aplica a seção sobre os valores carregados de "base"/"sohStats". Um valor largo só vale quando a forma do upstream
// dele é a que foi carregada: um save regravado pelo upstream (que preserva seções que não conhece) não volta a
// valores velhos. Entrada malformada é ignorada campo a campo.
void Apply(const nlohmann::json& data, Fields& loaded);
// Motor upstream: deixa os campos como o upstream os teria depois de carregar o mesmo save.
void Narrow(Fields& fields);

// Item de mod (id sintético em [firstId, lastId]) não vai para "base": o upstream indexa gItemIcons pelo id e lê fora
// do array. O botão fica vazio (ITEM_NONE) e o slot do botão C correspondente vira SLOT_NONE; com o motor estendido o
// host restaura o botão pelo nome (bloco linkspan.items). buttonItems[b] usa cButtonSlots[b - 1].
// Devolve quantos botões limpou.
size_t ScrubSyntheticButtons(uint8_t* buttonItems, size_t buttonCount, uint8_t* cButtonSlots, size_t slotCount,
                             uint8_t firstId, uint8_t lastId, uint8_t itemNone, uint8_t slotNone);

} // namespace LinkSpanSaveWide
