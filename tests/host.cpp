// Runs the mod against the real game code: maps the game's own executable into this process
// (without starting it), makes it look like the process's main module, loads the ASI, and calls the
// game's rigid body function on made-up level pieces. PhysX itself is replaced by recording stand-ins.
//
//   host.exe <game.exe> <bl2|tps> <image base, hex> <mod.asi>
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

struct Game {
  uint32_t init, engine, world, malloc_, convexFactory, scene, compartment, newBody;
  uint32_t level, flags, collides, material, body, cooked;
};
const Game kBl2 = {0x715150, 0x16AA844, 0x16AE044, 0x15F29A4, 0x16AE064, 0x6CB480, 0x6CB4A0, 0x729180, 0x540, 0x164, 0x17C, 0x180, 0x184, 0x1DC};
const Game kTps = {0x657F90, 0x1586398, 0x15899A4, 0x14D2444, 0x15899C4, 0x614FC0, 0x614FE0, 0x666F20, 0x530, 0x168, 0x180, 0x184, 0x188, 0x1B0};
Game g;
uint8_t* base;
int failures = 0;
#define CHECK(c) do { if (!(c)) { ++failures; printf("  FAILED line %d: %s\n", __LINE__, #c); } } while (0)

template <typename T> T& At(void* p, uint32_t o) { return *reinterpret_cast<T*>(static_cast<uint8_t*>(p) + o); }
uint8_t* Obj(size_t n) { return static_cast<uint8_t*>(calloc(1, n)); }

void Trap() { printf("  unexpected virtual call from %p\n", __builtin_return_address(0)); fflush(stdout); ExitProcess(3); }
void** Vtable() { void** v = new void*[512]; for (int i = 0; i < 512; ++i) v[i] = (void*)&Trap; return v; }

// --- stand-ins ---
struct Seen { bool create; uint32_t type, flags, mask[4], compartments; uint16_t material; float pos[3]; float extra[3]; };
std::vector<Seen> seen;
bool refuse = false;
Seen Read(bool create, uint8_t* d) {
  Seen s{create, At<uint32_t>(d, 4), At<uint32_t>(d, 0x38), {}, At<uint32_t>(d, 0x68), At<uint16_t>(d, 0x3E), {}, {}};
  memcpy(s.mask, d + 0x58, 16); memcpy(s.pos, d + 0x2C, 12); memcpy(s.extra, d + 0x6C, 12);
  return s;
}
void* __fastcall ActorCreateShape(void*, void*, uint8_t* desc) { seen.push_back(Read(true, desc)); return refuse ? nullptr : (void*)1; }
uint8_t* gActor;
void* __fastcall SceneCreateActor(void*, void*, uint8_t* desc) {
  // NxActorDesc::shapes, an NxArray: first shape
  uint8_t** first = nullptr;
  for (uint32_t o = 0; o < 0xC0; o += 4) {  // find the array: begin/end pointers 4 apart
    uint32_t b = At<uint32_t>(desc, o), e = At<uint32_t>(desc, o + 4);
    if (b > 0x10000 && e == b + 4) { first = (uint8_t**)b; break; }
  }
  if (first) seen.push_back(Read(false, *first)); else printf("  no shapes in actor description\n");
  gActor = Obj(0x40); void** v = Vtable(); v[17] = (void*)&ActorCreateShape; At<void**>(gActor, 0) = v;
  return gActor;
}
void* gScene;
void* __fastcall GetScene(void*) { return gScene; }
void* __fastcall GetCompartment(void*) { return nullptr; }
void* __fastcall NewBody(void*, void*, int) { return Obj(0x200); }  // needs the script system otherwise
int mallocs = 0;
void* __fastcall GMalloc(void*, void*, uint32_t n, uint32_t) { ++mallocs; return malloc(n); }
void* __fastcall GRealloc(void*, void*, void* p, uint32_t n, uint32_t) { return realloc(p, n); }
void __fastcall GFree(void*, void*, void* p) { free(p); }
int convexMade = 0, cookedAsked = 0;
void* __fastcall CreateConvexMesh(void*, void*, void*) { ++convexMade; uint8_t* m = Obj(0x40); At<void**>(m, 0) = Vtable(); return m; }
uint8_t* gCooked;
void* __fastcall CookedData(void*, void*, float*, void*) { ++cookedAsked; return gCooked; }

void Jump(uint32_t rva, void* to) {
  uint8_t* p = base + rva; p[0] = 0xE9; int32_t d = (uint8_t*)to - (p + 5); memcpy(p + 1, &d, 4);
}

