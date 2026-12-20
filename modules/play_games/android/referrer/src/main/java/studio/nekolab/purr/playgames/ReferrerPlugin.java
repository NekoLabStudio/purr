package studio.nekolab.purr.playgames;

import android.app.Activity;
import org.godotengine.godot.Dictionary;
import org.godotengine.godot.Godot;
import org.godotengine.godot.plugin.UsedByGodot;
import com.android.installreferrer.api.InstallReferrerClient;
import com.android.installreferrer.api.InstallReferrerStateListener;

public final class ReferrerPlugin extends PlayTask {
	private InstallReferrerClient current;

	public ReferrerPlugin(Godot godot) {
		super(godot, "PlayReferrerAndroid");
	}

	@UsedByGodot
	public void request(int id, String action, String value) {
		start(id, activity -> {
			if (current != null) {
				fail(id, "busy", null);
				return;
			}
			var client = InstallReferrerClient.newBuilder(activity).build();
			current = client;
			client.startConnection(new InstallReferrerStateListener() {
				@Override public void onInstallReferrerSetupFinished(int code) {
					if (current != client) {
						return;
					}
					try {
						if (code != InstallReferrerClient.InstallReferrerResponse.OK) {
							fail(id, "referrer_unavailable", null);
							return;
						}
						var details = client.getInstallReferrer();
						finish(id, data("referrer", details.getInstallReferrer(), "click_time", details.getReferrerClickTimestampSeconds(),
								"install_time", details.getInstallBeginTimestampSeconds(), "version", details.getInstallVersion(),
								"instant", details.getGooglePlayInstantParam()));
					} catch (Exception e) {
						fail(id, "referrer_failed", e);
					} finally {
						close();
					}
				}

				@Override public void onInstallReferrerServiceDisconnected() {
					if (current == client) {
						close();
						fail(id, "disconnected", null);
					}
				}
			});
		});
	}

	private void close() {
		if (current != null) {
			var client = current;
			current = null;
			client.endConnection();
		}
	}

	@Override public void onMainDestroy() {
		close();
		super.onMainDestroy();
	}
}
