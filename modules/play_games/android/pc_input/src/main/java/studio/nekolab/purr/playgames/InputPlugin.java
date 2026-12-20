package studio.nekolab.purr.playgames;

import org.godotengine.godot.Dictionary;
import org.godotengine.godot.Godot;
import org.godotengine.godot.plugin.UsedByGodot;
import com.google.android.libraries.play.games.inputmapping.Input;
import com.google.android.libraries.play.games.inputmapping.InputMappingClient;
import com.google.android.libraries.play.games.inputmapping.datamodel.*;
import java.util.ArrayList;
import java.util.Collections;
import org.json.JSONObject;

public final class InputPlugin extends PlayTask {
	private InputMappingClient client;

	public InputPlugin(Godot godot) {
		super(godot, "PlayInputAndroid");
	}

	private void onRemap(InputMap map) {
		var bindings = new ArrayList<Dictionary>();
		for (var group : map.inputGroups()) {
			for (var action : group.inputActions()) {
				var controls = action.remappedInputControls();
				if (controls == null) {
					controls = action.inputControls();
				}
				bindings.add(data("id", action.inputActionId().uniqueId(),
						"keys", controls.keycodes().toArray(), "mouse", controls.mouseActions().toArray()));
			}
		}
		var state = data("id", map.inputMapId().uniqueId(), "actions", bindings.toArray());
		runOnHostThread(() -> progress(state));
	}

	@UsedByGodot
	public void request(int id, String action, String value) {
		start(id, activity -> {
			if (!activity.getPackageManager().hasSystemFeature("com.google.android.play.feature.HPE_EXPERIENCE")) {
				fail(id, "unsupported", null);
				return;
			}
			var config = new JSONObject(value);
			var bindings = config.getJSONArray("actions");
			String context = config.getString("context");
			int remap = config.optBoolean("remap") ? InputEnums.REMAP_OPTION_ENABLED : InputEnums.REMAP_OPTION_DISABLED;
			var actions = new ArrayList<InputAction>();
			for (int i = 0; i < bindings.length(); i++) {
				var binding = bindings.getJSONObject(i);
				var keys = new ArrayList<Integer>();
				var mouse = new ArrayList<Integer>();
				if (binding.has("key")) {
					keys.add(binding.getInt("key"));
				}
				if (binding.has("mouse")) {
					mouse.add(binding.getInt("mouse"));
				}
				if (keys.isEmpty() && mouse.isEmpty()) {
					fail(id, "invalid_binding", null);
					return;
				}
				actions.add(InputAction.create(binding.getString("name"), InputControls.create(keys, mouse),
						InputIdentifier.create("1", binding.getLong("id")), remap));
			}
			var groupId = InputIdentifier.create("1", config.getLong("id"));
			var groups = Collections.singletonList(InputGroup.create(context, actions, groupId, remap));
			var map = InputMap.create(groups, MouseSettings.create(true, false), groupId, remap, Collections.emptyList());
			if (client == null) {
				client = Input.getInputMappingClient(activity);
				client.registerRemappingListener(this::onRemap);
			}
			client.setInputMappingProvider(() -> map);
			client.setInputContext(InputContext.create(context, groupId, groups));
			finish(id, data());
		});
	}

	@Override public void onMainDestroy() {
		if (client != null) {
			client.clearRemappingListener();
			client.clearInputMappingProvider();
		}
		super.onMainDestroy();
	}
}
