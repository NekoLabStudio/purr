#include "app_watcher.h"

#include "purr.h"
#include "playfab.h"
#include "epic_online_services.h"

#include "scene/main/scene_tree.h"
#include "scene/main/window.h"

bool PurrAppWatcher::added = false;

void PurrAppWatcher::ensure() {
	SceneTree *tree = SceneTree::get_singleton();
	if (added || tree == nullptr || tree->get_root() == nullptr) {
		return;
	}
	added = true;
	PurrAppWatcher *watcher = memnew(PurrAppWatcher);
	watcher->set_process_internal(true);
	watcher->set_process_mode(PROCESS_MODE_ALWAYS);
	tree->get_root()->call_deferred(SNAME("add_child"), watcher, false, INTERNAL_MODE_BACK);
}

void PurrAppWatcher::_notification(int p_what) {
	switch (p_what) {
		case NOTIFICATION_INTERNAL_PROCESS:
			EpicOnlineServices::get_singleton()->tick();
			PlayFab::get_singleton()->tick();
			elapsed += get_process_delta_time();
			if (elapsed < 30.0 && !Purr::get_singleton()->retry_due()) {
				break;
			}
			[[fallthrough]];
		case NOTIFICATION_APPLICATION_RESUMED:
		case NOTIFICATION_APPLICATION_FOCUS_IN:
			elapsed = 0;
			Purr::get_singleton()->sync();
			break;
		case NOTIFICATION_APPLICATION_PAUSED:
		case NOTIFICATION_APPLICATION_FOCUS_OUT:
		case NOTIFICATION_WM_CLOSE_REQUEST:
			Purr::get_singleton()->sync();
			break;
		case NOTIFICATION_PREDELETE:
			added = false;
			break;
	}
}