bool Map(const char* path, uint32_t wanted) {
  FILE* f = fopen(path, "rb"); if (!f) return false;
  fseek(f, 0, SEEK_END); long n = ftell(f); rewind(f); std::vector<uint8_t> file(n); fread(file.data(), 1, n, f); fclose(f);
  auto* nt = (IMAGE_NT_HEADERS32*)(file.data() + ((IMAGE_DOS_HEADER*)file.data())->e_lfanew);
  base = (uint8_t*)VirtualAlloc((void*)wanted, nt->OptionalHeader.SizeOfImage, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
  if (!base) { printf("cannot map at %x: %lu\n", wanted, GetLastError()); return false; }
  memcpy(base, file.data(), nt->OptionalHeader.SizeOfHeaders);
  auto* s = IMAGE_FIRST_SECTION(nt);
  for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i)
    memcpy(base + s[i].VirtualAddress, file.data() + s[i].PointerToRawData, s[i].SizeOfRawData);
  const uint32_t delta = (uint32_t)base - nt->OptionalHeader.ImageBase;
  auto& r = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
  if (delta) for (uint32_t o = 0; o < r.Size;) {
    auto* b = (IMAGE_BASE_RELOCATION*)(base + r.VirtualAddress + o); if (!b->SizeOfBlock) break;
    auto* e = (uint16_t*)(b + 1);
    for (uint32_t k = 0; k < (b->SizeOfBlock - 8) / 2; ++k) if (e[k] >> 12 == 3) At<uint32_t>(base, b->VirtualAddress + (e[k] & 0xFFF)) += delta;
    o += b->SizeOfBlock;
  }
  auto* imp = (IMAGE_IMPORT_DESCRIPTOR*)(base + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
  int ok = 0, missing = 0;
  for (; imp->Name; ++imp) {
    const char* dll = (char*)(base + imp->Name);
    HMODULE m = (!strnicmp(dll, "msvc", 4) || !strnicmp(dll, "kernel32", 8)) ? LoadLibraryA(dll) : nullptr;
    auto* name = (IMAGE_THUNK_DATA32*)(base + (imp->OriginalFirstThunk ? imp->OriginalFirstThunk : imp->FirstThunk));
    auto* at = (IMAGE_THUNK_DATA32*)(base + imp->FirstThunk);
    for (; name->u1.AddressOfData; ++name, ++at) {
      FARPROC p = nullptr;
      if (m) p = (name->u1.Ordinal & 0x80000000) ? GetProcAddress(m, (char*)(name->u1.Ordinal & 0xFFFF)) : GetProcAddress(m, (char*)(base + name->u1.AddressOfData + 2));
      p ? ++ok : ++missing; at->u1.Function = (DWORD)(p ? (void*)p : (void*)&Trap);
    }
  }
  printf("mapped at %p, %d imports resolved, %d trapped\n", base, ok, missing);
  return true;
}

// --- made-up level pieces ---
uint8_t *engine, *world, *defaultMaterial, *sceneObj, *setup, *mesh, *owner, *component;
void Box(float* e, float x, float y, float z, float sx, float sy, float sz) {
  memset(e, 0, 0x50); e[0] = e[5] = e[10] = e[15] = 1; e[12] = x; e[13] = y; e[14] = z; e[16] = sx; e[17] = sy; e[18] = sz;
}
void Piece(int boxes, int hulls, float sz) {
  setup = Obj(0x200); mesh = Obj(0x200); owner = Obj(0x400); component = Obj(0x400);
  At<void**>(component, 0) = Vtable(); At<void***>(component, 0)[g.cooked / 4] = (void**)&CookedData;
  At<void*>(component, 0x50) = owner; At<uint32_t>(owner, 0xB8) = 2;
  At<float>(owner, 0x78) = At<float>(owner, 0x7C) = At<float>(owner, 0x80) = At<float>(owner, 0x84) = 1;
  for (int i = 0; i < 4; ++i) At<float>(component, 0x1F4 + 4 * i) = 1;
  At<float>(component, 0x200) = sz;
  At<uint32_t>(component, g.flags) = 0x100;
  At<uint32_t>(component, g.collides) = 0x01000001;  // Default and WillowPickup
  At<void*>(component, 0x21C) = mesh;
  At<void*>(mesh, 0xB0) = setup; At<int>(mesh, 0xF0) = 1;
  At<float>(mesh, 0xC0) = At<float>(mesh, 0xC4) = At<float>(mesh, 0xC8) = 500; At<float>(mesh, 0xCC) = 900;
  // LOD 0 with a triangle count, and a cached triangle mesh for this scale
  uint8_t* lod = Obj(0x400); void** lods = new void*[1]{lod}; At<void*>(mesh, 0x3C) = lods; At<int>(mesh, 0x40) = 1;
  float* scale = new float[3]{1, 1, sz}; At<void*>(mesh, 0xDC) = scale; At<int>(mesh, 0xE0) = 1;
  uint8_t* tri = Obj(0x40); void** tris = new void*[1]{tri}; At<void*>(mesh, 0xD0) = tris; At<int>(mesh, 0xD4) = 1;
  if (boxes) { float* b = (float*)Obj(0x50 * boxes); for (int i = 0; i < boxes; ++i) Box(b + 20 * i, 100 * i, 0, -50, 200, 200, 100);
    At<void*>(setup, 0x48 + 0xC) = b; At<int>(setup, 0x48 + 0x10) = boxes; }
  gCooked = Obj(12); if (hulls) { At<void*>(gCooked, 0) = Obj(12 * hulls); At<int>(gCooked, 4) = hulls; }
}
using Init = void(__thiscall*)(void*, int);
void Run(const char* what, int fixed = 1) {
  printf("- %s\n", what); fflush(stdout); seen.clear(); convexMade = cookedAsked = 0;
  uint32_t before, after;
  Init f = (Init)(base + g.init);
  __asm__ volatile("movl %%esp,%0" : "=r"(before)); f(component, fixed); __asm__ volatile("movl %%esp,%0" : "=r"(after));
  CHECK(before == after);
}

LONG CALLBACK OnCrash(EXCEPTION_POINTERS* e) {
  if (e->ExceptionRecord->ExceptionCode != 0xC0000005) return EXCEPTION_CONTINUE_SEARCH;
  printf("  CRASH at game+%lX, stack:", e->ContextRecord->Eip - (uint32_t)base);
  for (uint32_t* s = (uint32_t*)e->ContextRecord->Esp, n = 0; n < 400; ++n) if (s[n] - ((uint32_t)base + 0x1000) < 0x1200000) printf(" %X", s[n] - (uint32_t)base + 0x400000);
  printf("\n"); ExitProcess(4);
}

int main(int argc, char** argv) {
  AddVectoredExceptionHandler(1, OnCrash);
  setvbuf(stdout, nullptr, _IONBF, 0);
  g = strcmp(argv[2], "bl2") ? kTps : kBl2;
  if (!Map(argv[1], strtoul(argv[3], nullptr, 16))) return 2;
  uint8_t* peb; __asm__("movl %%fs:0x30,%0" : "=r"(peb)); void* realBase = At<void*>(peb, 8); At<void*>(peb, 8) = base;
  if (argc > 5) base[g.init] = 0xE9;  // pretend another mod is already there
  HMODULE mod = LoadLibraryA(argv[4]); At<void*>(peb, 8) = realBase;
  if (!mod) { printf("LoadLibrary failed %lu\n", GetLastError()); return 2; }
  if (argc > 5) { Sleep(100); return 0; }

  engine = Obj(0x1000); world = Obj(0x1000); sceneObj = Obj(0x1000); defaultMaterial = Obj(0x200);
  At<void*>(base, g.engine) = engine; At<void*>(base, g.world) = world;
  At<void*>(engine, 0x330) = defaultMaterial; At<int>(engine, g.level) = 2;
  At<void*>(world, 0x180) = sceneObj;
  uint8_t* allocator = Obj(16); void** av = Vtable(); av[1] = (void*)&GMalloc; av[2] = (void*)&GRealloc; av[3] = (void*)&GFree;
  At<void**>(allocator, 0) = av; At<void*>(base, g.malloc_) = allocator;
  uint8_t* factory = Obj(16); void** fv = Vtable(); fv[6] = (void*)&CreateConvexMesh; At<void**>(factory, 0) = fv; At<void*>(base, g.convexFactory) = factory;
  gScene = Obj(16); void** sv = Vtable(); sv[7] = (void*)&SceneCreateActor; At<void**>(gScene, 0) = sv;
  Jump(g.scene, (void*)&GetScene); Jump(g.compartment, (void*)&GetCompartment); Jump(g.newBody, (void*)&NewBody);
  // material lookup table: default material -> 7
  At<uint32_t>(defaultMaterial, 0x20) = 0; At<uint32_t>(defaultMaterial, 0x2C) = 0x1234; At<uint32_t>(defaultMaterial, 0x30) = 0;
  uint32_t* entry = new uint32_t[5]{0x1234, 0, 7, 0xFFFFFFFF, 0}; int* bucket = new int[1]{0};
  At<void*>(sceneObj, 0) = entry; At<void*>(sceneObj, 0x34) = bucket; At<int>(sceneObj, 0x38) = 1;

  auto lootOnly = [&](const Seen& s) {
    CHECK(s.create); CHECK(s.mask[0] == 0 && s.mask[1] == 0 && s.mask[2] == 0x01000000 && s.mask[3] == 0);
    CHECK((s.flags & 0x94440) == 0x94440);  // no ray casts, queries, fluid, cloth or soft bodies
    CHECK((s.flags & 0x168900) == 0); CHECK(s.compartments == 0xFC); CHECK(s.material == 7);
  };

  Piece(3, 0, 1); Run("PhysX High, 3 boxes: triangles plus 3 loot-only shapes");
  CHECK(seen.size() == 4); if (seen.size() == 4) { CHECK(!seen[0].create && seen[0].type == 6 && seen[0].mask[0] == 1 && seen[0].mask[2] == 0x01000001 && seen[0].material == 7);
    for (int i = 1; i < 4; ++i) { lootOnly(seen[i]); CHECK(seen[i].type == 2); printf("    box centre %.3f %.3f %.3f half size %.3f %.3f %.3f flags %x\n", seen[i].pos[0], seen[i].pos[1], seen[i].pos[2], seen[i].extra[0], seen[i].extra[1], seen[i].extra[2], seen[i].flags); } }
  CHECK(cookedAsked == 1);
  uint8_t* cache = At<uint8_t**>(setup, 0x98)[0]; CHECK(At<int>(setup, 0x9C) == 1 && At<int>(setup, 0xA8) == 1);
  { uint8_t* d = *At<uint8_t**>(cache, 0x5C); Seen s = Read(true, d); CHECK(s.flags == 0x120008 && s.compartments == 0 && s.mask[2] == 0 && s.material == 0); }

  At<void*>(component, g.body) = nullptr; Run("same mesh again: shapes come from the cache");
  CHECK(seen.size() == 4); CHECK(cookedAsked == 0); CHECK(At<int>(setup, 0x9C) == 1);

  Run("piece that already has a body: nothing happens"); CHECK(seen.empty());

  Piece(0, 5, 1.5f); Run("5 convex hulls at a stretched scale");
  CHECK(seen.size() == 6); CHECK(convexMade == 5); for (size_t i = 1; i < seen.size(); ++i) { lootOnly(seen[i]); CHECK(seen[i].type == 5); }

  for (int k = 0; k < 6; ++k) { At<void*>(component, g.body) = nullptr; float s = 2.f + k; At<float>(component, 0x200) = s; At<float*>(mesh, 0xDC)[2] = s; Run("another scale (cache grows)"); CHECK(seen.size() == 6); CHECK(At<int>(setup, 0x9C) == k + 2 && At<int>(setup, 0xA8) == k + 2); }

  Piece(2, 0, 1); refuse = true; Run("PhysX refuses the shapes"); refuse = false; CHECK(seen.size() == 3);

  Piece(2, 0, 1); At<uint32_t>(component, g.collides) = 0x800 >> 11; Run("collides with Default only; loot lists Default itself"); CHECK(seen.size() == 3);
  Piece(2, 0, 1); At<uint32_t>(component, g.collides) = 1; At<uint8_t>(component, 0x15A) = 1; Run("channel Nothing, no loot: left alone"); CHECK(seen.size() == 1);
  Piece(2, 0, 1); At<uint32_t>(component, g.flags) = 0; At<uint32_t>(component, g.flags == 0x164 ? 0x228 : 0x22C) = g.flags == 0x164 ? 0x80 : 0x100; Run("effects-only piece: left alone"); CHECK(seen.size() == 1);
  Piece(2, 0, 1); At<int>(mesh, 0xF0) = 0; Run("mesh that always uses triangles: left alone"); CHECK(seen.size() == 1);
  Piece(2, 0, 1); At<void*>(mesh, 0xB0) = nullptr; At<int>(mesh, 0xF0) = 0; Run("mesh without solid shapes: left alone"); CHECK(seen.size() == 1);
  Piece(2, 0, 1); At<uint32_t>(component, g.flags) = 0; Run("no collision at all"); CHECK(seen.empty());
  Sleep(4500);
  printf(failures ? "%d FAILED\n" : "all passed\n", failures);
  return failures != 0;
}
