# Changelog

## 1.0.0

First release.

- Keeps loot from falling through floors in Borderlands 2 and Borderlands: The Pre-Sequel when PhysX is
  above Low. Level pieces that the game switches to triangle collision get their solid collision shapes
  back, for loot only.
- Applies to every level. PhysX effects are unchanged.
- Supports the current Steam executables of both games; changes nothing on any other version.
- Writes `BL2-PhysX-Loot-Fix.log` next to the `.asi`.
