// Gives level pieces their solid collision shapes back, for loot only, when PhysX is above Low.
//
// With PhysX above Low, the game swaps a mesh's solid collision shapes for its bare render triangles
// if the mesh has few triangles for its size. Triangles are a thin surface, and some pieces have no
// triangles where their solid shapes provide the floor. Loot then has nothing to land on.
//
// The hook lets the game do that, then adds the solid shapes to the same actor. They are invisible
// to everything except loot: a collision mask lets only the loot channel touch them, and flags
// exclude them from ray casts, scene queries, particles, cloth and soft bodies.

#include "loot_fix.h"

#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include <cmath>
#include <cstdint>
#include <cstring>

#include "game.h"
#include "log.h"

namespace lootfix {
namespace {

// ERBCollisionChannel, the same in both games.
constexpr uint32_t kClothBit = 1u << 11;
constexpr uint32_t kPickupBit = 1u << 24;  // RBCC_WillowPickup
// Channels loot is set to collide with when it is spawned: 0, 5, 6, 9, 10, 19 and 23.
constexpr uint32_t kPickupCollidesWith = 0x00880661;

constexpr uint32_t kBlockRigidBody = 0x100;
constexpr uint32_t kActorIsStatic = 2;
constexpr float kScaleTolerance = 0.05f;  // the game's own

// PhysX 2.8 NxShapeFlag
constexpr uint32_t kLootOnlyFlags = (1u << 6)     // NX_SF_DISABLE_RAYCASTING
                                    | (1u << 10)  // NX_SF_FLUID_DISABLE_COLLISION
                                    | (1u << 14)  // NX_SF_DISABLE_SCENE_QUERIES
                                    | (1u << 16)  // NX_SF_CLOTH_DISABLE_COLLISION
                                    | (1u << 19); // NX_SF_SOFTBODY_DISABLE_COLLISION
constexpr uint32_t kClearedFlags = (1u << 8)      // NX_SF_FLUID_DRAIN
                                   | (1u << 11)   // NX_SF_FLUID_TWOWAY
                                   | (1u << 15)   // NX_SF_CLOTH_DRAIN
                                   | (1u << 17)   // NX_SF_CLOTH_TWOWAY
                                   | (1u << 18)   // NX_SF_SOFTBODY_DRAIN
                                   | (1u << 20);  // NX_SF_SOFTBODY_TWOWAY
// NxShapeCompartmentType: every fluid, cloth and soft body compartment. Not the rigid body ones,
// because loot can be simulated there.
constexpr uint32_t kIgnoredCompartments = 0xFC;

struct ShapeDesc {  // NxShapeDesc
  void* vtable;
  uint32_t type;
  float localPose[12];
  uint32_t shapeFlags;
  uint16_t group;
  uint16_t materialIndex;
  void* ccdSkeleton;
  float density;
  float mass;
  float skinWidth;
  void* userData;
  const char* name;
  uint32_t groupsMask[4];
  uint32_t nonInteractingCompartmentTypes;
};
static_assert(offsetof(ShapeDesc, shapeFlags) == 0x38);
static_assert(offsetof(ShapeDesc, materialIndex) == 0x3E);
static_assert(offsetof(ShapeDesc, groupsMask) == 0x58);
static_assert(offsetof(ShapeDesc, nonInteractingCompartmentTypes) == 0x68);

struct Vector {
  float x, y, z;
};

template <typename T>
struct Array {  // TArray
  T* data;
  int count;
  int capacity;
};

using InitBodyFn = void(__thiscall*)(uint8_t* component, int fixed);
using UsesTrianglesFn = int(__thiscall*)(uint8_t* mesh);
using GetTransformFn = void(__thiscall*)(uint8_t* component, float* matrix, Vector* scale);
using MakeShapesFn = uint8_t*(__thiscall*)(uint8_t* geometry, const Vector* scale, void* cooked, int, const wchar_t* name);
using FindMaterialFn = uint32_t(__thiscall*)(uint8_t* scene, uint8_t* material);
using CookedDataFn = void*(__thiscall*)(uint8_t* component, const Vector* scale, void* preCachedScales);
using ReallocFn = void*(__thiscall*)(void* allocator, void* old, uint32_t size, uint32_t alignment);
using CreateShapeFn = void*(__thiscall*)(void* actor, const ShapeDesc* desc);

const GameLayout* gGame = nullptr;
uint8_t* gBase = nullptr;
InitBodyFn gOriginal = nullptr;
volatile long gPieces = 0;
volatile long gShapes = 0;
volatile long gFailures = 0;

template <typename T>
T& At(void* object, uint32_t offset) {
  return *reinterpret_cast<T*>(static_cast<uint8_t*>(object) + offset);
}

template <typename T>
T Function(uint32_t rva) {
  return reinterpret_cast<T>(gBase + rva);
}

template <typename T>
T Virtual(void* object, uint32_t offset) {
  return reinterpret_cast<T>(At<void*>(At<void*>(object, 0), offset));
}

// Offsets that are the same in both games.
constexpr uint32_t kComponentOwner = 0x50;
constexpr uint32_t kComponentChannel = 0x15A;
constexpr uint32_t kComponentMesh = 0x21C;
constexpr uint32_t kActorFlags = 0xB8;
constexpr uint32_t kMeshBodySetup = 0xB0;
constexpr uint32_t kMeshUsesSimple = 0xF0;     // UseSimpleRigidBodyCollision
constexpr uint32_t kSetupGeometry = 0x48;      // AggGeom
constexpr uint32_t kSetupPreCached = 0x84;     // PreCachedPhysScale
constexpr uint32_t kSetupMaterial = 0x90;      // PhysMaterial
constexpr uint32_t kSetupShapes = 0x98;        // CollisionGeom
constexpr uint32_t kSetupShapeScales = 0xA4;   // CollisionGeomScale3D
constexpr uint32_t kEngineDefaultMaterial = 0x330;
constexpr uint32_t kWorldPhysicsScene = 0x180;
constexpr uint32_t kBodyActor = 0x60;
constexpr uint32_t kShapesBegin = 0x5C;
constexpr uint32_t kShapesEnd = 0x60;
constexpr uint32_t kActorCreateShape = 17 * 4;  // NxActor::createShape

// True if the game is about to replace this piece's solid shapes with triangles purely because of
// the PhysX setting, and loot collides with the piece.
bool LosesSolidShapes(uint8_t* component, int fixed) {
  uint8_t* mesh = At<uint8_t*>(component, kComponentMesh);
  uint8_t* owner = At<uint8_t*>(component, kComponentOwner);
  if (fixed == 0 || mesh == nullptr || owner == nullptr || (At<uint32_t>(owner, kActorFlags) & kActorIsStatic) == 0) {
    return false;
  }
  if (At<void*>(component, gGame->bodyInstance) != nullptr) {
    return false;  // already has a body
  }
  // Without this flag the piece only collides with PhysX effects, or with nothing.
  if ((At<uint32_t>(component, gGame->flags) & kBlockRigidBody) == 0) {
    return false;
  }
  const uint32_t collidesWith = At<uint32_t>(component, gGame->collidesWith);
  const uint32_t channelBit = 1u << (At<uint8_t>(component, kComponentChannel) & 31);
  if ((collidesWith & kPickupBit) == 0 && (kPickupCollidesWith & channelBit) == 0) {
    return false;
  }
  if ((collidesWith & kClothBit) != 0) {
    return false;  // keeps its solid shapes at every setting
  }
  if (At<int>(mesh, kMeshUsesSimple) == 0 || At<void*>(mesh, kMeshBodySetup) == nullptr) {
    return false;  // has no solid shapes at any setting
  }
  return Function<UsesTrianglesFn>(gGame->usesTriangles)(mesh) != 0;  // 0 when PhysX is Low
}

// Adds one element to an array the way the game does, with the game's allocator.
template <typename T>
bool Append(Array<T>* array, const T& value) {
  if (array->count >= array->capacity) {
    void* allocator = At<void*>(gBase, gGame->allocator);
    if (allocator == nullptr) {
      return false;
    }
    const int capacity = array->count + 4;
    void* data = Virtual<ReallocFn>(allocator, 8)(allocator, array->data, capacity * sizeof(T), 8);
    if (data == nullptr) {
      return false;
    }
    array->data = static_cast<T*>(data);
    array->capacity = capacity;
  }
  array->data[array->count++] = value;
  return true;
}

// The mesh's solid shapes at a scale. They are cached in its body setup, which also frees them,
// exactly as the game does when PhysX is Low.
uint8_t* SolidShapes(uint8_t* component, uint8_t* setup, const Vector& scale) {
  auto* shapes = &At<Array<uint8_t*>>(setup, kSetupShapes);
  auto* scales = &At<Array<Vector>>(setup, kSetupShapeScales);
  for (int i = 0; i < scales->count && i < shapes->count; ++i) {
    const Vector& cached = scales->data[i];
    if (std::fabs(cached.x - scale.x) < kScaleTolerance && std::fabs(cached.y - scale.y) < kScaleTolerance &&
        std::fabs(cached.z - scale.z) < kScaleTolerance) {
      return shapes->data[i];
    }
  }
  if (shapes->count != scales->count) {
    return nullptr;
  }
  void* cooked = Virtual<CookedDataFn>(component, gGame->cookedDataSlot)(component, &scale, setup + kSetupPreCached);
  uint8_t* made = Function<MakeShapesFn>(gGame->makeShapes)(setup + kSetupGeometry, &scale, cooked, 0, L"LootFix");
  if (made == nullptr) {
    return nullptr;
  }
  if (Append(scales, scale) && !Append(shapes, made)) {
    --scales->count;
  }
  return made;
}

void AddSolidShapes(uint8_t* component) {
  uint8_t* body = At<uint8_t*>(component, gGame->bodyInstance);
  void* actor = body != nullptr ? At<void*>(body, kBodyActor) : nullptr;
  if (actor == nullptr) {
    return;
  }
  uint8_t* setup = At<uint8_t*>(At<uint8_t*>(component, kComponentMesh), kMeshBodySetup);

  alignas(16) float matrix[16];
  Vector scale;
  Function<GetTransformFn>(gGame->getTransform)(component, matrix, &scale);
  uint8_t* shapes = SolidShapes(component, setup, scale);
  if (shapes == nullptr) {
    return;
  }

  uint8_t* material = At<uint8_t*>(component, gGame->materialOverride);
  if (material == nullptr) {
    material = At<uint8_t*>(setup, kSetupMaterial);
  }
  if (material == nullptr) {
    material = At<uint8_t*>(At<uint8_t*>(gBase, gGame->engine), kEngineDefaultMaterial);
  }
  uint8_t* scene = At<uint8_t*>(At<uint8_t*>(gBase, gGame->world), kWorldPhysicsScene);
  const auto materialIndex = static_cast<uint16_t>(Function<FindMaterialFn>(gGame->findMaterial)(scene, material));

  long added = 0;
  ShapeDesc** end = At<ShapeDesc**>(shapes, kShapesEnd);
  for (ShapeDesc** it = At<ShapeDesc**>(shapes, kShapesBegin); it != end; ++it) {
    // Other actors use the same description, so put back whatever is changed here.
    ShapeDesc* desc = *it;
    const uint32_t flags = desc->shapeFlags;
    const uint16_t oldMaterial = desc->materialIndex;
    const uint32_t compartments = desc->nonInteractingCompartmentTypes;
    uint32_t mask[4];
    std::memcpy(mask, desc->groupsMask, sizeof(mask));

    desc->shapeFlags = (flags & ~kClearedFlags) | kLootOnlyFlags;
    desc->materialIndex = materialIndex;
    desc->nonInteractingCompartmentTypes = compartments | kIgnoredCompartments;
    // Two shapes collide if either one's list (word 2) contains the other's channel (word 0). No
    // channel of its own and a list with only loot on it: nothing but loot can touch this shape.
    desc->groupsMask[0] = 0;
    desc->groupsMask[1] = 0;
    desc->groupsMask[2] = kPickupBit;
    desc->groupsMask[3] = 0;

    void* shape = Virtual<CreateShapeFn>(actor, kActorCreateShape)(actor, desc);

    desc->shapeFlags = flags;
    desc->materialIndex = oldMaterial;
    desc->nonInteractingCompartmentTypes = compartments;
    std::memcpy(desc->groupsMask, mask, sizeof(mask));

    if (shape != nullptr) {
      ++added;
    } else {
      InterlockedIncrement(&gFailures);
    }
  }
  if (added > 0) {
    InterlockedIncrement(&gPieces);
    InterlockedExchangeAdd(&gShapes, added);
  }
}

// Stands in for the game's function: 'this' in ecx, one stack argument removed by the callee, which
// is what __fastcall with an unused second register argument compiles to.
__attribute__((force_align_arg_pointer)) void __fastcall InitBodyHook(uint8_t* component, void*, int fixed) {
  const bool restore = LosesSolidShapes(component, fixed);
  gOriginal(component, fixed);
  if (restore) {
    AddSolidShapes(component);
  }
}

struct Signature {
  uint32_t rva;
  const char* name;
  uint8_t bytes[10];
};

bool CodeIsUnmodified() {
  const Signature signatures[] = {
      {gGame->initStaticMeshBody, "rigid body creation", {0x53, 0x8B, 0xDC, 0x83, 0xEC, 0x08, 0x83, 0xE4, 0xF0, 0x83}},
      {gGame->usesTriangles, "triangle rule", {0x55, 0x8B, 0xEC, 0x51, 0x56, 0x8B, 0xF1, 0x8B, 0x0D}},
      {gGame->getTransform, "transform", {0x55, 0x8B, 0xEC, 0xF3, 0x0F, 0x10, 0x81, 0xF4, 0x01, 0x00}},
      {gGame->makeShapes, "shape creation", {0x53, 0x8B, 0xDC, 0x83, 0xEC, 0x08, 0x83, 0xE4, 0xF0, 0x83}},
      {gGame->findMaterial, "material lookup", {0x55, 0x8B, 0xEC, 0x83, 0xEC, 0x48, 0x8B, 0x45, 0x08, 0x83}},
  };
  for (const Signature& signature : signatures) {
    // The triangle rule's tenth byte is part of a relocated address.
    const size_t length = signature.rva == gGame->usesTriangles ? 9 : 10;
    if (std::memcmp(gBase + signature.rva, signature.bytes, length) != 0) {
      logfile::Write("The game's %s code is not what this version expects (changed by another mod?)", signature.name);
      return false;
    }
  }
  return true;
}

}  // namespace

bool Install() {
  gBase = reinterpret_cast<uint8_t*>(GetModuleHandleW(nullptr));
  const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(gBase);
  const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS32*>(gBase + dos->e_lfanew);
  for (const GameLayout& game : kGames) {
    if (nt->FileHeader.TimeDateStamp == game.timestamp && nt->OptionalHeader.SizeOfImage == game.sizeOfImage) {
      gGame = &game;
    }
  }
  if (gGame == nullptr) {
    logfile::Write("Unknown game version (timestamp %08lX, image size %lX). Nothing was changed.",
                   static_cast<unsigned long>(nt->FileHeader.TimeDateStamp),
                   static_cast<unsigned long>(nt->OptionalHeader.SizeOfImage));
    return false;
  }
  logfile::Write("Game: %s", gGame->name);
  if (!CodeIsUnmodified()) {
    logfile::Write("Nothing was changed.");
    return false;
  }

  // push ebx / mov ebx, esp / sub esp, 8: six bytes that can run from anywhere.
  constexpr size_t kStolen = 6;
  uint8_t* target = gBase + gGame->initStaticMeshBody;
  auto* trampoline = static_cast<uint8_t*>(VirtualAlloc(nullptr, 32, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE));
  if (trampoline == nullptr) {
    logfile::Write("Out of memory. Nothing was changed.");
    return false;
  }
  const auto jump = [](uint8_t* from, const void* to) {
    from[0] = 0xE9;
    const int32_t distance = static_cast<int32_t>(reinterpret_cast<intptr_t>(to) - reinterpret_cast<intptr_t>(from + 5));
    std::memcpy(from + 1, &distance, sizeof(distance));
  };
  std::memcpy(trampoline, target, kStolen);
  jump(trampoline + kStolen, target + kStolen);
  DWORD protection;
  VirtualProtect(trampoline, 32, PAGE_EXECUTE_READ, &protection);
  gOriginal = reinterpret_cast<InitBodyFn>(trampoline);

  if (!VirtualProtect(target, kStolen, PAGE_EXECUTE_READWRITE, &protection)) {
    logfile::Write("Could not write to the game's code (error %lu). Nothing was changed.", GetLastError());
    return false;
  }
  jump(target, reinterpret_cast<const void*>(&InitBodyHook));
  target[5] = 0x90;
  VirtualProtect(target, kStolen, protection, &protection);
  FlushInstructionCache(GetCurrentProcess(), target, kStolen);
  return true;
}

Totals GetTotals() { return {gPieces, gShapes, gFailures}; }

}  // namespace lootfix
