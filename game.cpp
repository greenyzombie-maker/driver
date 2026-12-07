#include "game.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace off {
// GameAssembly RVA of the Game_TypeInfo slot (build 27148287).
constexpr uint64_t kGameTypeInfo = 0x81D4608;

// IL2CPP object graph.
constexpr uint64_t kGameModel = 0xD8;
constexpr uint64_t kGameModelBattleModel = 0x10;
constexpr uint64_t kBattleModelBattleEntities = 0x90;
constexpr uint64_t kBattleModelBattleCamera = 0x358;
constexpr uint64_t kBattleEntitiesWorld = 0x60;
constexpr uint64_t kBattleEntitiesPlayer = 0xD0;
constexpr uint64_t kWorldBattleCharacters = 0x18;

constexpr uint64_t kCharacterId = 0x38;
constexpr uint64_t kCharacterTransform = 0x58;         // CharacterTransformModel
constexpr uint64_t kCharacterReplicatedTransform = 0x60; // world position here
constexpr uint64_t kCharacterIsDead = 0xF0;
constexpr uint64_t kCharacterCenter = 0x298;

constexpr uint64_t kPlayerEntityId = 0x10;
constexpr uint64_t kPlayerEntityServer = 0x20;

constexpr uint64_t kCameraPosition = 0x10;
constexpr uint64_t kCameraForward = 0x3C;
constexpr uint64_t kCameraRight = 0x48;
constexpr uint64_t kCameraUp = 0x54;

// IL2CPP runtime layout.
constexpr uint64_t kClassStaticFields = 0xB8;
constexpr uint64_t kClassNamespace = 0x18;
constexpr uint64_t kStringLength = 0x10;
constexpr uint64_t kStringChars = 0x14;
constexpr uint64_t kArrayLength = 0x18;
constexpr uint64_t kArrayFirst = 0x20;

constexpr uint64_t kDictBuckets = 0x10;
constexpr uint64_t kDictEntries = 0x18;
constexpr uint64_t kDictCount = 0x20;
constexpr uint64_t kDictFreeCount = 0x28;

constexpr uint64_t kPrimitiveValue = 0x18;
constexpr uint64_t kPrimitiveModelData = 0x10;

// UnityPlayer GameObjectManager slot. UnityPlayer.dll is unchanged in this
// build (6000.3.29.9884414), so the RVA is still valid.
constexpr uint64_t kUnityGameObjectManager = 0x2230768;

// GameObject / component layout (native side).
constexpr uint64_t kGoComponents = 0x30;
constexpr uint64_t kGoComponentsAlt = 0x20;
constexpr uint64_t kGoComponentCount = 0x38;
constexpr uint64_t kGoComponentCountAlt = 0x30;
constexpr uint64_t kComponentStride = 0x10;
constexpr uint64_t kComponentPointer = 0x08;

// GOM linked-list layout.
constexpr uint64_t kGomNodeObject = 0x10;
constexpr uint64_t kGomNodeNext = 0x08;
} // namespace off

static bool isPtr(uint64_t p) {
    return p >= 0x10000 && p < 0x00007FFFFFFFFFFFULL;
}

float Vec3::length() const {
    return std::sqrt(x * x + y * y + z * z);
}

bool Vec3::finite() const {
    return std::isfinite(x) && std::isfinite(y) && std::isfinite(z);
}

void Game::Reset() {
    game_ = 0;
    gameKlass_ = 0;
    gameAssembly_ = 0;
    unityPlayer_ = 0;
    actors_.clear();
    camera_ = {};
    localId_ = -1;
    lastSearchTick_ = 0;
    lastDiscoverTick_ = 0;
    status_ = "waiting for ROB RUN.exe";
}

bool Game::Attach(WmPortMem& vmm) {
    vmm_ = &vmm;
    gameAssembly_ = vmm.moduleBase("GameAssembly.dll");
    if (!gameAssembly_) {
        status_ = "GameAssembly.dll not loaded";
        return false;
    }
    gameKlass_ = resolveKlass(off::kGameTypeInfo, "Game", "Game");
    if (!gameKlass_) {
        status_ = "Game TypeInfo did not resolve";
        return false;
    }
    status_ = "Game class resolved";
    return true;
}

