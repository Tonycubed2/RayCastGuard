# RayCastGuard - Freeze and Line of Sight Crash Fix

An SKSE plugin for Skyrim Anniversary Edition 1.6.1170. It fixes one freeze and one crash in the game's physics code. No settings, nothing to set up.

## What it fixes

- **A freeze** (picture stops, music keeps playing). The game traces invisible lines ("rays") through the world, for example to find where a blood splash lands. When the end point of a ray is garbage, Skyrim walks the terrain along it and never finishes. RayCastGuard skips such a ray and answers "nothing hit".
- **A crash** at `SkyrimSE.exe+BEA89C`. When an NPC checks whether it can see someone, the game makes a short list of nearby physics objects and uses it a moment later. If one of them is removed in between (gore, ragdolls, arrows), the game reads something that is not there any more. RayCastGuard makes that check look at the live world instead of the list.

## What it does not fix

Other freezes and crashes. If your crash log does not show `BEA89C`, this may not be your problem.

## Log

`Documents\My Games\Skyrim Special Edition\SKSE\RayCastGuard.log` names every skipped ray (the first 200 of a session) and the code that asked for it.

## Requirements

SKSE64 and Address Library for SKSE Plugins. Skyrim 1.6.1170: both functions are compared with the 1.6.1170 code before they are touched. On another build they are left alone and nothing is fixed.

## Building

CommonLibSSE-NG, CMake and vcpkg (Visual Studio 2022):

```
cmake --preset vs2022-windows
cmake --build build --config Release
```

## License and copyright

Copyright (C) 2026 tonycubed2

RayCastGuard is free software: you can redistribute it and/or modify it under the terms of the GNU General Public License as published by the Free Software Foundation, either version 3 of the License, or (at your option) any later version. It is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See `LICENSE`.

It is built with CommonLibSSE NG (GPL-3.0-or-later WITH the Modding Exception AND the GPL-3.0 Linking Exception (with Corresponding Source)) and MinHook (BSD 2-Clause, `MinHook_license.txt`). The complete source code is this repository: https://github.com/Tonycubed2/RayCastGuard
