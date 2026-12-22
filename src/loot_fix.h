#pragma once

namespace lootfix {

// Checks that the running executable is a supported build and hooks it. Changes nothing otherwise.
// Returns whether the hook is in place.
bool Install();

struct Totals {
  long pieces;    // level pieces that got their solid shapes back
  long shapes;    // shapes added to them
  long failures;  // shapes PhysX refused
};
Totals GetTotals();

}  // namespace lootfix
