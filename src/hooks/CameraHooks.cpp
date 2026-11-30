#include "main.h"
#include "hooks/CameraHooks.h"

#include <atomic>
#include <cstdint>
#include <mutex>

namespace
{
	struct HandBrakeSwingSettings
	{
		void* vtbl;
		uint32_t HandBrakeInputEnvelopeRef;
		float SpringConstant;
		float MinLateralSkidSpeed;
		float MaxLateralSkidSpeed;
		float SwingSpeedAtMaxSkidSpeed;
	};

	constexpr uint32_t kDefaultFollowVehCamHash = 0x623275c3; // joaat("DEFAULT_FOLLOW_VEHICLE_CAMERA")
	constexpr uint32_t kHandBrakeSwingHash = 0xdcba20d2;      // case-sensitive joaat("HandBrakeSwingSettings")

	std::atomic<bool> g_done{ false };
	std::mutex g_mutex;
	uint16_t* g_bucketCountPtr = nullptr;
	uintptr_t* g_bucketsPtr = nullptr;
	ULONGLONG g_firstSeenTick = 0;

	uintptr_t find_camera_meta(uintptr_t buckets, uint16_t bucketCount, uint32_t hash)
	{
		if (!buckets || bucketCount == 0)
			return 0;
		uintptr_t node = *reinterpret_cast<const uintptr_t*>(buckets + static_cast<size_t>(hash % bucketCount) * 8);
		while (node)
		{
			if (*reinterpret_cast<const uint32_t*>(node) == hash)
				return *reinterpret_cast<const uintptr_t*>(node + 8);
			node = *reinterpret_cast<const uintptr_t*>(node + 0x10);
		}
		return 0;
	}

	ptrdiff_t find_handbrake_offset(uintptr_t meta, uintptr_t vtblAddr)
	{
		using GetStructFn = void* (*)(void*);
		const auto* vtbl = reinterpret_cast<const uintptr_t*>(vtblAddr);
		const auto getStruct = reinterpret_cast<GetStructFn>(vtbl[7]);
		if (!getStruct)
			return -1;

		void* ps = getStruct(reinterpret_cast<void*>(meta));
		if (!ps)
			return -1;

		const auto psAddr = reinterpret_cast<uintptr_t>(ps);
		const auto membersPtr = *reinterpret_cast<const uintptr_t*>(psAddr + 0x30);
		const auto memberCount = *reinterpret_cast<const uint16_t*>(psAddr + 0x38);
		if (!membersPtr || memberCount == 0 || memberCount > 256)
			return -1;

		const auto* members = reinterpret_cast<const uintptr_t*>(membersPtr);
		for (uint16_t i = 0; i < memberCount; ++i)
		{
			const uintptr_t member = members[i];
			if (!member)
				continue;
			const uintptr_t defn = *reinterpret_cast<const uintptr_t*>(member + 8);
			if (!defn)
				continue;
			const uint32_t hash = *reinterpret_cast<const uint32_t*>(defn);
			if (hash == kHandBrakeSwingHash)
				return static_cast<ptrdiff_t>(*reinterpret_cast<const uint64_t*>(defn + 8));
		}
		return -1;
	}
}

namespace camerahooks
{
	void install()
	{
		if (!config::get_value<bool>("camera", "disableHandbrakeSwing", true))
		{
			g_done.store(true, std::memory_order_release);
			logger::write("info", "camera: disableHandbrakeSwing=false; leaving handbrake camera alone");
			return;
		}

		if (!IsEnhanced())
		{
			g_done.store(true, std::memory_order_release);
			logger::write("info", "camera: disableHandbrakeSwing currently supports GTA V Enhanced only");
			return;
		}

		auto addr = memory::scan(
			"0f b7 0d ? ? ? ? 85 c9 0f 84 ? ? ? ? 48 8b 1d ? ? ? ? 31 ff b8 63 1c 9e d7 31 d2 f7 f1 48 8b 04 d3");
		if (addr.address == 0)
		{
			g_done.store(true, std::memory_order_release);
			logger::write("info", "camera: metadata map pattern not found");
			return;
		}

		g_bucketCountPtr = addr.add(3).rip().as<uint16_t*>();
		g_bucketsPtr = addr.add(18).rip().as<uintptr_t*>();
		logger::write("info", "camera: armed handbrake swing patch (pattern @0x%llx)",
			static_cast<unsigned long long>(addr.address - memory::base()));
	}

	void tick()
	{
		if (g_done.load(std::memory_order_acquire) || !g_bucketCountPtr || !g_bucketsPtr)
			return;

		std::unique_lock<std::mutex> lock(g_mutex, std::try_to_lock);
		if (!lock.owns_lock() || g_done.load(std::memory_order_relaxed))
			return;

		const uint16_t bucketCount = *g_bucketCountPtr;
		const uintptr_t buckets = *g_bucketsPtr;
		if (bucketCount == 0 || !buckets)
			return;

		const uintptr_t defaultMeta = find_camera_meta(buckets, bucketCount, kDefaultFollowVehCamHash);
		if (!defaultMeta)
			return;

		// Wait 1s after DEFAULT_FOLLOW_VEHICLE_CAMERA first appears so cameras.ymt
		// finishes inserting every follow-vehicle camera entry before we walk the map.
		const ULONGLONG now = ::GetTickCount64();
		if (g_firstSeenTick == 0)
		{
			g_firstSeenTick = now;
			return;
		}
		if (now - g_firstSeenTick < 1000)
			return;

		const uintptr_t followVtbl = *reinterpret_cast<const uintptr_t*>(defaultMeta);
		const ptrdiff_t hbOffset = find_handbrake_offset(defaultMeta, followVtbl);
		if (hbOffset <= 0)
		{
			g_done.store(true, std::memory_order_release);
			logger::write("info", "camera: HandBrakeSwingSettings offset not found");
			return;
		}

		int patched = 0;
		for (uint16_t i = 0; i < bucketCount; ++i)
		{
			uintptr_t node = *reinterpret_cast<const uintptr_t*>(buckets + static_cast<size_t>(i) * 8);
			while (node)
			{
				const uintptr_t meta = *reinterpret_cast<const uintptr_t*>(node + 8);
				if (meta && *reinterpret_cast<const uintptr_t*>(meta) == followVtbl)
				{
					auto* hb = reinterpret_cast<HandBrakeSwingSettings*>(meta + hbOffset);
					hb->SpringConstant = 0.0f;
					hb->MinLateralSkidSpeed = 0.0f;
					hb->MaxLateralSkidSpeed = 0.0f;
					hb->SwingSpeedAtMaxSkidSpeed = 0.0f;
					++patched;
				}
				node = *reinterpret_cast<const uintptr_t*>(node + 0x10);
			}
		}

		g_done.store(true, std::memory_order_release);
		logger::write("info", "camera: disabled handbrake swing on %d follow-vehicle camera(s) (offset=0x%llx)",
			patched, static_cast<unsigned long long>(hbOffset));
	}
}
