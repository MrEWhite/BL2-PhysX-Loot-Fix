#define WIN32_LEAN_AND_MEAN
#include <windows.h>

#include "log.h"
#include "loot_fix.h"
#include "version.h"

namespace {

// Logs the running totals whenever a level load has changed them.
DWORD WINAPI Report(void*) {
  lootfix::Totals logged = {};
  lootfix::Totals previous = {};
  for (;;) {
    Sleep(2000);
    const lootfix::Totals now = lootfix::GetTotals();
    const bool settled = now.pieces == previous.pieces && now.failures == previous.failures;
    if (settled && (now.pieces != logged.pieces || now.failures != logged.failures)) {
      logfile::Write("Restored solid floors for loot on %ld more level pieces (%ld shapes, %ld refused); %ld pieces so far",
                     now.pieces - logged.pieces, now.shapes - logged.shapes, now.failures - logged.failures, now.pieces);
      logged = now;
    }
    previous = now;
  }
}

}  // namespace

BOOL WINAPI DllMain(HINSTANCE module, DWORD reason, void*) {
  if (reason == DLL_PROCESS_ATTACH) {
    DisableThreadLibraryCalls(module);
    HMODULE pinned;  // the game's code jumps here from now on, so never unload
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_PIN | GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS,
                       reinterpret_cast<LPCWSTR>(module), &pinned);
    logfile::Open(module);
    logfile::Write("BL2-PhysX-Loot-Fix " BL2_PHYSX_LOOT_FIX_VERSION_STRING);
    if (lootfix::Install()) {
      logfile::Write("Ready. Levels loaded with PhysX above Low keep solid floors for loot.");
      if (HANDLE thread = CreateThread(nullptr, 0, Report, nullptr, 0, nullptr)) {
        CloseHandle(thread);
      }
    }
  }
  return TRUE;
}