static std::string readAsciiCString(WmPortMem* mem, uint64_t address, size_t maxLength = 64) {
    std::string out;
    if (!mem || !isPtr(address))
        return out;
    char buffer[64]{};
    const size_t length = (maxLength < sizeof(buffer)) ? maxLength : sizeof(buffer);
    if (!mem->read(address, buffer, length))
        return out;
    for (size_t i = 0; i < length; ++i) {
        if (buffer[i] == '\0')
            break;
        out.push_back(buffer[i]);
    }
    return out;
}

bool Game::isKlassNamed(uint64_t klass, const char* name, const char* nameSpace) const {
    if (!isPtr(klass) || !name)
        return false;
    uint64_t namePointer = 0;
    if (!vmm_->read<uint64_t>(klass + 0x10, namePointer) || !isPtr(namePointer))
        return false;
    const std::string actual = readAsciiCString(vmm_, namePointer, 64);
    if (actual != name)
        return false;
    if (!nameSpace)
        return true;

    uint64_t namespacePointer = 0;
    if (!vmm_->read<uint64_t>(klass + 0x18, namespacePointer) || !isPtr(namespacePointer))
        return true;
    const std::string actualNamespace = readAsciiCString(vmm_, namespacePointer, 64);
    return actualNamespace.empty() || actualNamespace == nameSpace;
}

uint64_t Game::resolveKlass(uint64_t typeInfoRva, const char* name, const char* nameSpace) const {
    // The TypeInfo slot holds the Il2CppClass pointer directly, but some
    // builds store one level of indirection. Follow up to four links.
    uint64_t word = 0;
    if (!vmm_->read<uint64_t>(gameAssembly_ + typeInfoRva, word))
        return 0;
    for (int depth = 0; depth < 4; ++depth) {
        if (!word)
            return 0;
        if (isKlassNamed(word, name, nameSpace))
            return word;
        if (!isPtr(word))
            return 0;
        if (!vmm_->read<uint64_t>(word, word))
            return 0;
    }
    return 0;
}

bool Game::isGameObject(uint64_t object) const {
    if (!isPtr(object) || !gameKlass_)
        return false;
    uint64_t header = 0;
    return vmm_->read<uint64_t>(object, header) && header == gameKlass_;
}

bool Game::chainValid(uint64_t object) const {
    if (!isGameObject(object))
        return false;
    uint64_t gameModel = 0, gameModelKlass = 0;
    if (!vmm_->read<uint64_t>(object + off::kGameModel, gameModel) || !isPtr(gameModel))
        return false;
    if (!vmm_->read<uint64_t>(gameModel, gameModelKlass) ||
        !isKlassNamed(gameModelKlass, "GameModel", "Game"))
        return false;

    uint64_t battleModel = 0, battleModelKlass = 0;
    if (!vmm_->read<uint64_t>(gameModel + off::kGameModelBattleModel, battleModel) ||
        !isPtr(battleModel))
        return false;
    if (!vmm_->read<uint64_t>(battleModel, battleModelKlass) ||
        !isKlassNamed(battleModelKlass, "BattleModel", "Game.Battle"))
        return false;

    uint64_t battle = 0, battleKlass = 0;
    if (!vmm_->read<uint64_t>(battleModel + off::kBattleModelBattleEntities, battle) ||
        !isPtr(battle))
        return false;
    if (!vmm_->read<uint64_t>(battle, battleKlass) ||
        !isKlassNamed(battleKlass, "BattleEntitiesModel", "Game.Battle"))
        return false;
    return true;
}

