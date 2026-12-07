// game.h - Rob Run IL2CPP object graph, read through MemProcFS.
//
// Chain used every frame (build 27148287):
//   GameAssembly.dll
//     +0x81D4608  Game_TypeInfo slot -> Il2CppClass* of Game.Game
//   Game instance (heap object whose first qword == Game klass)
//     +0xD8  GameModel
//   GameModel
//     +0x10  BattleModel
//   BattleModel
//     +0x90  BattleEntitiesModel
//     +0x358 BattleCameraModel (shoulder lens)
//   BattleEntitiesModel
//     +0x60  WorldEntitiesModel
//     +0xD0  PlayerEntityModel (local player)
//   WorldEntitiesModel
//     +0x18  Dictionary<int, BattleCharacterModel> _battleCharacters
//   BattleCharacterModel
//     +0x38  Id               (int)
//     +0x58  Transform        (TransformModel)
//     +0xF0  IsDead           (IPrimitiveModel<bool>)
//     +0x298 CenterPosition   (IPositionModel, Vector3)
//
// IL2CPP layout reminders:
//   object          : [klass*][monitor][fields...]
//   IPrimitiveData  : value at +0x18
//   IPrimitiveModel : IPrimitiveData* at +0x10, value therefore at +0x10+0x18
//   Dictionary      : buckets +0x10, entries +0x18, count +0x20, free +0x28
//   array           : length +0x18, data +0x20
//   entry           : hash +0x00, next +0x04, key +0x08, value +0x10 (stride 0x18)
#pragma once

#include <cstdint>
#include <string>
#include <vector>

#include "wmport.h"

struct Vec3 {
    float x = 0, y = 0, z = 0;
    Vec3 operator-(const Vec3& o) const { return { x - o.x, y - o.y, z - o.z }; }
    float dot(const Vec3& o) const { return x * o.x + y * o.y + z * o.z; }
    float length() const;
    bool finite() const;
};

struct Vec2 { float x = 0, y = 0; };

struct Actor {
    uint64_t address = 0;
    int id = 0;
    Vec3 feet{};     // Transform position (character base)
    Vec3 aim{};      // CenterPosition when available, else feet + aim height
    float distance = 0;
    bool local = false;
};

struct Camera {
    Vec3 position{};
    Vec3 forward{};
    Vec3 right{};
    Vec3 up{};
    bool valid = false;
};

class Game {
public:
    bool Attach(WmPortMem& vmm);

    // Drop all cached addresses (game restarted or process changed).
    void Reset();

    // Re-reads the chain and entity list. Returns false while the game is in a
    // menu, still loading, or the object graph changed.
    bool Refresh();

    void setScreen(int width, int height) { screenW_ = width; screenH_ = height; }
    void setCameraFov(float fov) { cameraFov_ = fov; }
    void setAimHeight(float h) { aimHeight_ = h; }
    void setMaxDistance(float d) { maxDistance_ = d; }

    bool worldToScreen(const Vec3& world, Vec2& screen) const;

    const std::vector<Actor>& actors() const { return actors_; }
    const Camera& camera() const { return camera_; }
    int localId() const { return localId_; }
    const std::string& status() const { return status_; }
    const std::string& eacInfo() const { return eacInfo_; }
    uint64_t gameAddress() const { return game_; }

private:
    bool ensureGame();
    bool isKlassNamed(uint64_t klass, const char* name, const char* nameSpace = nullptr) const;
    uint64_t resolveKlass(uint64_t typeInfoRva, const char* name,
                          const char* nameSpace = nullptr) const;
    bool isGameObject(uint64_t object) const;
    bool looksLikeGame(uint64_t object) const;
    // Object -> GameModel -> BattleModel -> BattleEntitiesModel, each header
    // checked against its Il2CppClass name. Rejects klass-pointer false hits.
    bool chainValid(uint64_t object) const;
    uint64_t findGame();
    uint64_t findGameViaStatics() const;
    uint64_t findGameViaGom();
    uint64_t checkGameObject(uint64_t nativeGameObject) const;
    uint64_t checkNativeComponent(uint64_t nativeComponent) const;
    uint64_t walkComponentArray(uint64_t array, int count) const;
    uint64_t findGameViaSearch() const;

    bool validDictionary(uint64_t dict) const;
    bool readTransform(uint64_t transform, Vec3& out) const;
    bool readCenter(uint64_t character, Vec3& out) const;
    bool readIsDead(uint64_t character) const;
    void readActors(uint64_t world, uint64_t battle);

    WmPortMem* vmm_ = nullptr;
    uint64_t gameAssembly_ = 0;
    uint64_t gameKlass_ = 0;
    uint64_t game_ = 0;
    uint64_t unityPlayer_ = 0;

    Camera camera_{};
    std::vector<Actor> actors_;
    int localId_ = -1;
    int screenW_ = 0;
    int screenH_ = 0;
    float cameraFov_ = 60.f;
    float aimHeight_ = 1.5f;
    float maxDistance_ = 500.f;
    uint64_t lastSearchTick_ = 0;
    uint64_t lastDiscoverTick_ = 0;
    std::string status_ = "starting";
    std::string eacInfo_;
};
