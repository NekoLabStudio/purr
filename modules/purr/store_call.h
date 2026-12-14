#pragma once

#include "core/object/class_db.h"
#include "core/object/ref_counted.h"

// Each native transaction gets its own signal, including concurrent purchases.
class StoreCall : public RefCounted {
	GDCLASS(StoreCall, RefCounted);

protected:
	static void _bind_methods() {
		ADD_SIGNAL(MethodInfo("completed", PropertyInfo(Variant::DICTIONARY, "result")));
	}

public:
	static void finish(const Dictionary &p_result, const Ref<StoreCall> &p_call) {
		p_call->emit_signal(SNAME("completed"), p_result);
	}
};
