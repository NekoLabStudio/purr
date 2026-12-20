#include "register_types.h"
#include "background_tasks.h"
#include "notifications.h"
#include "core/config/engine.h"

void notifications_start(Notifications *p_instance);
void notifications_stop();

static Notifications *notifications = nullptr;

void initialize_notifications_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		GDREGISTER_INTERNAL_CLASS(NotificationCall);
		GDREGISTER_ABSTRACT_CLASS(Notifications);
		notifications = memnew(Notifications);
		Engine::get_singleton()->add_singleton(Engine::Singleton("Notifications", notifications));
		notifications_start(notifications);
		BackgroundTasks::start();
	}
}

void uninitialize_notifications_module(ModuleInitializationLevel p_level) {
	if (p_level == MODULE_INITIALIZATION_LEVEL_SCENE) {
		BackgroundTasks::stop();
		notifications_stop();
		memdelete(notifications);
		notifications = nullptr;
	}
}

void Notifications::_bind_methods() {
	ClassDB::bind_method(D_METHOD("is_available"), &Notifications::is_available);
	ClassDB::bind_method(D_METHOD("supports_alerts"), &Notifications::supports_alerts);
	ClassDB::bind_method(D_METHOD("supports_location_triggers"), &Notifications::supports_location_triggers);
	ClassDB::bind_method(D_METHOD("supports_badge_updates"), &Notifications::supports_badge_updates);
	ClassDB::bind_method(D_METHOD("is_foreground_presentation_enabled"), &Notifications::is_foreground_presentation_enabled);
	ClassDB::bind_method(D_METHOD("set_foreground_presentation_enabled", "enabled"), &Notifications::set_foreground_presentation_enabled);
	ClassDB::bind_method(D_METHOD("get_settings"), &Notifications::get_settings);
	ClassDB::bind_method(D_METHOD("request_permission"), &Notifications::request_permission);
	ClassDB::bind_method(D_METHOD("schedule", "id", "content", "trigger"), &Notifications::schedule);
	ClassDB::bind_method(D_METHOD("get_pending"), &Notifications::get_pending);
	ClassDB::bind_method(D_METHOD("get_delivered"), &Notifications::get_delivered);
	ClassDB::bind_method(D_METHOD("cancel", "ids"), &Notifications::cancel);
	ClassDB::bind_method(D_METHOD("remove_delivered", "ids"), &Notifications::remove_delivered);
	ClassDB::bind_method(D_METHOD("set_categories", "categories"), &Notifications::set_categories);
	ClassDB::bind_method(D_METHOD("set_badge", "count"), &Notifications::set_badge);
	ClassDB::bind_method(D_METHOD("register_remote"), &Notifications::register_remote);
	ClassDB::bind_method(D_METHOD("take_events"), &Notifications::take_events);
	ADD_PROPERTY(PropertyInfo(Variant::BOOL, "foreground_presentation_enabled"), "set_foreground_presentation_enabled", "is_foreground_presentation_enabled");
	ADD_SIGNAL(MethodInfo("events_available"));
	BIND_ENUM_CONSTANT(AUTHORIZATION_UNDETERMINED);
	BIND_ENUM_CONSTANT(AUTHORIZATION_DENIED);
	BIND_ENUM_CONSTANT(AUTHORIZATION_GRANTED);
	BIND_ENUM_CONSTANT(AUTHORIZATION_PROVISIONAL);
	BIND_ENUM_CONSTANT(AUTHORIZATION_EPHEMERAL);
}
