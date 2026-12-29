RayCastGuard 2
==============

Targets: Skyrim AE 1.6.1170 (Address Library). Requires: SKSE, Address Library for SKSE Plugins.

What it fixes
-------------
A freeze (game stays open, music keeps playing, picture stops). Seen 2026-11-18 00:44 near Fort Amol:
a background thread got stuck forever in Havok's terrain ray cast (AE id 60796), and the main thread
waited for it. The ray came from a Papyrus PlayImpactEffect call (blood impact set from
"dD - Enhanced Blood Main.esp") on an NPC. Its start was the NPC's position, but its end point was
garbage (about 1e24). Tracing a ray that long across the terrain grid never ends.

Every world ray cast is now checked first (AE ids 61400 hkpWorld::castRay and 77860 bhkWorld::PickObject).
A ray with a start or end that is not a number or is absurdly far away (over 100000 Havok units, about
7 million game units) is skipped and reported as "no hit", the same as a ray that hits nothing.

Each skip is written to Documents\My Games\Skyrim Special Edition\SKSE\RayCastGuard.log with the caller.

Safety
------
Each function is checked byte for byte before it is touched; on any other game build it is left alone.

1.0.1
-----
bhkWorld::PickObject works out the ray's end point itself (start + direction) whenever a direction is set,
so the end point a caller leaves in the data can be stale. 1.0.0 judged that stale value and wrongly
skipped good picks. The check now works out the end point exactly the way the game does.

2
-
Crash 2026-12-29 01:00:10 at SkyrimSE.exe+BEA89C (Havok ray caster reading a broad-phase entry that was not a
real body). The ray was fine: an NPC's line-of-sight check to the player. That check makes a short list of the
physics objects near the ray (a broad-phase cache), lets go of the physics world's lock, and then traces up to
three rays with that list. If another thread takes a body out of the world in between (Maximum Carnage gore,
ragdolls, projectiles), the list points at entries that no longer exist and the game crashes.
Every pick that comes with such a list now runs without it, on the live physics world under the pick's own
lock - the game's normal path for every other pick. Same hits, never from an outdated list.
Logged as "PickObject with a broad-phase cache: run on the live broad phase instead (N so far ...)".
