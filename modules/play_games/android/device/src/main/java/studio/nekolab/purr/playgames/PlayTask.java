package studio.nekolab.purr.playgames;

import android.app.Activity;
import org.godotengine.godot.Dictionary;
import org.godotengine.godot.Godot;
import org.godotengine.godot.plugin.GodotPlugin;
import org.godotengine.godot.plugin.SignalInfo;
import java.util.Arrays;
import java.util.HashSet;
import java.util.Set;

// SDK listeners run on the main looper. Godot queues signals onto its render thread.
abstract class PlayTask extends GodotPlugin {
	private final String name;
	private final Set<Integer> pending = new HashSet<>();
	private boolean destroyed;

	PlayTask(Godot godot, String name) {
		super(godot);
		this.name = name;
	}

	@Override public String getPluginName() { return name; }

	@Override
	public Set<SignalInfo> getPluginSignals() {
		return new HashSet<>(Arrays.asList(new SignalInfo("finished", Integer.class, Dictionary.class),
				new SignalInfo("progress", Dictionary.class)));
	}

	interface Operation { void run(Activity activity) throws Exception; }

	void start(int id, Operation operation) {
		runOnHostThread(() -> {
			pending.add(id);
			Activity activity = getActivity();
			if (destroyed || activity == null || activity.isFinishing()) {
				fail(id, "unavailable", null);
				return;
			}
			try {
				operation.run(activity);
			} catch (Exception e) {
				fail(id, "invalid_request", e);
			}
		});
	}

	static Dictionary data(Object... pairs) {
		Dictionary result = new Dictionary();
		for (int i = 0; i < pairs.length; i += 2) {
			if (pairs[i+1] != null) {
				result.put((String) pairs[i], pairs[i+1]);
			}
		}
		return result;
	}

	void fail(int id, String code, Exception e) {
		if (pending.remove(id)) {
			emitSignal("finished", id, data("ok", false, "error", code, "message", e == null ? code : e.toString()));
		}
	}

	void finish(int id, Dictionary result) {
		if (pending.remove(id)) {
			result.put("ok", true);
			emitSignal("finished", id, result);
		}
	}

	void progress(Dictionary state) {
		if (!destroyed) {
			emitSignal("progress", state);
		}
	}

	@Override
	public void onMainDestroy() {
		destroyed = true;
		for (int id : new HashSet<>(pending)) {
			fail(id, "cancelled", null);
		}
	}
}
