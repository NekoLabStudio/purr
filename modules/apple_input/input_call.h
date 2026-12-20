#pragma once

#include "core/object/callable_mp.h"
#include "core/object/class_db.h"
#include "core/object/ref_counted.h"

inline Dictionary input_failure(const String &p_code, const String &p_message) {
	Dictionary result;
	result["ok"] = false;
	result["error"] = p_code;
	result["message"] = p_message;
	return result;
}

class AppleInputCall : public RefCounted {
	GDCLASS(AppleInputCall, RefCounted);

	static void deliver(const Ref<AppleInputCall> &p_call, const Dictionary &p_reply) {
		p_call->emit_signal(SNAME("completed"), p_reply);
	}

protected:
	static void _bind_methods() {
		ADD_SIGNAL(MethodInfo("completed", PropertyInfo(Variant::DICTIONARY, "result")));
	}

public:
	Signal signal() { return Signal(this, SNAME("completed")); }
	void finish(const Dictionary &p_result) {
		callable_mp_static(&AppleInputCall::deliver).call_deferred(Ref<AppleInputCall>(this), p_result);
	}
};
