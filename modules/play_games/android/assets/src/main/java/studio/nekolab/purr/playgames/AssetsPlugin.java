package studio.nekolab.purr.playgames;

import android.app.Activity;
import org.godotengine.godot.Dictionary;
import org.godotengine.godot.Godot;
import org.godotengine.godot.plugin.UsedByGodot;
import com.google.android.play.core.assetpacks.*;
import java.util.Collections;

public final class AssetsPlugin extends PlayTask {
	private AssetPackManager manager;
	private final AssetPackStateUpdateListener listener = state -> progress(describe(state));

	private Dictionary describe(AssetPackState state) {
		var location = manager.getPackLocation(state.name());
		var result = data("pack", state.name(), "status", state.status(), "error_code", state.errorCode(),
				"downloaded", state.bytesDownloaded(), "total", state.totalBytesToDownload(),
				"progress", state.transferProgressPercentage(), "path", location == null ? "" : location.assetsPath());
		if (location != null) {
			// Install-time content may be a byte range inside a split APK.
			var asset = manager.getAssetLocation(state.name(), state.name() + ".pck");
			if (asset == null) {
				asset = manager.getAssetLocation(state.name(), "textures/" + state.name() + ".pck");
			}
			if (asset != null) {
				result.put("file", asset.path());
				result.put("offset", asset.offset());
				result.put("size", asset.size());
			}
		}
		return result;
	}

	public AssetsPlugin(Godot godot) {
		super(godot, "PlayAssetsAndroid");
	}

	@UsedByGodot
	public void request(int id, String action, String value) {
		start(id, activity -> {
			if (manager == null) {
				manager = AssetPackManagerFactory.getInstance(activity);
				manager.registerListener(listener);
			}
			var names = Collections.singletonList(value);
			switch (action) {
				case "confirm":
					manager.showConfirmationDialog(activity).addOnCompleteListener(t -> {
						if (t.isSuccessful()) {
							finish(id, data("accepted", t.getResult() == Activity.RESULT_OK));
						} else {
							fail(id, "confirmation_failed", t.getException());
						}
					});
					break;
				case "remove":
					manager.removePack(value).addOnCompleteListener(t -> {
						if (t.isSuccessful()) {
							finish(id, data());
						} else {
							fail(id, "remove_failed", t.getException());
						}
					});
					break;
				case "cancel":
					reply(id, value, manager.cancel(names));
					break;
				default:
					var task = action.equals("fetch") ? manager.fetch(names) : manager.getPackStates(names);
					task.addOnCompleteListener(t -> {
						if (t.isSuccessful()) {
							reply(id, value, t.getResult());
						} else {
							fail(id, "pack_unavailable", t.getException());
						}
					});
			}
		});
	}

	private void reply(int id, String name, AssetPackStates states) {
		var state = states.packStates().get(name);
		if (state == null) {
			fail(id, "unknown_pack", null);
		} else {
			finish(id, describe(state));
		}
	}

	@Override public void onMainDestroy() {
		if (manager != null) {
			manager.unregisterListener(listener);
		}
		super.onMainDestroy();
	}
}
