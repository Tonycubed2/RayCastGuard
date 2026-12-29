// RayCastGuard 2
// Built against CommonLibSSE-NG for Skyrim AE 1.6.1170 (Address Library). AE only.
//
// Freeze 2026-11-18 00:44:03 near Fort Amol (The Watcher capture independent_emergency_20261118_004411_709_1):
// the main thread waited forever for a background thread that was stuck in an endless loop inside Havok's
// terrain ray cast (AE id 60796+0x550: "while (x >= (float)i) i++", stepping the ray across the terrain grid).
// The ray came from a Papyrus PlayImpactEffect call (impact set 4B039F76 from "dD - Enhanced Blood Main.esp")
// on an NPC: its start was the NPC's position (1275, -293, -135 in Havok units), but its end point was garbage
// (1.1e24, ..., 4.5e14). A ray that long never finishes walking the terrain grid, so the game froze.
//
// What this plugin does: every world ray cast is checked before it runs, at the two entry points the game uses
//      AE id 61400  hkpWorld::castRay(input, collector)
//      AE id 77860  bhkWorld::PickObject(pickData)
// A ray whose start or end is not a finite number, or lies more than 100000 Havok units (7 million game units,
// far beyond any worldspace) from the origin, is skipped and reported as "no hit" - the same result a ray that
// hits nothing gives. Every skip is written to RayCastGuard.log with the caller.
//
// 1.0.1: bhkWorld::PickObject does not use rayInput.to as given: when bhkPickData::ray (+0x90) is not zero
// (any axis above 0.001) it sets to = from + ray itself (AE id 77860+0x122..0x152), so the "to" a caller leaves
// in the struct can be stale. 1.0.0 judged that stale value and skipped good picks (about 200 in a few
// minutes). The pick check now works out the end point exactly the way the game does before judging it.
//
// 2: crash 2026-12-29 01:00:10 (HaemarsShameExterior01, big fight with Maximum Carnage gore on background threads):
// SkyrimSE.exe+BEA89C (id 64640+0x7C, movaps xmm4,[rcx+0x20]) read the transform of a broad-phase "body" that was
// not a body (shape 0x100, transform pointer into another DLL's code). The ray itself was fine (an NPC's line of
// sight to the player, id 37768). That line-of-sight check builds an AABB cache of the broad phase (37768+0x435,
// hkp3AxisSweep vtable +0xE0) under one world lock, lets the lock go (37768+0x453), and only then runs up to three
// picks with that cache (bhkPickData +0xA0; 77860+0x1CA/+0x2BB pass it to the ray caster 64637, which takes node
// numbers from the cache, 64689+0x11F, and reads the live node array with them, 64689+0x96E). When another thread
// removes a body from the world in that gap, the cache holds node numbers that no longer exist and the cast reads
// past the end of the node array. 2 runs such picks without the cache: the game's own path for picks that have
// none (77860+0x219, hkpWorld::castRay 61400, the same ray caster with no cache) reads the live broad phase under
// the pick's world lock, so the result is the same hits, just never from a stale list.

#include <Windows.h>
#include <MinHook.h>
#include <atomic>
#include <cmath>
#include <intrin.h>

SKSEPluginInfo(
	.Version = REL::Version{ 2, 0, 0, 0 },
	.Name = "RayCastGuard"sv,
	.Author = "tonycubed2"sv,
	.StructCompatibility = SKSE::StructCompatibility::Independent,
	.RuntimeCompatibility = SKSE::VersionIndependence::AddressLibrary)

namespace logger = SKSE::log;

namespace
{
	constexpr float kLimit = 100000.0f;  // Havok units (1 Havok unit = about 70 game units)

	using CastRay_t = void (*)(void*, const float*, void*);  // hkpWorld*, const hkpWorldRayCastInput*, hkpRayHitCollector*
	using Pick_t = bool (*)(void*, char*);                    // bhkWorld*, bhkPickData*
	CastRay_t g_castRay = nullptr;
	Pick_t    g_pick = nullptr;

	std::atomic<std::uint32_t> g_skips{ 0 };
	std::atomic<std::uint32_t> g_cacheDrops{ 0 };