bool Game::looksLikeGame(uint64_t object) const {
    if (!isGameObject(object))
        return false;

    uint64_t gameModel = 0, battleModel = 0, battle = 0, world = 0, dict = 0;
    if (!vmm_->read<uint64_t>(object + off::kGameModel, gameModel) || !isPtr(gameModel))
        return false;
    // In the menu the Game object exists but BattleModel/world may still be
    // null. Accept the object at any depth and let Refresh wait for the world.
    if (!vmm_->read<uint64_t>(gameModel + off::kGameModelBattleModel, battleModel) ||
        !isPtr(battleModel))
        return true;
    if (!vmm_->read<uint64_t>(battleModel + off::kBattleModelBattleEntities, battle) ||
        !isPtr(battle))
        return true;
    if (!vmm_->read<uint64_t>(battle + off::kBattleEntitiesWorld, world) || !isPtr(world))
        return true;
    if (!vmm_->read<uint64_t>(world + off::kWorldBattleCharacters, dict) || !isPtr(dict))
        return true;
    return validDictionary(dict);
}

bool Game::validDictionary(uint64_t dict) const {
    if (!isPtr(dict))
        return false;
    int32_t count = 0, freeCount = 0;
    if (!vmm_->read<int32_t>(dict + off::kDictCount, count) || count < 0 || count > 4096)
        return false;
    if (!vmm_->read<int32_t>(dict + off::kDictFreeCount, freeCount) ||
        freeCount < 0 || freeCount > count)
        return false;
    if (count == 0)
        return true;
    uint64_t entries = 0;
    int32_t length = 0;
    if (!vmm_->read<uint64_t>(dict + off::kDictEntries, entries) || !isPtr(entries))
        return false;
    if (!vmm_->read<int32_t>(entries + off::kArrayLength, length) ||
        length < count || length > 100000)
        return false;
    return true;
}

uint64_t Game::findGameViaStatics() const {
    // Game.Game has almost no statics, but ContentContext-style singletons have
    // shown up here before. Cheap first try: scan the static field block.
    uint64_t statics = 0;
    if (!vmm_->read<uint64_t>(gameKlass_ + off::kClassStaticFields, statics) || !isPtr(statics))
        return 0;
    uint64_t words[8]{};
    if (!vmm_->read(statics, words, sizeof(words)))
        return 0;
    for (uint64_t word : words) {
        if (looksLikeGame(word))
            return word;
    }
    return 0;
}

uint64_t Game::walkComponentArray(uint64_t array, int count) const {
    if (!isPtr(array))
        return 0;
    if (count < 1 || count > 64)
        count = 16;
    for (int i = 0; i < count; ++i) {
        uint64_t component = 0;
        if (!vmm_->read<uint64_t>(array + static_cast<uint64_t>(i) * off::kComponentStride +
                                      off::kComponentPointer,
                                  component))
            continue;
        if (uint64_t game = checkNativeComponent(component))
            return game;
    }
    return 0;
}

uint64_t Game::checkNativeComponent(uint64_t nativeComponent) const {
    if (!isPtr(nativeComponent))
        return 0;

    // A MonoBehaviour native component carries several pointers to its managed
    // object. Try the known slots, mask off tag bits, then check the managed
    // object header.
    static constexpr uint64_t kManagedOffsets[] = {
        0x28, 0x18, 0x10, 0x20, 0x30, 0x38, 0x40, 0x48, 0x50
    };
    for (uint64_t managedOffset : kManagedOffsets) {
        uint64_t raw = 0;
        if (!vmm_->read<uint64_t>(nativeComponent + managedOffset, raw))
            continue;
        const uint64_t managed = raw & ~7ULL;
        if (!isPtr(managed))
            continue;

        uint64_t header = 0;
        if (!vmm_->read<uint64_t>(managed, header))
            continue;

        if (header == gameKlass_ && looksLikeGame(managed))
            return managed;

        if (isKlassNamed(header, "UnityEntry")) {
            uint64_t game = 0;
            if (vmm_->read<uint64_t>(managed + 0x28, game) && looksLikeGame(game))
                return game;
        }

        // UnityEntry._game is also the first field for several wrappers.
        uint64_t game = 0;
        if (vmm_->read<uint64_t>(managed + 0x28, game) && looksLikeGame(game))
            return game;
    }
    return 0;
}

