# BL2 PhysX Loot Fix

**Stops loot falling through floors in Borderlands 2 and The Pre-Sequel when PhysX is set above Low.**

**AI disclosure:** this mod (code and documentation) was written with Claude, an AI model made by
Anthropic, and tested in both games by the author.

With PhysX on Medium or High, weapons, ammo, shields and other loot fall through the floor in some
places, such as Sanctuary's fast travel room. On Low they do not. This mod keeps the floors solid for
loot at every setting. PhysX effects are untouched, and it applies to every level in the game.

## Requirements

- Steam version of either game, latest update.
- An ASI loader in `Binaries\Win32`, for example [Ultimate ASI Loader](https://github.com/ThirteenAG/Ultimate-ASI-Loader)
  installed as `dinput8.dll`.

No other mod is needed. It does not touch Direct3D, PhysX or CUDA, so it does not interfere with
bl2-bridge, BL2-FXAA-DOF-Fix, DXVK or ReShade.

## Install

Copy `BL2-PhysX-Loot-Fix.asi` next to your other `.asi` files, usually in `Binaries\Win32`. To
uninstall, delete it and `BL2-PhysX-Loot-Fix.log`.

## Checking that it works

`BL2-PhysX-Loot-Fix.log` is written next to the `.asi` on every launch:

```
Game: Borderlands 2
Ready. Levels loaded with PhysX above Low keep solid floors for loot.
Restored solid floors for loot on 1933 more level pieces (4212 shapes, 0 refused); 1933 pieces so far
```

The last line appears after each level load; the numbers depend on the level. On a game
version the mod does not know, it says so and changes nothing.

## What causes it

Most level pieces come with solid collision shapes: invisible convex blocks that approximate the
piece. On Low the game uses those for physics. Above Low, it uses a piece's visible triangles instead
whenever the piece has fewer than 250 triangles per cubic metre, so that debris and cloth follow the
visible surface.

That is most large pieces, and it fails for some. The building around Sanctuary's fast travel room is
one: its solid shapes include a floor slab about 1.9 metres thick, but its triangles have no floor
there. The floor you see is a separate piece with no physics collision at all. So on Low loot lands on
the slab, and above Low there is nothing under it.

## What the mod changes

The game still builds the triangle collision. The mod then adds the solid shapes back to the same
piece, set up so that only loot can touch them:

- their collision mask lists only the loot channel;
- they are excluded from ray casts, scene queries, particles, cloth and soft bodies.

Pieces that do not block physics objects, or that loot does not collide with, are left alone, as are
pieces that have no solid shapes on Low either. Loot therefore rests where it rests on Low.

The extra shapes take some memory, about what they take on Low.

## Known limits

- Only loot is covered. Other physics objects behave as before.
- Loot that falls through on Low as well is a different problem and is not changed.
- Changing the PhysX setting affects levels loaded afterwards.

## How it hooks

It redirects one function in the game's code, the one that creates the physics body of a static mesh,
after checking the executable's build and the bytes it relies on. On any other executable, or if
another mod has already changed that code, it logs that and changes nothing. See `src/loot_fix.cpp`.

## Building

CMake 3.15 or later and 32-bit MinGW-w64. From Linux:

```
cmake -B build -DCMAKE_TOOLCHAIN_FILE=cmake/mingw-i686.cmake -DCMAKE_BUILD_TYPE=Release
cmake --build build
```

The output is `build/BL2-PhysX-Loot-Fix.asi`. Builds are reproducible: the same source and compiler
give a byte-identical `.asi`. Visual Studio is not supported, because the hook uses GCC attributes.

GitHub Actions builds every push to `main`, every pull request and every `v*` tag (workflow
`.github/workflows/build.yml`) and attaches the package to the run as a downloadable artifact.

## Tests

`tests/run.sh <folder>` runs the mod against the games' own code under Wine: it maps each executable
into a test process without starting it, calls the game's function on made-up level pieces, and
checks what reaches PhysX through recording stand-ins. It needs your own copies of the two
executables as `<folder>/bl2/game.exe` and `<folder>/tps/game.exe`.

## Source layout

| File | Contents |
|---|---|
| `src/dllmain.cpp` | Entry point and the log line after each level load |
| `src/loot_fix.h`, `.cpp` | The hook and the loot-only shapes |
| `src/game.h` | Addresses and offsets for each supported executable |
| `src/log.h`, `.cpp` | The log file |
| `src/version.h`, `version.rc` | Version number and file properties |
| `tests/` | The test above |

## Licence

GPL-3.0. See `LICENSE`.
