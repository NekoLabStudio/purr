package studio.nekolab.purr.playgames;

import android.app.Activity;
import org.godotengine.godot.Dictionary;
import org.godotengine.godot.Godot;
import org.godotengine.godot.plugin.UsedByGodot;
import com.google.android.play.core.appupdate.*;
import com.google.android.play.core.install.InstallStateUpdatedListener;
import com.google.android.play.core.install.model.AppUpdateType;

public final class UpdatesPlugin extends PlayTask {
	private AppUpdateManager manager;
	private final InstallStateUpdatedListener listener = state -> progress(data("status", state.installStatus(),
			"downloaded", state.bytesDownloaded(), "total", state.totalBytesToDownload(), "error_code", state.installErrorCode()));

	public UpdatesPlugin(Godot godot) {
		super(godot, "PlayUpdatesAndroid");
	}

	@UsedByGodot
	public void request(int id, String action, String value) {
		start(id, activity -> {
			if (manager == null) {
				manager = AppUpdateManagerFactory.create(activity);
				manager.registerListener(listener);
			}
			if (action.equals("complete")) {
				manager.completeUpdate().addOnCompleteListener(t -> {
					if (t.isSuccessful()) {
						finish(id, data());
					} else {
						fail(id, "completion_failed", t.getException());
					}
				});
				return;
			}
			manager.getAppUpdateInfo().addOnCompleteListener(t -> {
				if (!t.isSuccessful()) {
					fail(id, "update_unavailable", t.getException());
					return;
				}
				var info = t.getResult();
				if (action.equals("check")) {
					finish(id, data("availability", info.updateAvailability(), "version", info.availableVersionCode(),
							"priority", info.updatePriority(), "days", info.clientVersionStalenessDays(),
							"status", info.installStatus(), "immediate", info.isUpdateTypeAllowed(AppUpdateType.IMMEDIATE),
							"flexible", info.isUpdateTypeAllowed(AppUpdateType.FLEXIBLE)));
					return;
				}
				int type = action.equals("immediate") ? AppUpdateType.IMMEDIATE : AppUpdateType.FLEXIBLE;
				if (!info.isUpdateTypeAllowed(type) || activity.isDestroyed()) {
					fail(id, "update_unavailable", null);
					return;
				}
				manager.startUpdateFlow(info, activity, AppUpdateOptions.newBuilder(type).build()).addOnCompleteListener(flow -> {
					if (flow.isSuccessful() && flow.getResult() == Activity.RESULT_OK) {
						finish(id, data());
					} else {
						fail(id, flow.isSuccessful() && flow.getResult() == Activity.RESULT_CANCELED ? "cancelled" : "update_failed", flow.getException());
					}
				});
			});
		});
	}

	@Override public void onMainDestroy() {
		if (manager != null) {
			manager.unregisterListener(listener);
		}
		super.onMainDestroy();
	}
}
