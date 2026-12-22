// What the mod needs to know about each supported executable: where a few functions and globals
// are, and which offsets differ between the two games. All addresses are relative to the module.

#pragma once

#include <cstdint>

struct GameLayout {
  const char* name;
  uint32_t timestamp;    // PE header, identifies the exact build
  uint32_t sizeOfImage;

  // Functions
  uint32_t initStaticMeshBody;  // UStaticMeshComponent: create the rigid body  (this, bFixed)
  uint32_t usesTriangles;       // UStaticMesh: collide with render triangles?  (this) -> int
  uint32_t getTransform;        // UPrimitiveComponent: matrix and scale        (this, matrix*, scale*)
  uint32_t makeShapes;          // FKAggregateGeom: shapes for a scale          (this, scale*, cooked, bool, name)
  uint32_t findMaterial;        // FRBPhysScene: physical material -> index     (this, material) -> uint16

  // Globals (pointers)
  uint32_t engine;
  uint32_t world;
  uint32_t allocator;

  // Offsets inside UStaticMeshComponent
  uint32_t flags;             // BlockRigidBody is 0x100
  uint32_t collidesWith;      // RBCollideWithChannels
  uint32_t materialOverride;  // PhysMaterialOverride
  uint32_t bodyInstance;
  uint32_t cookedDataSlot;    // vtable offset: cooked collision data for a scale
};

constexpr GameLayout kGames[] = {
    {"Borderlands 2", 0x62E434E8, 0x1B36000,
     0x715150, 0x690A30, 0x2378F0, 0x711220, 0x7344F0,
     0x16AA844, 0x16AE044, 0x15F29A4,
     0x164, 0x17C, 0x180, 0x184, 0x1DC},
    {"Borderlands: The Pre-Sequel", 0x62E32B7F, 0x1A1E000,
     0x657F90, 0x5D7130, 0x212E10, 0x6540C0, 0x670D70,
     0x1586398, 0x15899A4, 0x14D2444,
     0x168, 0x180, 0x184, 0x188, 0x1B0},
};