uint64_t Game::checkGameObject(uint64_t nativeGameObject) const {
    if (!isPtr(nativeGameObject))
        return 0;

    uint64_t components = 0, componentsAlt = 0;
    int32_t count = 0, countAlt = 0;
    vmm_->read<uint64_t>(nativeGameObject + off::kGoComponents, components);
    vmm_->read<uint64_t>(nativeGameObject + off::kGoComponentsAlt, componentsAlt);
    vmm_->read<int32_t>(nativeGameObject + off::kGoComponentCount, count);
    vmm_->read<int32_t>(nativeGameObject + off::kGoComponentCountAlt, countAlt);

    if (isPtr(components)) {
        const int n = (count > 0 && count <= 64) ? count : 16;
        if (uint64_t game = walkComponentArray(components, n))
            return game;
        if (uint64_t game = checkNativeComponent(components))
            return game;
    }
    if (isPtr(componentsAlt)) {
        int n = 16;
        if (!isPtr(components) && count > 0 && count <= 64)
            n = count;
        else if (countAlt > 0 && countAlt <= 64)
            n = countAlt;
        if (uint64_t game = walkComponentArray(componentsAlt, n))
            return game;
    }
    return 0;
}

uint64_t Game::findGameViaGom() {
    if (!isPtr(unityPlayer_))
        unityPlayer_ = vmm_->moduleBase("UnityPlayer.dll");
    if (!unityPlayer_)
        return 0;

    const uint64_t slot = unityPlayer_ + off::kUnityGameObjectManager;
    uint64_t gom = 0;
    vmm_->read<uint64_t>(slot, gom);

    auto walkList = [&](uint64_t node, int cap) -> uint64_t {
        const uint64_t start = node;
        for (int i = 0; i < cap && isPtr(node); ++i) {
            uint64_t objectA = 0, objectB = 0, next = 0;
            vmm_->read<uint64_t>(node + 0x00, objectA);
            vmm_->read<uint64_t>(node + off::kGomNodeObject, objectB);
            vmm_->read<uint64_t>(node + off::kGomNodeNext, next);

            uint64_t gameObject = 0;
            if (isPtr(objectB) && objectB != node)
                gameObject = objectB;
            else if (isPtr(objectA) && objectA != node)
                gameObject = objectA;

            if (gameObject) {
                if (uint64_t game = checkGameObject(gameObject))
                    return game;
            }
            if (!isPtr(next))
                vmm_->read<uint64_t>(node + 0x00, next);
            if (!isPtr(next) || next == start || next == node)
                break;
            node = next;
        }
        return 0;
    };

    auto walkClassic = [&](uint64_t base) -> uint64_t {
        if (!isPtr(base) && base != slot)
            return 0;
        for (uint64_t offset : { 0ULL, 0x8ULL, 0x10ULL }) {
            uint64_t node = 0;
            if (!vmm_->read<uint64_t>(base + offset, node) || !isPtr(node))
                continue;
            if (uint64_t game = walkList(node, 80))
                return game;
        }
        return 0;
    };

    if (uint64_t game = walkClassic(slot))
        return game;
    if (isPtr(gom)) {
        if (uint64_t game = walkClassic(gom))
            return game;

        // Full GameObjectManager bucket scan (same layout the working DMA
        // reader uses): buckets +0x00, mask/count +0x08, live count +0x10,
        // entries stride 0x18, object slot at +0x10.
        uint8_t head[0x28]{};
        if (vmm_->read(gom, head, sizeof(head))) {
            uint64_t buckets = 0, mask = 0;
            int32_t liveCount = 0;
            std::memcpy(&buckets, head + 0x00, 8);
            std::memcpy(&mask, head + 0x08, 8);
            std::memcpy(&liveCount, head + 0x10, 4);

            size_t entries = 0;
            if (mask && (mask & (mask + 1ULL)) == 0ULL)
                entries = static_cast<size_t>(mask) + 1ULL;
            else if (liveCount > 0)
                entries = static_cast<size_t>((std::min)(liveCount * 2, 4096));
            if (entries > 4096)
                entries = 4096;

            if (isPtr(buckets) && entries > 0) {
                std::vector<uint8_t> raw(entries * 0x18);
                if (vmm_->read(buckets, raw.data(), raw.size())) {
                    for (size_t i = 0; i < entries; ++i) {
                        const uint8_t* entry = raw.data() + i * 0x18;
                        int32_t hash = 0;
                        std::memcpy(&hash, entry, 4);
                        if (hash == -1 || hash == -2) // empty / deleted
                            continue;
                        uint64_t slotObject = 0;
                        std::memcpy(&slotObject, entry + 0x10, 8);
                        if (!isPtr(slotObject))
                            continue;
                        if (uint64_t game = checkGameObject(slotObject))
                            return game;
                    }
                }
            }
        }
    }
    return 0;
}

