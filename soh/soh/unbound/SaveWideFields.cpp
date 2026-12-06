#include "SaveWideFields.h"

namespace LinkSpanSaveWide {
namespace {

constexpr const char* kAxes[3] = { "x", "y", "z" };

bool LosesS16(float value) {
    return static_cast<float>(NarrowS16(value)) != value;
}

bool LosesU8(int16_t value) {
    return static_cast<int16_t>(NarrowU8(value)) != value;
}

bool ReadS16(const nlohmann::json& value, int16_t& out) {
    if (!value.is_number_integer()) {
        return false;
    }
    const auto whole = value.get<int64_t>();
    if (whole < INT16_MIN || whole > INT16_MAX) {
        return false;
    }
    out = static_cast<int16_t>(whole);
    return true;
}

} // namespace

int16_t NarrowS16(float value) {
    const double wide = value;
    const int32_t whole = (wide > -2147483649.0 && wide < 2147483648.0) ? static_cast<int32_t>(wide) : INT32_MIN;
    return static_cast<int16_t>(static_cast<uint16_t>(static_cast<uint32_t>(whole)));
}

uint8_t NarrowU8(int16_t value) {
    return static_cast<uint8_t>(static_cast<uint16_t>(value));
}

nlohmann::json Encode(const Fields& wide) {
    nlohmann::json data = nlohmann::json::object();
    nlohmann::json horse = nlohmann::json::object();
    for (size_t axis = 0; axis < 3; axis++) {
        if (LosesS16(wide.horsePos[axis])) {
            horse[kAxes[axis]] = wide.horsePos[axis];
        }
    }
    if (!horse.empty()) {
        data["horsePos"] = horse;
    }
    nlohmann::json rooms = nlohmann::json::array();
    for (size_t i = 0; i < wide.timestampRooms.size(); i++) {
        if (LosesU8(wide.timestampRooms[i])) {
            rooms.push_back(nlohmann::json::array({ i, wide.timestampRooms[i] }));
        }
    }
    if (!rooms.empty()) {
        data["sceneTimestampRooms"] = rooms;
    }
    return data;
}

void Apply(const nlohmann::json& data, Fields& loaded) {
    if (!data.is_object()) {
        return;
    }
    const auto horse = data.find("horsePos");
    if (horse != data.end() && horse->is_object()) {
        for (size_t axis = 0; axis < 3; axis++) {
            const auto value = horse->find(kAxes[axis]);
            if (value == horse->end() || !value->is_number()) {
                continue;
            }
            const float wide = value->get<float>();
            if (NarrowS16(wide) == NarrowS16(loaded.horsePos[axis])) {
                loaded.horsePos[axis] = wide;
            }
        }
    }
    const auto rooms = data.find("sceneTimestampRooms");
    if (rooms == data.end() || !rooms->is_array()) {
        return;
    }
    for (const auto& entry : *rooms) {
        int16_t wide = 0;
        if (!entry.is_array() || entry.size() != 2 || !entry[0].is_number_unsigned() || !ReadS16(entry[1], wide)) {
            continue;
        }
        const auto index = entry[0].get<uint64_t>();
        if (index < loaded.timestampRooms.size() && NarrowU8(wide) == NarrowU8(loaded.timestampRooms[index])) {
            loaded.timestampRooms[index] = wide;
        }
    }
}

void Narrow(Fields& fields) {
    for (auto& axis : fields.horsePos) {
        axis = static_cast<float>(NarrowS16(axis));
    }
    for (auto& room : fields.timestampRooms) {
        room = static_cast<int16_t>(NarrowU8(room));
    }
}

size_t ScrubSyntheticButtons(uint8_t* buttonItems, size_t buttonCount, uint8_t* cButtonSlots, size_t slotCount,
                             uint8_t firstId, uint8_t lastId, uint8_t itemNone, uint8_t slotNone) {
    size_t scrubbed = 0;
    for (size_t button = 0; button < buttonCount; button++) {
        if (buttonItems[button] < firstId || buttonItems[button] > lastId) {
            continue;
        }
        buttonItems[button] = itemNone;
        if (button >= 1 && button - 1 < slotCount) {
            cButtonSlots[button - 1] = slotNone;
        }
        scrubbed++;
    }
    return scrubbed;
}

} // namespace LinkSpanSaveWide
