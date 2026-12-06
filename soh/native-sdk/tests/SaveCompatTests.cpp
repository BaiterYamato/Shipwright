// SDK-V1-SAVECOMPAT (D9): formato do save sem o jogo.
// Fixtures em save-compat/: o mesmo run A1 (sem mods) gravado pelo exe 9.3.0 upstream (sha256 de0a9a54…) e pelo
// N01 antes do D9. Os dois só diferem em horseData.pos (int no upstream, float no N01) e em fileCreatedAt.
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iostream>
#include <iterator>
#include <string>

#include <nlohmann/json.hpp>

#include "soh/unbound/SaveWideFields.h"
#include "soh/native/oot_items.h"

namespace {

using LinkSpanSaveWide::Fields;
using nlohmann::json;

int failures = 0;

void Check(bool condition, const std::string& label) {
    if (!condition) {
        ++failures;
        std::cerr << "FAIL: " << label << "\n";
    }
}

std::string ReadFile(const std::string& path) {
    std::ifstream file(path, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(file), std::istreambuf_iterator<char>());
}

constexpr const char* kAxes[3] = { "x", "y", "z" };
constexpr size_t kTimestampCount = 8; // basta para o teste; o jogo usa ARRAY_COUNT(sceneTimestamps)

// O que SaveBase e SaveStats passam a gravar, aplicado ao JSON do N01 pré-D9 do mesmo run.
void WriteUpstreamShape(json& save) {
    auto& pos = save["sections"]["base"]["data"]["horseData"]["pos"];
    for (const char* axis : kAxes) {
        pos[axis] = LinkSpanSaveWide::NarrowS16(pos[axis].get<float>());
    }
    for (auto& entry : save["sections"]["sohStats"]["data"]["sceneTimestamps"]) {
        if (entry.is_object()) {
            entry["room"] = LinkSpanSaveWide::NarrowU8(entry["room"].get<int16_t>());
        }
    }
}

void TestUpstreamFormat(const std::string& dir) {
    const std::string upstreamText = ReadFile(dir + "/upstream-9.3.0-a1.sav");
    const std::string n01Text = ReadFile(dir + "/n01-a1.sav");
    Check(!upstreamText.empty() && !n01Text.empty(), "fixtures read");
    if (upstreamText.empty() || n01Text.empty()) {
        return;
    }
    const json upstream = json::parse(upstreamText);
    Check(upstream.dump(1) == upstreamText, "fixture upstream is SaveManager output (dump(1))");

    json before = json::parse(n01Text);
    before["sections"]["sohStats"]["data"]["fileCreatedAt"] =
        upstream["sections"]["sohStats"]["data"]["fileCreatedAt"];
    Check(before.dump(1) != upstreamText, "pre-D9 N01 differs from upstream (sensitivity)");

    json after = before;
    WriteUpstreamShape(after);
    Check(after.dump(1) == upstreamText, "D9 base/sohStats byte-equal to the 9.3.0 file");

    // Pedaço a pedaço, como o SaveManager grava (json[name] = valor do tipo do campo).
    json horse;
    horse["x"] = LinkSpanSaveWide::NarrowS16(-1840.0f);
    Check(horse.dump() == R"({"x":-1840})", "horse axis written as integer");
    json wideHorse;
    wideHorse["x"] = -1840.0f;
    Check(wideHorse.dump() == R"({"x":-1840.0})", "N01 float axis was written with .0");

    // Nada perde na forma do upstream: a seção própria fica vazia.
    Fields fields;
    for (size_t axis = 0; axis < 3; axis++) {
        fields.horsePos[axis] =
            before["sections"]["base"]["data"]["horseData"]["pos"][kAxes[axis]].get<float>();
    }
    fields.timestampRooms.assign(kTimestampCount, 0);
    Check(LinkSpanSaveWide::Encode(fields).dump() == "{}", "no wide data for a vanilla run");
}

Fields WideSample() {
    Fields wide;
    wide.horsePos[0] = 123.75f;
    wide.horsePos[1] = -40000.5f; // fora de s16: o upstream guardaria os 16 bits de baixo
    wide.horsePos[2] = 5497.0f;
    wide.timestampRooms = { 3, 300, 254, -2, 0, 31, 32, 1000 };
    return wide;
}

// O que "base"/"sohStats" carregam do arquivo gravado com o D9.
Fields LoadedFromBase(const Fields& wide) {
    Fields loaded = wide;
    for (auto& axis : loaded.horsePos) {
        axis = static_cast<float>(LinkSpanSaveWide::NarrowS16(axis));
    }
    for (auto& room : loaded.timestampRooms) {
        room = static_cast<int16_t>(LinkSpanSaveWide::NarrowU8(room));
    }
    return loaded;
}

bool Same(const Fields& a, const Fields& b) {
    for (size_t axis = 0; axis < 3; axis++) {
        if (a.horsePos[axis] != b.horsePos[axis]) {
            return false;
        }
    }
    return a.timestampRooms == b.timestampRooms;
}

void TestExtendedRoundTrip() {
    const Fields wide = WideSample();
    // Seção gravada e relida como texto, como no arquivo.
    const json section = json::parse(LinkSpanSaveWide::Encode(wide).dump(1));
    Check(section.contains("horsePos") && !section["horsePos"].contains("z"), "only lossy horse axes stored");
    Check(section.contains("sceneTimestampRooms") && section["sceneTimestampRooms"].size() == 3,
          "only lossy timestamp rooms stored");

    Fields loaded = LoadedFromBase(wide);
    Check(!Same(loaded, wide), "base alone loses the wide values (sensitivity)");
    LinkSpanSaveWide::Apply(section, loaded);
    Check(Same(loaded, wide), "extended engine round trip keeps wide data");

    // Save regravado pelo upstream: ele preserva a seção que não conhece, mas mudou "base". Valor velho não volta.
    Fields stale = LoadedFromBase(wide);
    stale.horsePos[0] = 10.0f;
    stale.timestampRooms[1] = 7;
    LinkSpanSaveWide::Apply(section, stale);
    Check(stale.horsePos[0] == 10.0f && stale.timestampRooms[1] == 7, "stale wide value ignored");
    Check(stale.horsePos[1] == wide.horsePos[1] && stale.timestampRooms[7] == wide.timestampRooms[7],
          "matching wide values still applied");

    Fields untouched = LoadedFromBase(wide);
    const Fields copy = untouched;
    for (const char* bad : { R"([1,2])", R"({"horsePos":5})", R"({"horsePos":{"x":"a"}})",
                             R"({"sceneTimestampRooms":[[1],[99,300],[-1,300],["1",300],[1,70000],[1,1.5]]})" }) {
        LinkSpanSaveWide::Apply(json::parse(bad), untouched);
    }
    Check(Same(untouched, copy), "malformed section ignored");
    LinkSpanSaveWide::Apply(json(), untouched);
    Check(Same(untouched, copy), "missing section ignored");
}

void TestUpstreamEngine() {
    Fields fields = WideSample();
    LinkSpanSaveWide::Narrow(fields);
    Check(fields.horsePos[0] == 123.0f && fields.horsePos[1] == 25536.0f && fields.horsePos[2] == 5497.0f,
          "upstream engine narrows horse like s16");
    Check(fields.timestampRooms[1] == 44 && fields.timestampRooms[3] == 254 && fields.timestampRooms[7] == 232,
          "upstream engine narrows rooms like u8");
    Check(LinkSpanSaveWide::NarrowS16(1e10f) == 0 && LinkSpanSaveWide::NarrowS16(-32769.0f) == 32767,
          "s16 narrowing matches MSVC truncation");
}

void TestCrashSave() {
    // equips do save que derruba o 9.3.0 (ab-runs/up-file1-crash): C-direita com o item de mod 164 (0xA4). O array
    // gItemIcons do 9.3.0 tem 158 entradas (0x00..0x9D); 0xA4 lê fora dele.
    uint8_t buttons[8] = { 255, 0, 9, 164, 255, 255, 255, 255 };
    uint8_t slots[7] = { 0, 8, 28, 255, 255, 255, 255 };
    Check(LINKSPAN_OOT_ITEMS_FIRST_ID > 0x9D, "synthetic item ids are outside the 9.3.0 icon table");
    const auto scrubbed = LinkSpanSaveWide::ScrubSyntheticButtons(
        buttons, 8, slots, 7, LINKSPAN_OOT_ITEMS_FIRST_ID, LINKSPAN_OOT_ITEMS_LAST_ID, 0xFF, 0xFF);
    const uint8_t expectButtons[8] = { 255, 0, 9, 255, 255, 255, 255, 255 };
    const uint8_t expectSlots[7] = { 0, 8, 255, 255, 255, 255, 255 };
    Check(scrubbed == 1 && std::equal(buttons, buttons + 8, expectButtons) && std::equal(slots, slots + 7, expectSlots),
          "mod item leaves base buttons empty");
    uint8_t vanilla[8] = { 0x3B, 0x9D, 0x9C, 0x00, 0xFF, 0xFC, LINKSPAN_OOT_ITEMS_LAST_ID + 1, 0xFF };
    uint8_t vanillaSlots[7] = { 1, 2, 3, 4, 5, 6, 7 };
    Check(LinkSpanSaveWide::ScrubSyntheticButtons(vanilla, 8, vanillaSlots, 7, LINKSPAN_OOT_ITEMS_FIRST_ID,
                                                  LINKSPAN_OOT_ITEMS_LAST_ID, 0xFF, 0xFF) == 0 &&
              vanilla[1] == 0x9D && vanillaSlots[0] == 1,
          "vanilla ids untouched");
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::cerr << "uso: oot_save_compat_tests <dir das fixtures>\n";
        return 2;
    }
    TestUpstreamFormat(argv[1]);
    TestExtendedRoundTrip();
    TestUpstreamEngine();
    TestCrashSave();
    if (failures) {
        std::cerr << failures << " failures\n";
        return 1;
    }
    std::cout << "Save compat (D9): 9.3.0 format, wide section round trip, upstream narrowing, mod item scrub passed.\n";
    return 0;
}