uint64_t Game::findGameViaSearch() const {
    // Last resort: search private heap for the Game klass pointer. Many hits
    // are fields that merely reference the class, so require the full chain.
    const uint64_t needle = gameKlass_;
    std::vector<uint64_t> hits;
    if (!vmm_->searchBytes(&needle, sizeof(needle), 3, hits, 200))
        return 0;
    for (uint64_t hit : hits) {
        if (chainValid(hit))
            return hit;
    }
    return 0;
}

uint64_t Game::findGame() {
    if (!gameKlass_)
        return 0;

    if (uint64_t game = findGameViaStatics(); game && chainValid(game))
        return game;
    if (uint64_t game = findGameViaGom(); game && chainValid(game))
        return game;

    // The whole-process search is expensive; do it at most every 10 seconds.
    const uint64_t now = GetTickCount64();
    if (now - lastSearchTick_ < 10000)
        return 0;
    lastSearchTick_ = now;
    return findGameViaSearch();
}

bool Game::ensureGame() {
    if (game_ && chainValid(game_))
        return true;

    // Discovery is expensive (GOM walk, occasional whole-process search), so
    // retry at most twice a second while the game is still in a menu.
    const uint64_t now = GetTickCount64();
    if (now - lastDiscoverTick_ < 500)
        return false;
    lastDiscoverTick_ = now;

    game_ = 0;
    game_ = findGame();
    return game_ != 0;
}

bool Game::readTransform(uint64_t character, Vec3& out) const {
    // CharacterTransformModel at +0x58 stores plain floats:
    //   X +0x10, Y +0x14, Z +0x18 (then Pitch/Yaw/Roll).
    uint64_t transform = 0;
    if (!vmm_->read<uint64_t>(character + off::kCharacterTransform, transform) ||
        !isPtr(transform))
        return false;
    Vec3 value{};
    if (!vmm_->read<float>(transform + 0x10, value.x) ||
        !vmm_->read<float>(transform + 0x14, value.y) ||
        !vmm_->read<float>(transform + 0x18, value.z))
        return false;
    if (!value.finite() || value.length() < 0.1f)
        return false;
    out = value;
    return true;
}

bool Game::readCenter(uint64_t character, Vec3& out) const {
    // BattleCharacterModel.CenterPosition: IPositionModel at +0x298.
    // IPositionModel -> IPrimitiveData<Vector3> at +0x10 -> value at +0x18.
    uint64_t model = 0;
    if (!vmm_->read<uint64_t>(character + off::kCharacterCenter, model) || !isPtr(model))
        return false;
    uint64_t data = 0;
    if (!vmm_->read<uint64_t>(model + off::kPrimitiveModelData, data) || !isPtr(data))
        return false;
    Vec3 value{};
    if (!vmm_->read<Vec3>(data + off::kPrimitiveValue, value))
        return false;
    if (!value.finite() || value.length() < 0.1f)
        return false;
    out = value;
    return true;
}