	bool ReadRay(const float* a_input, float (&a_out)[8])
	{
		__try {
			for (int i = 0; i < 8; ++i) {
				a_out[i] = a_input[i];
			}
			return true;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return false;
		}
	}

	// hkpWorldRayCastInput: from (x,y,z,w) at +00, to (x,y,z,w) at +10
	bool RayIsSane(const float* a_input)
	{
		float v[8];
		if (!a_input || !ReadRay(a_input, v)) {
			return true;  // nothing to judge: let the game handle it as before
		}
		for (const int i : { 0, 1, 2, 4, 5, 6 }) {
			if (!std::isfinite(v[i]) || std::fabs(v[i]) > kLimit) {
				return false;
			}
		}
		return true;
	}

	std::string ModuleOf(const void* a_address)
	{
		HMODULE mod = nullptr;
		if (!GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
				static_cast<LPCWSTR>(a_address), &mod) || !mod) {
			return std::format("{:X}", reinterpret_cast<std::uintptr_t>(a_address));
		}
		char path[MAX_PATH]{};
		GetModuleFileNameA(mod, path, MAX_PATH);
		std::string_view s{ path };
		if (const auto slash = s.find_last_of("\\/"); slash != std::string_view::npos) {
			s.remove_prefix(slash + 1);
		}
		return std::format("{}+{:X}", s, reinterpret_cast<std::uintptr_t>(a_address) - reinterpret_cast<std::uintptr_t>(mod));
	}

	void LogSkip(const char* a_where, const float* a_input, const void* a_caller)
	{
		const auto n = g_skips.fetch_add(1) + 1;
		if (n > 200) {
			return;
		}
		float v[8]{};
		ReadRay(a_input, v);
		logger::warn("Skip #{}: {} ray from ({:.6g}, {:.6g}, {:.6g}) to ({:.6g}, {:.6g}, {:.6g}) is broken - skipped as \"no hit\" "
		             "(the game would have frozen tracing it); called from {}",
			n, a_where, v[0], v[1], v[2], v[4], v[5], v[6], ModuleOf(a_caller));
	}

	// id 61400
	void CastRayHook(void* a_world, const float* a_input, void* a_collector)
	{
		if (!RayIsSane(a_input)) {
			LogSkip("hkpWorld::castRay", a_input, _ReturnAddress());
			return;  // the collector stays empty = no hit
		}
		g_castRay(a_world, a_input, a_collector);
	}

	void ClearPickResult(char* a_pick)
	{
		__try {
			*reinterpret_cast<float*>(a_pick + 0x40) = 1.0f;                       // rayOutput.hitFraction: 1 = no hit
			*reinterpret_cast<std::uint64_t*>(a_pick + 0x44) = ~std::uint64_t{ 0 };  // rayOutput.shapeKeys: none
			*reinterpret_cast<void**>(a_pick + 0x80) = nullptr;                    // rayOutput.rootCollidable: none
		} __except (EXCEPTION_EXECUTE_HANDLER) {
		}
	}

	// bhkPickData: rayInput.from +00, rayInput.to +10, ray +90. The game's own rule (id 77860+0x122):
	// if any of ray.x/y/z is more than 0.001 away from 0 (or not a number), to = from + ray.
	bool EffectivePick(const char* a_pick, float (&a_ray)[8])
	{
		__try {
			const auto f = reinterpret_cast<const float*>(a_pick);
			const auto d = reinterpret_cast<const float*>(a_pick + 0x90);
			const bool useRay = !(std::fabs(d[0]) <= 0.001f && std::fabs(d[1]) <= 0.001f && std::fabs(d[2]) <= 0.001f);
			for (int i = 0; i < 4; ++i) {
				a_ray[i] = f[i];
				a_ray[4 + i] = useRay ? f[i] + d[i] : f[4 + i];
			}
			return true;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return false;
		}
	}

	// bhkPickData +0xA0: the caller's hkpBroadPhaseAabbCache (null for most picks)
	void* TakeCache(char* a_pick)
	{
		__try {
			auto& slot = *reinterpret_cast<void**>(a_pick + 0xA0);
			void* cache = slot;
			slot = nullptr;
			return cache;
		} __except (EXCEPTION_EXECUTE_HANDLER) {
			return nullptr;
		}
	}

	void PutCache(char* a_pick, void* a_cache)
	{
		__try {
			*reinterpret_cast<void**>(a_pick + 0xA0) = a_cache;  // the caller frees its own cache; give it back as it was
		} __except (EXCEPTION_EXECUTE_HANDLER) {
		}
	}

	void LogCacheDrop(const void* a_caller)
	{
		const auto n = g_cacheDrops.fetch_add(1) + 1;
		if (n == 1 || n == 10 || n == 100 || n == 1000 || n % 10000 == 0) {
			logger::info("bhkWorld::PickObject with a broad-phase cache: run on the live broad phase instead ({} so far; this one from {})",
				n, ModuleOf(a_caller));
		}
	}

	// id 77860
	bool PickHook(void* a_world, char* a_pick)
	{
		float ray[8];
		if (a_pick && EffectivePick(a_pick, ray) && !RayIsSane(ray)) {
			LogSkip("bhkWorld::PickObject", ray, _ReturnAddress());
			ClearPickResult(a_pick);
			return false;
		}
		void* const cache = a_pick ? TakeCache(a_pick) : nullptr;
		if (!cache) {
			return g_pick(a_world, a_pick);
		}
		LogCacheDrop(_ReturnAddress());
		const bool hit = g_pick(a_world, a_pick);
		PutCache(a_pick, cache);
		return hit;
	}

	bool Matches(std::uintptr_t a_addr, std::initializer_list<std::uint8_t> a_bytes)
	{
		auto p = reinterpret_cast<const std::uint8_t*>(a_addr);
		for (const auto b : a_bytes) {
			if (*p++ != b) {
				return false;
			}
		}
		return true;
	}

	template <class T>
	void Hook(std::uintptr_t a_target, T a_detour, T* a_original, const char* a_name)
	{
		const auto target = reinterpret_cast<LPVOID>(a_target);
		const bool ok = MH_CreateHook(target, reinterpret_cast<LPVOID>(a_detour), reinterpret_cast<LPVOID*>(a_original)) == MH_OK &&
		                MH_EnableHook(target) == MH_OK;
		logger::info("{}: {}", a_name, ok ? "guarded" : "NOT hooked");
	}

	void Install()
	{
		const auto init = MH_Initialize();
		if (init != MH_OK && init != MH_ERROR_ALREADY_INITIALIZED) {
			logger::error("MinHook init failed ({}); nothing installed", static_cast<int>(init));
			return;
		}
		const auto a61400 = REL::ID(61400).address();
		const auto a77860 = REL::ID(77860).address();
		// mov [rsp+8],rbx ; mov [rsp+10h],rsi ; push rdi ; sub rsp,90h
		if (Matches(a61400, { 0x48, 0x89, 0x5C, 0x24, 0x08, 0x48, 0x89, 0x74, 0x24, 0x10, 0x57, 0x48, 0x81, 0xEC, 0x90, 0x00 })) {
			Hook(a61400, &CastRayHook, &g_castRay, "id 61400 hkpWorld::castRay");
		} else {
			logger::warn("id 61400 does not look as expected - left alone");
		}
		// mov rax,rsp ; push rdi ; push r12 ; push r13 ; push r14 ; push r15 ; sub rsp,0B0h
		if (Matches(a77860, { 0x48, 0x8B, 0xC4, 0x57, 0x41, 0x54, 0x41, 0x55, 0x41, 0x56, 0x41, 0x57, 0x48, 0x81, 0xEC, 0xB0 })) {
			Hook(a77860, &PickHook, &g_pick, "id 77860 bhkWorld::PickObject");
		} else {
			logger::warn("id 77860 does not look as expected - left alone");
		}
	}
}

SKSEPluginLoad(const SKSE::LoadInterface* a_skse)
{
	SKSE::Init(a_skse);
	logger::info("RayCastGuard 2 loading; game runtime {}", REL::Module::get().version().string());
	if (!REL::Module::IsAE()) {
		logger::error("This build is for Skyrim AE only; nothing installed");
		return true;
	}
	Install();
	logger::info("Loaded");
	return true;
}
