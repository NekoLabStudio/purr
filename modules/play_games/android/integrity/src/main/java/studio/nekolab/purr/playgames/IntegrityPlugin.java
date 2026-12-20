package studio.nekolab.purr.playgames;

import android.app.Activity;
import org.godotengine.godot.Dictionary;
import org.godotengine.godot.Godot;
import org.godotengine.godot.plugin.UsedByGodot;
import com.google.android.play.core.integrity.IntegrityManagerFactory;
import com.google.android.play.core.integrity.StandardIntegrityManager.*;

public final class IntegrityPlugin extends PlayTask {
	private StandardIntegrityTokenProvider provider;
	private StandardIntegrityToken last;
	private int generation;

	public IntegrityPlugin(Godot godot) {
		super(godot, "PlayIntegrityAndroid");
	}

	@UsedByGodot
	public void request(int id, String action, String value) {
		start(id, activity -> {
			if (action.equals("prepare")) {
				int request = ++generation;
				provider = null;
				last = null;
				var params = PrepareIntegrityTokenRequest.builder().setCloudProjectNumber(Long.parseLong(value)).build();
				IntegrityManagerFactory.createStandard(activity).prepareIntegrityToken(params).addOnCompleteListener(t -> {
					if (request != generation) {
						fail(id, "superseded", null);
					} else if (t.isSuccessful()) {
						provider = t.getResult();
						finish(id, data());
					} else {
						fail(id, "prepare_failed", t.getException());
					}
				});
			} else if (action.equals("dialog") && last != null) {
				var token = last;
				last = null;
				var dialog = StandardIntegrityDialogRequest.builder()
						.setActivity(activity)
						.setTypeCode(Integer.parseInt(value))
						.setStandardIntegrityResponse(new StandardIntegrityDialogRequest.StandardIntegrityResponse.TokenResponse(token))
						.build();
				IntegrityManagerFactory.createStandard(activity).showDialog(dialog).addOnCompleteListener(t -> {
					if (t.isSuccessful()) {
						finish(id, data("response", t.getResult()));
					} else {
						fail(id, "dialog_failed", t.getException());
					}
				});
			} else if (action.equals("token") && provider != null && !value.isEmpty()) {
				int request = ++generation;
				last = null;
				provider.request(StandardIntegrityTokenRequest.builder().setRequestHash(value).build()).addOnCompleteListener(t -> {
					if (request != generation) {
						fail(id, "superseded", null);
					} else if (t.isSuccessful()) {
						last = t.getResult();
						finish(id, data("token", last.token()));
					} else {
						fail(id, "token_failed", t.getException());
					}
				});
			} else {
				fail(id, "not_ready", null);
			}
		});
	}

}