bool Game::readIsDead(uint64_t character) const {
    // IsDead: IPrimitiveModel<bool> at +0xF0 -> data +0x10 -> value +0x18.
    uint64_t model = 0;
    if (!vmm_->read<uint64_t>(character + off::kCharacterIsDead, model) || !isPtr(model))
        return false;
    uint64_t data = 0;
    if (!vmm_->read<uint64_t>(model + off::kPrimitiveModelData, data) || !isPtr(data))
        return false;
    uint8_t value = 0;
    if (!vmm_->read<uint8_t>(data + off::kPrimitiveValue, value))
        return false;
    return value != 0;
}

void Game::readActors(uint64_t world, uint64_t battle) {
    actors_.clear();
    localId_ = -1;

    // Local player: BattleEntitiesModel.Player (+0xD0) -> PlayerEntityModel.
    uint64_t player = 0, localCharacter = 0;
    if (vmm_->read<uint64_t>(battle + off::kBattleEntitiesPlayer, player) && isPtr(player)) {
        vmm_->read<int32_t>(player + off::kPlayerEntityId, localId_);
        vmm_->read<uint64_t>(player + off::kPlayerEntityServer, localCharacter);
    }

    uint64_t dict = 0;
    if (!vmm_->read<uint64_t>(world + off::kWorldBattleCharacters, dict) || !validDictionary(dict))
        return;

    int32_t count = 0;
    vmm_->read<int32_t>(dict + off::kDictCount, count);
    if (count <= 0)
        return;

    uint64_t entries = 0;
    int32_t length = 0;
    vmm_->read<uint64_t>(dict + off::kDictEntries, entries);
    vmm_->read<int32_t>(entries + off::kArrayLength, length);
    count = (std::min)({ count, length, 4096 });

    const uint64_t data = entries + off::kArrayFirst;
    for (int32_t i = 0; i < count; ++i) {
        // Dictionary<int, BattleCharacterModel> entry stride is 0x18:
        // hash, next, key, value (value at +0x10).
        uint64_t value = 0;
        if (!vmm_->read<uint64_t>(data + static_cast<uint64_t>(i) * 0x18 + 0x10, value))
            continue;
        if (!isPtr(value))
            continue;

        int32_t id = 0;
        if (!vmm_->read<int32_t>(value + off::kCharacterId, id) || id <= 0 || id > 100000)
            continue;
        if (readIsDead(value))
            continue;

        Vec3 feet{};
        if (!readTransform(value, feet) || !feet.finite())
            continue;
        if (feet.y < -1000.f || feet.y > 1000.f)
            continue;

        // ReplicatedTransform is the root position; aim at head height.
        Vec3 aim = feet;
        aim.y += aimHeight_;

        const float distance = (feet - camera_.position).length();
        if (distance > maxDistance_)
            continue;

        Actor actor{};
        actor.address = value;
        actor.id = id;
        actor.feet = feet;
        actor.aim = aim;
        actor.distance = distance;
        actor.local = (value == localCharacter) || (localId_ >= 0 && id == localId_);
        actors_.push_back(actor);
    }

    std::sort(actors_.begin(), actors_.end(),
              [](const Actor& a, const Actor& b) { return a.distance < b.distance; });
}

