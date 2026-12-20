#include "register_types.h"

#include "services.h"
#include "core/config/engine.h"
#include "core/object/callable_mp.h"

#include <atomic>

namespace {
SystemDialogs *dialogs = nullptr;
Keychain *keychain = nullptr;
std::atomic_bool running = false;

void complete(const Ref<SystemServiceCall> &p_call, const Dictionary &p_result) {
	p_call->emit_signal(SNAME("completed"), p_result);
}
} // namespace

void SystemServiceCall::finish(const Dictionary &p_result) {
	if (running) {
		callable_mp_static(&complete).call_deferred(Ref<SystemServiceCall>(this), p_result);
	}
}

Dictionary SystemServiceCall::failure(const String &p_code, const String &p_message) {
	Dictionary reply;
	reply["ok"] = false;
	reply["error"] = p_code;
	reply["message"] = p_message;
	return reply;
}

Signal SystemServiceCall::fail(const String &p_code, const String &p_message) {
	Ref<SystemServiceCall> call;
	call.instantiate();
	call->finish(failure(p_code, p_message));
	return call->signal();
}

void initialize_apple_services_module(ModuleInitializationLevel p_level) {
	if (p_level != MODULE_INITIALIZATION_LEVEL_SCENE) {
		return;
	}
	GDREGISTER_INTERNAL_CLASS(SystemServiceCall);
	GDREGISTER_ABSTRACT_CLASS(Keychain);
	GDREGISTER_ABSTRACT_CLASS(SystemDialogs);
	running = true;
	dialogs = memnew(SystemDialogs);
	keychain = memnew(Keychain);
	Engine::get_singleton()->add_singleton(Engine::Singleton("SystemDialogs", dialogs));
	Engine::get_singleton()->add_singleton(Engine::Singleton("Keychain", keychain));
}

void uninitialize_apple_services_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		running = false;
		memdelete(dialogs);
		memdelete(keychain);
	}
}
