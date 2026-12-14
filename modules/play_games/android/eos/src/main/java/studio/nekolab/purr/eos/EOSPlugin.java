package studio.nekolab.purr.eos;

import android.app.Activity;
import android.util.Log;
import android.view.View;
import org.godotengine.godot.Godot;
import org.godotengine.godot.plugin.GodotPlugin;

// Installed only alongside the developer's EOS AAR. GameActivity can be recreated.
public final class EOSPlugin extends GodotPlugin {
	public EOSPlugin(Godot godot) {
		super(godot);
	}

	@Override
	public String getPluginName() {
		return "PurrEOSAndroid";
	}

	@Override
	public View onMainCreate(Activity activity) {
		if (activity != null) {
			try {
				System.loadLibrary("EOSSDK");
				Class.forName("com.epicgames.mobile.eossdk.EOSSDK").getMethod("init", Activity.class).invoke(null, activity);
			} catch (ReflectiveOperationException | LinkageError error) {
				Log.e("PurrEOSAndroid", "Could not initialise the EOS Android SDK", error);
			}
		}
		return null;
	}
}