bool Game::Refresh() {
    if (!vmm_ || !gameAssembly_)
        return false;
    if (!ensureGame()) {
        status_ = "waiting for Game instance";
        return false;
    }

    uint64_t gameModel = 0, battleModel = 0, battle = 0, world = 0, cameraObject = 0;
    if (!vmm_->read<uint64_t>(game_ + off::kGameModel, gameModel) || !isPtr(gameModel) ||
        !vmm_->read<uint64_t>(gameModel + off::kGameModelBattleModel, battleModel) || !isPtr(battleModel) ||
        !vmm_->read<uint64_t>(battleModel + off::kBattleModelBattleEntities, battle) || !isPtr(battle) ||
        !vmm_->read<uint64_t>(battle + off::kBattleEntitiesWorld, world) || !isPtr(world)) {
        status_ = "waiting for match world";
        return false;
    }

    uint64_t dict = 0;
    if (!vmm_->read<uint64_t>(world + off::kWorldBattleCharacters, dict) || !validDictionary(dict)) {
        status_ = "world dictionary not ready";
        return false;
    }

    // EAC telemetry: GlobalModel+0x30 -> EosGlobalModel+0x3A0 -> AntiCheatModel+0x28.
    // SessionActive +0x19, SecurityViolationDetails +0x20 (System.String).
    eacInfo_.clear();
    uint64_t globalModel = 0, eosGlobal = 0, antiCheat = 0;
    if (vmm_->read<uint64_t>(gameModel + 0x30, globalModel) && isPtr(globalModel) &&
        vmm_->read<uint64_t>(globalModel + 0x3A0, eosGlobal) && isPtr(eosGlobal)) {
        uint8_t hasAntiCheat = 0;
        vmm_->read<uint8_t>(eosGlobal + 0x10, hasAntiCheat);
        if (vmm_->read<uint64_t>(eosGlobal + 0x28, antiCheat) && isPtr(antiCheat)) {
            uint8_t sessionActive = 0;
            vmm_->read<uint8_t>(antiCheat + 0x19, sessionActive);
            uint64_t details = 0;
            vmm_->read<uint64_t>(antiCheat + 0x20, details);
            const std::wstring wide = vmm_->readIl2CppString(details, 256);
            std::string text(wide.begin(), wide.end());
            if (hasAntiCheat || sessionActive || !text.empty()) {
                eacInfo_ = "has=" + std::to_string(hasAntiCheat ? 1 : 0) +
                           " session=" + std::to_string(sessionActive ? 1 : 0);
                if (!text.empty())
                    eacInfo_ += " details=" + text;
            }
        }
    }

    camera_ = {};
    // BattleCameraModel hangs off BattleModel (+0x358), not BattleEntitiesModel.
    if (vmm_->read<uint64_t>(battleModel + off::kBattleModelBattleCamera, cameraObject) &&
        isPtr(cameraObject)) {
        Vec3 position{}, forward{}, right{}, up{};
        const bool ok =
            vmm_->read<Vec3>(cameraObject + off::kCameraPosition, position) &&
            vmm_->read<Vec3>(cameraObject + off::kCameraForward, forward) &&
            vmm_->read<Vec3>(cameraObject + off::kCameraRight, right) &&
            vmm_->read<Vec3>(cameraObject + off::kCameraUp, up);
        if (ok && position.finite() && forward.finite() && right.finite() && up.finite() &&
            forward.length() > 0.5f && right.length() > 0.5f && up.length() > 0.5f) {
            camera_.position = position;
            camera_.forward = forward;
            camera_.right = right;
            camera_.up = up;
            camera_.valid = true;
        }
    }

    readActors(world, battle);

    if (!camera_.valid) {
        status_ = "camera not ready";
        return false;
    }
    status_ = "live";
    return true;
}

bool Game::worldToScreen(const Vec3& world, Vec2& screen) const {
    if (!camera_.valid || screenW_ <= 0 || screenH_ <= 0)
        return false;
    if (!world.finite() || !camera_.position.finite())
        return false;

    const Vec3 delta = world - camera_.position;
    const float x = delta.dot(camera_.right);
    const float y = delta.dot(camera_.up);
    const float z = delta.dot(camera_.forward);
    if (z < 0.04f)
        return false;

    constexpr float kDegToRad = 3.14159265358979323846f / 180.f;
    const float tanHalfFov = std::tan(cameraFov_ * kDegToRad * 0.5f);
    if (tanHalfFov < 0.001f)
        return false;

    const float aspect = static_cast<float>(screenW_) / static_cast<float>(screenH_);
    const float cx = screenW_ * 0.5f;
    const float cy = screenH_ * 0.5f;

    screen.x = cx + (x / (tanHalfFov * aspect * z)) * cx;
    screen.y = cy - (y / (tanHalfFov * z)) * cy;
    return std::isfinite(screen.x) && std::isfinite(screen.y);
}
