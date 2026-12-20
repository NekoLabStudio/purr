package studio.nekolab.purr.playgames;

import android.app.Activity;
import org.godotengine.godot.Dictionary;
import org.godotengine.godot.Godot;
import org.godotengine.godot.plugin.UsedByGodot;
import android.content.res.Configuration;
import android.content.pm.PackageManager;
import android.view.InputDevice;
import android.os.Build;
import java.util.ArrayList;

public final class DevicePlugin extends PlayTask {

	public DevicePlugin(Godot godot) {
		super(godot, "AndroidDeviceInfo");
	}

	@Override
	@SuppressWarnings("deprecation") // Display access before API 30.
	public android.view.View onMainCreate(Activity activity) {
		if (activity == null || (activity.getResources().getConfiguration().uiMode & Configuration.UI_MODE_TYPE_MASK)
				!= Configuration.UI_MODE_TYPE_TELEVISION) {
			return null;
		}
		try {
			var metadata = activity.getPackageManager().getApplicationInfo(activity.getPackageName(), PackageManager.GET_META_DATA).metaData;
			var display = Build.VERSION.SDK_INT >= 30 ? activity.getDisplay() : activity.getWindowManager().getDefaultDisplay();
			if (metadata == null || display == null) {
				return null;
			}
			var window = activity.getWindow();
			if (Build.VERSION.SDK_INT >= 30 && display.isMinimalPostProcessingSupported()
					&& metadata.getBoolean("studio.nekolab.purr.TV_LOW_LATENCY")) {
				window.setPreferMinimalPostProcessing(true);
			}
			int height = metadata.getInt("studio.nekolab.purr.TV_HEIGHT", 0);
			if (height != 0) {
				android.view.Display.Mode preferred = null;
				for (var mode : display.getSupportedModes()) {
					if (mode.getPhysicalHeight() == height && mode.getPhysicalWidth() == height * 16 / 9
							&& (preferred == null || mode.getRefreshRate() > preferred.getRefreshRate())) {
						preferred = mode;
					}
				}
				if (preferred != null) {
					var params = window.getAttributes();
					params.preferredDisplayModeId = preferred.getModeId();
					window.setAttributes(params);
				}
			}
		} catch (PackageManager.NameNotFoundException ignored) {
			// Keep the system display mode.
		}
		return null;
	}

	@SuppressWarnings("deprecation") // WindowManager and HDR capabilities for older Android versions.
	@UsedByGodot
	public void request(int id, String action, String value) {
		start(id, activity -> {
			var config = activity.getResources().getConfiguration();
			var packages = activity.getPackageManager();
			boolean store = false;
			try {
				store = packages.getApplicationInfo("com.android.vending", 0).enabled;
			} catch (PackageManager.NameNotFoundException ignored) {}
			boolean remote = false;
			int controllers = 0;
			for (int deviceId : InputDevice.getDeviceIds()) {
				var device = InputDevice.getDevice(deviceId);
				if (device == null || device.isVirtual()) {
					continue;
				}
				if (device.supportsSource(InputDevice.SOURCE_GAMEPAD)) {
					controllers++;
				} else if (device.supportsSource(InputDevice.SOURCE_DPAD)) {
					remote = true;
				}
			}
			var display = Build.VERSION.SDK_INT >= 30 ? activity.getDisplay() : activity.getWindowManager().getDefaultDisplay();
			if (display == null) {
				fail(id, "display_unavailable", null);
				return;
			}
			boolean hdr = Build.VERSION.SDK_INT >= 34 ? display.getMode().getSupportedHdrTypes().length > 0
					: display.getHdrCapabilities().getSupportedHdrTypes().length > 0;
			ArrayList<Dictionary> modes = new ArrayList<>();
			for (var mode : display.getSupportedModes()) {
				modes.add(data("width", mode.getPhysicalWidth(), "height", mode.getPhysicalHeight(), "hz", mode.getRefreshRate()));
			}
			finish(id, data("tv", (config.uiMode & Configuration.UI_MODE_TYPE_MASK) == Configuration.UI_MODE_TYPE_TELEVISION,
					"pc", packages.hasSystemFeature("com.google.android.play.feature.HPE_EXPERIENCE"),
					"touch", packages.hasSystemFeature(PackageManager.FEATURE_TOUCHSCREEN), "play_store", store,
					"controllers", controllers, "dpad", remote, "font_scale", config.fontScale, "modes", modes.toArray(),
					"hdr", hdr, "refresh_rate", display.getRefreshRate(),
					"animations", Build.VERSION.SDK_INT < 26 || android.animation.ValueAnimator.areAnimatorsEnabled(),
					"contrast", Build.VERSION.SDK_INT >= 34 ? activity.getSystemService(android.app.UiModeManager.class).getContrast() : null,
					"touch_exploration", activity.getSystemService(android.view.accessibility.AccessibilityManager.class).isTouchExplorationEnabled(),
					"low_latency", Build.VERSION.SDK_INT >= 30 && display.isMinimalPostProcessingSupported(),
					"low_memory", activity.getSystemService(android.app.ActivityManager.class).isLowRamDevice()));
		});
	}

}
