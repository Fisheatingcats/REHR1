#pragma once
#include "game/equipment.hpp"
#include "game/pets.hpp"

#include <cerrno>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <limits>
#include <sstream>
#include <string>
#include <vector>

namespace heroroad {
// Local save game: career, growth, equipped gear, bag, materials, pets and
// the unlocked map ids (gameActorDate.mapArray). Two alternating slots mirror
// progress.hpp; the format is native to the port and is not the original
// Flash SharedObject layout.
struct SavedEquipment {
    int id = 0, enhance = 0;
    std::vector<int> props;
};

struct SaveGame {
    std::uint32_t generation = 0;
    bool mage = false, level1Cleared = false;
    // Character creation choices; needed to rebuild the role sheet on Continue.
    bool female = false;
    int appearance = 1;
    int level = 1, experience = 0, hp = 0, mp = 0;
    std::vector<SavedEquipment> equipped, bag;
    std::vector<int> materials;
    // gameActorDate.role1Date.rolePet / roleCurPet.
    std::vector<Pet> pets;
    int activePet = -1;
    // gameActorDate.mapArray. Empty in slots written before map unlocking.
    std::vector<int> maps;
    int active = -1;
};

enum class SaveRead { Missing, Valid, Invalid };

inline unsigned saveChecksum(const std::string& body) {
    unsigned value = 2166136261u;
    for (unsigned char byte : body) { value = (value ^ byte) * 16777619u; }
    return value;
}

inline std::string savePayload(const SaveGame& save) {
    std::ostringstream out;
    out << "mage " << int(save.mage) << '\n';
    out << "cleared " << int(save.level1Cleared) << '\n';
    out << "growth " << save.level << ' ' << save.experience << ' ' << save.hp << ' ' << save.mp << '\n';
    const auto writeList = [&out](const char* tag, const std::vector<SavedEquipment>& items) {
        out << tag << ' ' << items.size() << '\n';
        for (const auto& item : items) {
            out << item.id << ' ' << item.enhance << ' ' << item.props.size();
            for (int prop : item.props) { out << ' ' << prop; }
            out << '\n';
        }
    };
    writeList("equipped", save.equipped);
    writeList("bag", save.bag);
    out << "materials " << save.materials.size();
    for (int id : save.materials) { out << ' ' << id; }
    out << '\n';
    out << "pets " << save.pets.size() << '\n';
    for (const Pet& pet : save.pets) { out << pet.id << ' ' << pet.level << ' ' << pet.exp << '\n'; }
    out << "pet_active " << save.activePet << '\n';
    // Added after the pet panel; older slots end after pet_active.
    out << "role " << int(save.female) << ' ' << save.appearance << '\n';
    // Added with map unlocking; older slots end after role.
    out << "maps " << save.maps.size();
    for (int id : save.maps) { out << ' ' << id; }
    out << '\n';
    return out.str();
}

inline bool parseSaveEquipment(std::istringstream& input, SavedEquipment& item) {
    std::size_t count = 0;
    if (!(input >> item.id >> item.enhance >> count) || item.id <= 0 || item.enhance < 0 || count > 32) { return false; }
    item.props.resize(count);
    for (std::size_t i = 0; i < count; ++i) {
        if (!(input >> item.props[i]) || item.props[i] < 0 || item.props[i] > 5) { return false; }
    }
    return true;
}

inline bool parseSavePayload(const std::string& body, SaveGame& save) {
    std::istringstream input(body);
    std::string tag;
    int mage = 0, cleared = 0;
    if (!(input >> tag >> mage) || tag != "mage" || (mage != 0 && mage != 1)) { return false; }
    save.mage = mage != 0;
    if (!(input >> tag >> cleared) || tag != "cleared" || (cleared != 0 && cleared != 1)) { return false; }
    save.level1Cleared = cleared != 0;
    if (!(input >> tag >> save.level >> save.experience >> save.hp >> save.mp) || tag != "growth" ||
        save.level < 1 || save.level > 40 || save.experience < 0 || save.hp < 0 || save.mp < 0) { return false; }
    const auto readList = [&input, &tag](const char* expected, std::vector<SavedEquipment>& items) {
        std::size_t count = 0;
        if (!(input >> tag >> count) || tag != expected || count > 60) { return false; }
        items.resize(count);
        for (auto& item : items) {
            if (!parseSaveEquipment(input, item)) { return false; }
        }
        return true;
    };
    if (!readList("equipped", save.equipped) || !readList("bag", save.bag)) { return false; }
    std::size_t materialCount = 0;
    if (!(input >> tag >> materialCount) || tag != "materials" || materialCount > 50) { return false; }
    save.materials.resize(materialCount);
    for (int& id : save.materials) {
        if (!(input >> id) || id < 2000 || id > 2999) { return false; }
    }
    // Slots written before the pet panel have no pet section.
    if (!(input >> tag)) { return input.eof(); }
    if (tag != "pets") { return false; }
    std::size_t petCount = 0;
    if (!(input >> petCount) || petCount > std::size_t(kPetBagCapacity)) { return false; }
    save.pets.resize(petCount);
    for (Pet& pet : save.pets) {
        if (!(input >> pet.id >> pet.level >> pet.exp) || !findPetForm(pet.id) ||
            pet.level < 1 || pet.level > kPetMaxLevel || pet.exp < 0) { return false; }
    }
    if (!(input >> tag >> save.activePet) || tag != "pet_active") { return false; }
    if (save.activePet < -1 || save.activePet >= int(save.pets.size())) { return false; }
    // Slots written before Continue have no role section.
    if (!(input >> tag)) { return input.eof(); }
    if (tag != "role") { return false; }
    int female = 0;
    if (!(input >> female >> save.appearance) || (female != 0 && female != 1) ||
        save.appearance < 1 || save.appearance > 4) { return false; }
    save.female = female != 0;
    // Slots written before map unlocking end after role.
    if (!(input >> tag)) { return input.eof(); }
    if (tag != "maps") { return false; }
    std::size_t mapCount = 0;
    if (!(input >> mapCount) || mapCount > 13) { return false; }
    save.maps.resize(mapCount);
    for (int& id : save.maps) {
        if (!(input >> id) || id < 1 || id > 13) { return false; }
    }
    std::string extra;
    return !(input >> extra);
}

inline SaveRead readSaveSlot(const std::string& path, SaveGame& out) {
    errno = 0;
    std::ifstream file(path, std::ios::binary);
    if (!file) { return errno == ENOENT ? SaveRead::Missing : SaveRead::Invalid; }
    std::string header;
    if (!std::getline(file, header)) { return SaveRead::Invalid; }
    std::istringstream head(header);
    std::string magic;
    unsigned generation = 0, checksum = 0;
    char extra = 0;
    if (!(head >> magic >> generation >> std::hex >> checksum >> std::dec) || (head >> extra) ||
        magic != "YONGZHE_PLAYER_V1" || generation == 0) { return SaveRead::Invalid; }
    std::string body((std::istreambuf_iterator<char>(file)), std::istreambuf_iterator<char>());
    if (saveChecksum(body) != checksum) { return SaveRead::Invalid; }
    SaveGame parsed;
    if (!parseSavePayload(body, parsed)) { return SaveRead::Invalid; }
    parsed.generation = generation;
    out = std::move(parsed);
    return SaveRead::Valid;
}

inline bool loadSaveGame(const std::string& base, SaveGame& out) {
    SaveGame slots[2];
    const SaveRead a = readSaveSlot(base + ".player.a", slots[0]);
    const SaveRead b = readSaveSlot(base + ".player.b", slots[1]);
    if (a == SaveRead::Valid || b == SaveRead::Valid) {
        const int index = a == SaveRead::Valid && (b != SaveRead::Valid || slots[0].generation >= slots[1].generation) ? 0 : 1;
        out = slots[index]; out.active = index; return true;
    }
    out = {};
    return a == SaveRead::Missing && b == SaveRead::Missing;
}

inline bool saveSaveGame(const std::string& base, SaveGame& save) {
    if (base.empty() || save.generation == std::numeric_limits<std::uint32_t>::max()) { return false; }
    const int target = save.active == 0 ? 1 : 0;
    const std::string path = base + (target == 0 ? ".player.a" : ".player.b");
    SaveGame existing;
    if (readSaveSlot(path, existing) == SaveRead::Invalid) { return false; }
    const std::uint32_t next = save.generation + 1;
    const std::string body = savePayload(save);
    std::ostringstream header;
    header << "YONGZHE_PLAYER_V1 " << next << ' ' << std::hex << saveChecksum(body) << std::dec << '\n';
    std::ofstream file(path, std::ios::binary | std::ios::trunc);
    if (!file) { return false; }
    file << header.str() << body;
    file.flush();
    if (!file.good()) { return false; }
    save.generation = next; save.active = target;
    return true;
}
}
