package studio.nekolab.purr.playgames;

import android.app.Activity;
import org.godotengine.godot.Dictionary;
import org.godotengine.godot.Godot;
import org.godotengine.godot.plugin.UsedByGodot;
import com.google.android.play.core.review.ReviewManagerFactory;

public final class ReviewsPlugin extends PlayTask {

	public ReviewsPlugin(Godot godot) {
		super(godot, "PlayReviewsAndroid");
	}

	@UsedByGodot
	public void request(int id, String action, String value) {
		start(id, activity -> {
			var manager = ReviewManagerFactory.create(activity);
			manager.requestReviewFlow().addOnCompleteListener(info -> {
				if (!info.isSuccessful()) {
					fail(id, "review_unavailable", info.getException());
				} else if (activity.isDestroyed() || activity.isFinishing()) {
					fail(id, "cancelled", null);
				} else {
					manager.launchReviewFlow(activity, info.getResult()).addOnCompleteListener(flow -> {
						if (flow.isSuccessful()) {
							finish(id, data());
						} else {
							fail(id, "review_failed", flow.getException());
						}
					});
				}
			});
		});
	}

}
