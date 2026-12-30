#pragma once

#include "core/os/mutex.h"
#include "core/templates/hash_set.h"
#include "core/templates/rid.h"
#include "core/templates/safe_refcount.h"

// Only explicitly covered, continuously redrawn targets may omit a
// colour or depth draw while its pipeline compiles. The main thread registers
// them, the render thread looks them up once per view, never per mesh.
class RenderTargetWarmup {
	inline static Mutex mutex;
	inline static HashSet<RID> targets;
	inline static SafeFlag active{ false };
	inline static SafeNumeric<uint64_t> misses{ 0 };
	inline static SafeNumeric<uint32_t> pending{ 0 };

public:
	static void set_warming(RID p_target, bool p_enabled) {
		ERR_FAIL_COND(p_target.is_null());
		MutexLock lock(mutex);
		if (p_enabled) {
			targets.insert(p_target);
		} else {
			targets.erase(p_target);
		}
		active.set_to(!targets.is_empty());
	}

	static bool is_active() { return active.is_set(); }

	static bool is_warming(RID p_target) {
		if (!active.is_set()) {
			return false;
		}
		MutexLock lock(mutex);
		return targets.has(p_target);
	}

	static void enqueued() { pending.increment(); }
	static void finished() { pending.decrement(); }
	static uint32_t get_pending() { return pending.get(); }

	static void missed() { misses.increment(); }
	static uint64_t get_misses() { return misses.get(); }
};
