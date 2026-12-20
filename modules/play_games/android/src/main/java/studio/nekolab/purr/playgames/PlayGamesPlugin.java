package studio.nekolab.purr.playgames;

import android.app.Activity;
import android.content.Intent;
import android.content.IntentSender;
import android.view.View;

import androidx.annotation.NonNull;
import androidx.annotation.Nullable;

import com.google.android.gms.common.api.ApiException;
import com.google.android.gms.games.AnnotatedData;
import com.google.android.gms.games.FriendsResolutionRequiredException;
import com.google.android.gms.games.GamesClientStatusCodes;
import com.google.android.gms.games.LeaderboardsClient;
import com.google.android.gms.games.PlayGames;
import com.google.android.gms.games.PlayGamesSdk;
import com.google.android.gms.games.Player;
import com.google.android.gms.games.PlayerBuffer;
import com.google.android.gms.games.SnapshotsClient;
import com.google.android.gms.games.achievement.Achievement;
import com.google.android.gms.games.achievement.AchievementBuffer;
import com.google.android.gms.games.leaderboard.LeaderboardScore;
import com.google.android.gms.games.leaderboard.LeaderboardScoreBuffer;
import com.google.android.gms.games.leaderboard.LeaderboardVariant;
import com.google.android.gms.games.snapshot.Snapshot;
import com.google.android.gms.games.snapshot.SnapshotMetadata;
import com.google.android.gms.games.snapshot.SnapshotMetadataBuffer;
import com.google.android.gms.games.snapshot.SnapshotMetadataChange;
import com.google.android.gms.tasks.Task;

import org.json.JSONException;
import org.json.JSONObject;

import org.godotengine.godot.Dictionary;
import org.godotengine.godot.Godot;
import org.godotengine.godot.plugin.GodotPlugin;
import org.godotengine.godot.plugin.SignalInfo;
import org.godotengine.godot.plugin.UsedByGodot;

import java.util.ArrayList;
import java.util.Set;

/**
 * The Android side of Purr's PlayGames class: Google Play Games Services v2. Each asynchronous
 * method takes a call ID from the C++ side and answers with the "finished" signal: the ID and a
 * Dictionary with "ok", an "error" when it failed, and the method's results.
 */
public class PlayGamesPlugin extends GodotPlugin {
	private static final SignalInfo FINISHED = new SignalInfo("finished", Integer.class, Dictionary.class);
	private static final SignalInfo RESUMED = new SignalInfo("resumed");
	private static final int PICK_REQUEST = 9163;
	private int picker;
	private volatile int policy = SnapshotsClient.RESOLUTION_POLICY_MOST_RECENTLY_MODIFIED;
	private final java.util.Map<String, SnapshotsClient.SnapshotConflict> conflicts = new java.util.HashMap<>();
	private LeaderboardsClient.LeaderboardScores page;
	private int pageRequest;
	private static final int SHOW_REQUEST = 9161;
	private static final int FRIENDS_REQUEST = 9162;
	private static final int FRIENDS_PAGE = 200;

	// A friends list waiting on the player's consent to share it.
	private int friendsCallId = 0;

	private volatile int latestSignIn;
	private volatile boolean authenticated = false;
	private volatile String playerId = "";

	public PlayGamesPlugin(Godot godot) {
		super(godot);
	}

	@NonNull
	@Override
	public String getPluginName() {
		return "PlayGamesAndroid";
	}

	@NonNull
	@Override
	public Set<SignalInfo> getPluginSignals() {
		return new java.util.HashSet<>(java.util.Arrays.asList(FINISHED, RESUMED));
	}

	@Override
	public View onMainCreate(@Nullable Activity activity) {
		// The library also ships for Google Play's store alone, in games without Play Games (and so
		// without its app ID, which Play Games can't start without).
		if (activity != null && hasAppId(activity)) {
			PlayGamesSdk.initialize(activity);
		}
		return null;
	}

	private static boolean hasAppId(Activity activity) {
		try {
			android.os.Bundle metaData = activity.getPackageManager().getApplicationInfo(activity.getPackageName(), android.content.pm.PackageManager.GET_META_DATA).metaData;
			return metaData != null && metaData.containsKey("com.google.android.gms.games.APP_ID");
		} catch (android.content.pm.PackageManager.NameNotFoundException e) {
			return false;
		}
	}

	private void finish(int callId, Dictionary result) {
		emitSignal(FINISHED.getName(), callId, result);
	}

	private void succeed(int callId, Dictionary result) {
		result.put("ok", true);
		finish(callId, result);
	}

	private void fail(int callId, String error, @Nullable Exception exception) {
		Dictionary result = new Dictionary();
		result.put("ok", false);
		result.put("error", error);
		result.put("message", exception != null && exception.getMessage() != null ? exception.getMessage() : error);
		finish(callId, result);
	}

	@UsedByGodot
	public boolean servicesAvailable() {
		var activity = getActivity();
		return activity != null && com.google.android.gms.common.GoogleApiAvailabilityLight.getInstance()
				.isGooglePlayServicesAvailable(activity) == 0;
	}

	@Override public void onMainResume() {
		if (latestSignIn != 0) {
			emitSignal("resumed");
		}
	}

	@Override public void onMainDestroy() {
		resetPage();
		clearConflicts();
		if (friendsCallId != 0) {
			fail(friendsCallId, "cancelled", null);
			friendsCallId = 0;
		}
		if (picker != 0) {
			fail(picker, "cancelled", null);
			picker = 0;
		}
	}

	private void resetPage() {
		pageRequest++;
		if (page != null) {
			page.release();
			page = null;
		}
	}

	private static Dictionary profile(Player player) {
		Dictionary result = new Dictionary();
		result.put("player_id", player.getPlayerId());
		result.put("player_name", player.getDisplayName());
		if (player.getIconImageUri() != null) {
			result.put("avatar", player.getIconImageUri().toString());
		}
		if (player.getCurrentPlayerInfo() != null) {
			result.put("friends_visibility", player.getCurrentPlayerInfo().getFriendsListVisibilityStatus());
		}
		if (player.getRelationshipInfo() != null) {
			result.put("friend_status", player.getRelationshipInfo().getFriendStatus());
		}
		return result;
	}

	@UsedByGodot
	public void loadPlayerProfile(int id, String player) {
		PlayGames.getPlayersClient(getActivity()).loadPlayer(player).addOnCompleteListener(t -> {
			if (t.isSuccessful() && t.getResult().get() != null) {
				succeed(id, profile(t.getResult().get()));
			} else {
				fail(id, "player_unavailable", t.getException());
			}
		});
	}

	@UsedByGodot
	public void showProfile(String player) {
		show(PlayGames.getPlayersClient(getActivity()).getCompareProfileIntent(player));
	}

	@UsedByGodot
	public void recall(int id) {
		PlayGames.getRecallClient(getActivity()).requestRecallAccess().addOnCompleteListener(t -> {
			if (t.isSuccessful()) {
				Dictionary result = new Dictionary();
				result.put("session_id", t.getResult().getSessionId());
				succeed(id, result);
			} else {
				fail(id, "recall_unavailable", t.getException());
			}
		});
	}

	@UsedByGodot
	public void statistics(int id) {
		PlayGames.getPlayerStatsClient(getActivity()).loadPlayerStats(false).addOnCompleteListener(t -> {
			if (!t.isSuccessful() || t.getResult().get() == null) {
				fail(id, "stats_unavailable", t.getException());
				return;
			}
			var stats = t.getResult().get();
			Dictionary result = new Dictionary();
			result.put("sessions", stats.getNumberOfSessions());
			result.put("average_session_length", stats.getAverageSessionLength());
			result.put("days_since_last_played", stats.getDaysSinceLastPlayed());
			result.put("purchases", stats.getNumberOfPurchases());
			result.put("session_percentile", stats.getSessionPercentile());
			result.put("spend_percentile", stats.getSpendPercentile());
			succeed(id, result);
		});
	}

	@UsedByGodot
	public void incrementEvent(String event, int amount) {
		if (amount > 0 && authenticated) {
			PlayGames.getEventsClient(getActivity()).increment(event, amount);
		}
	}

	@UsedByGodot
	public void loadEvents(int id) {
		PlayGames.getEventsClient(getActivity()).load(false).addOnCompleteListener(t -> {
			if (!t.isSuccessful() || t.getResult().get() == null) {
				fail(id, "events_unavailable", t.getException());
				return;
			}
			var buffer = t.getResult().get();
			Dictionary events = new Dictionary();
			try {
				for (var event : buffer) {
					Dictionary entry = new Dictionary();
					entry.put("name", event.getName());
					entry.put("description", event.getDescription());
					entry.put("value", event.getValue());
					entry.put("visible", event.isVisible());
					events.put(event.getEventId(), entry);
				}
			} finally {
				buffer.release();
			}
			Dictionary result = new Dictionary();
			result.put("events", events);
			succeed(id, result);
		});
	}

	@UsedByGodot
	public void reveal(String id) {
		PlayGames.getAchievementsClient(getActivity()).reveal(id);
	}

	@UsedByGodot
	public void leaderboards(int id) {
		PlayGames.getLeaderboardsClient(getActivity()).loadLeaderboardMetadata(false).addOnCompleteListener(t -> {
			if (!t.isSuccessful() || t.getResult().get() == null) {
				fail(id, "leaderboards_unavailable", t.getException());
				return;
			}
			var buffer = t.getResult().get();
			Dictionary boards = new Dictionary();
			try {
				for (var board : buffer) {
					Dictionary entry = new Dictionary();
					entry.put("name", board.getDisplayName());
					entry.put("order", board.getScoreOrder());
					if (board.getIconImageUri() != null) {
						entry.put("icon", board.getIconImageUri().toString());
					}
					boards.put(board.getLeaderboardId(), entry);
				}
			} finally {
				buffer.release();
			}
			Dictionary result = new Dictionary();
			result.put("leaderboards", boards);
			succeed(id, result);
		});
	}

	// Signing in: silently if the player signed in before (Play Games signs in on its own at
	// launch), otherwise with Google's prompt when interactive.
	@UsedByGodot
	public void signIn(int callId, boolean interactive) {
		latestSignIn = callId;
		authenticated = false;
		runOnHostThread(this::resetPage);
		Activity activity = getActivity();
		if (activity == null || !servicesAvailable()) {
			fail(callId, "unavailable", null);
			return;
		}
		PlayGames.getGamesSignInClient(activity).isAuthenticated().addOnCompleteListener(check -> {
			if (callId != latestSignIn) {
				fail(callId, "superseded", null);
				return;
			}
			if (check.isSuccessful() && check.getResult().isAuthenticated()) {
				loadPlayer(callId);
			} else if (interactive) {
				PlayGames.getGamesSignInClient(activity).signIn().addOnCompleteListener(signIn -> {
					if (callId != latestSignIn) {
						fail(callId, "superseded", null);
						return;
					}
					if (signIn.isSuccessful() && signIn.getResult().isAuthenticated()) {
						loadPlayer(callId);
					} else {
						authenticated = false;
						fail(callId, "not_signed_in", signIn.getException());
					}
				});
			} else {
				authenticated = false;
				fail(callId, check.isSuccessful() ? "not_signed_in" : "unavailable", check.getException());
			}
		});
	}

	private void loadPlayer(int callId) {
		PlayGames.getPlayersClient(getActivity()).getCurrentPlayer().addOnCompleteListener(task -> {
			if (callId != latestSignIn) {
				fail(callId, "superseded", null);
				return;
			}
			if (!task.isSuccessful()) {
				fail(callId, "player_unavailable", task.getException());
				return;
			}
			if (!playerId.equals(task.getResult().getPlayerId())) {
				clearConflicts();
			}
			playerId = task.getResult().getPlayerId();
			authenticated = true;
			succeed(callId, profile(task.getResult()));
		});
	}

	@UsedByGodot
	public boolean isAuthenticated() {
		return authenticated;
	}

	// A one-time code a server exchanges with Google to confirm who the player is.
	@UsedByGodot
	public void requestServerAuthCode(int callId, String serverClientId) {
		PlayGames.getGamesSignInClient(getActivity()).requestServerSideAccess(serverClientId, false).addOnCompleteListener(task -> {
			if (!task.isSuccessful()) {
				fail(callId, "auth_code_unavailable", task.getException());
				return;
			}
			Dictionary result = new Dictionary();
			result.put("code", task.getResult());
			succeed(callId, result);
		});
	}

	// Achievements and leaderboards. Play Games queues these and sends them when it can.

	@UsedByGodot
	public void unlockAchievement(String id) {
		if (authenticated) {
			PlayGames.getAchievementsClient(getActivity()).unlock(id);
		}
	}

	@UsedByGodot
	public void incrementAchievement(String id, int steps) {
		if (authenticated) {
			PlayGames.getAchievementsClient(getActivity()).increment(id, steps);
		}
	}

	// Sets an incremental achievement's steps; Play Games never lowers them.
	@UsedByGodot
	public void setAchievementSteps(String id, int steps) {
		if (authenticated && steps > 0) {
			PlayGames.getAchievementsClient(getActivity()).setSteps(id, steps);
		}
	}

	// Every achievement: whether it's unlocked and, for incremental ones, its steps.
	@UsedByGodot
	public void loadAchievements(int callId) {
		PlayGames.getAchievementsClient(getActivity()).load(false).addOnCompleteListener(task -> {
			if (!task.isSuccessful()) {
				fail(callId, "achievements_unavailable", task.getException());
				return;
			}
			AchievementBuffer buffer = task.getResult().get();
			Dictionary achievements = new Dictionary();
			if (buffer != null) {
				for (Achievement achievement : buffer) {
					boolean incremental = achievement.getType() == Achievement.TYPE_INCREMENTAL;
					Dictionary entry = new Dictionary();
					entry.put("name", achievement.getName());
					entry.put("description", achievement.getDescription());
					entry.put("hidden", achievement.getState() == Achievement.STATE_HIDDEN);
					entry.put("incremental", incremental);
					entry.put("xp", achievement.getXpValue());
					if (achievement.getRevealedImageUri() != null) {
						entry.put("revealed_image", achievement.getRevealedImageUri().toString());
					}
					if (achievement.getUnlockedImageUri() != null) {
						entry.put("unlocked_image", achievement.getUnlockedImageUri().toString());
					}
					entry.put("unlocked", achievement.getState() == Achievement.STATE_UNLOCKED);
					entry.put("current_steps", incremental ? achievement.getCurrentSteps() : 0);
					entry.put("total_steps", incremental ? achievement.getTotalSteps() : 0);
					achievements.put(achievement.getAchievementId(), entry);
				}
				buffer.release();
			}
			Dictionary result = new Dictionary();
			result.put("achievements", achievements);
			succeed(callId, result);
		});
	}

	private Dictionary scoreEntry(LeaderboardScore score) {
		Dictionary entry = new Dictionary();
		entry.put("rank", score.getRank());
		entry.put("name", score.getScoreHolderDisplayName());
		entry.put("score", score.getRawScore());
		entry.put("player", score.getScoreHolder() != null && playerId.equals(score.getScoreHolder().getPlayerId()));
		if (score.getScoreTag() != null) {
			entry.put("tag", score.getScoreTag());
		}
		return entry;
	}

	@UsedByGodot
	public void playerScore(int id, String board, int span, boolean friends) {
		PlayGames.getLeaderboardsClient(getActivity()).loadCurrentPlayerLeaderboardScore(board, span,
				friends ? LeaderboardVariant.COLLECTION_FRIENDS : LeaderboardVariant.COLLECTION_PUBLIC).addOnCompleteListener(t -> {
			if (!t.isSuccessful()) {
				fail(id, "scores_unavailable", t.getException());
				return;
			}
			var score = t.getResult().get();
			Dictionary result = new Dictionary();
			result.put("entry", score == null ? new Dictionary() : scoreEntry(score));
			succeed(id, result);
		});
	}

	@UsedByGodot
	public void loadScores(int callId, String board, int scope, int count, int span) {
		runOnHostThread(() -> {
			var client = PlayGames.getLeaderboardsClient(getActivity());
			int collection = scope == 1 ? LeaderboardVariant.COLLECTION_FRIENDS : LeaderboardVariant.COLLECTION_PUBLIC;
			if (scope == 3 && page == null) {
				fail(callId, "no_page", null);
				return;
			}
			var task = scope == 3 ? client.loadMoreScores(page.getScores(), count, com.google.android.gms.games.PageDirection.NEXT)
					: scope == 2 ? client.loadPlayerCenteredScores(board, span, collection, count)
					: client.loadTopScores(board, span, collection, count);
			int request = ++pageRequest;
			task.addOnCompleteListener(t -> {
				var loaded = t.isSuccessful() ? t.getResult().get() : null;
				if (request != pageRequest) {
					if (loaded != null) {
						loaded.release();
					}
					fail(callId, "superseded", null);
					return;
				}
				if (loaded == null) {
					fail(callId, "scores_unavailable", t.getException());
					return;
				}
				resetPage();
				page = loaded;
				ArrayList<Dictionary> scores = new ArrayList<>();
				for (LeaderboardScore score : loaded.getScores()) {
					scores.add(scoreEntry(score));
				}
				Dictionary result = new Dictionary();
				result.put("scores", scores.toArray());
				succeed(callId, result);
			});
		});
	}

	@UsedByGodot
	public void submitScore(String leaderboardId, long score, String tag) {
		if (authenticated) {
			PlayGames.getLeaderboardsClient(getActivity()).submitScore(leaderboardId, score, tag.isEmpty() ? null : tag);
		}
	}

	@UsedByGodot
	public void showAchievements() {
		if (authenticated) {
			show(PlayGames.getAchievementsClient(getActivity()).getAchievementsIntent());
		}
	}

	@UsedByGodot
	public void showLeaderboard(String leaderboardId) {
		if (!authenticated) {
			return;
		}
		if (leaderboardId.isEmpty()) {
			show(PlayGames.getLeaderboardsClient(getActivity()).getAllLeaderboardsIntent());
		} else {
			show(PlayGames.getLeaderboardsClient(getActivity()).getLeaderboardIntent(leaderboardId));
		}
	}

	private void show(Task<Intent> intent) {
		intent.addOnSuccessListener(value -> {
			Activity activity = getActivity();
			if (activity != null && !activity.isFinishing() && !activity.isDestroyed()) {
				try {
					activity.startActivityForResult(value, SHOW_REQUEST);
				} catch (android.content.ActivityNotFoundException ignored) {
					// Native UI can disappear when Play services are updated.
				}
			}
		});
	}

	// The player's friends on Play Games: [{"id", "name"}]. The first time, Play Games asks the
	// player whether to share them with the game, and the list comes once they've answered.
	@UsedByGodot
	public void loadFriends(int callId) {
		if (!authenticated) {
			fail(callId, "not_signed_in", null);
			return;
		}
		runOnHostThread(() -> {
			if (friendsCallId != 0) {
				fail(callId, "busy", null);
				return;
			}
			friendsCallId = callId;
			loadFriendsPage(callId, playerId, 0, true);
		});
	}

	private void loadFriendsPage(int id, String expected, int previous, boolean allowPrompt) {
		var client = PlayGames.getPlayersClient(getActivity());
		var request = previous == 0 ? client.loadFriends(FRIENDS_PAGE, false) : client.loadMoreFriends(FRIENDS_PAGE);
		request.addOnCompleteListener(task -> {
			PlayerBuffer buffer = task.isSuccessful() ? task.getResult().get() : null;
			try {
				if (friendsCallId != id) {
					return;
				}
				if (!expected.equals(playerId)) {
					friendsCallId = 0;
					fail(id, "account_changed", null);
					return;
				}
				if (buffer == null) {
					Exception error = task.getException();
					if (allowPrompt && error instanceof FriendsResolutionRequiredException && getActivity() != null) {
						try {
							var sender = ((FriendsResolutionRequiredException) error).getResolution().getIntentSender();
							getActivity().startIntentSenderForResult(sender, FRIENDS_REQUEST, null, 0, 0, 0);
							return;
						} catch (IntentSender.SendIntentException exception) {
							error = exception;
						}
					}
					friendsCallId = 0;
					fail(id, "friends_unavailable", error);
					return;
				}
				// Each buffer includes the previously cached pages.
				if (buffer.getCount() >= previous + FRIENDS_PAGE && getActivity() != null) {
					loadFriendsPage(id, expected, buffer.getCount(), false);
					return;
				}
				ArrayList<Dictionary> friends = new ArrayList<>();
				for (Player player : buffer) {
					Dictionary entry = profile(player);
					entry.put("id", player.getPlayerId());
					entry.put("name", player.getDisplayName());
					friends.add(entry);
				}
				friendsCallId = 0;
				Dictionary result = new Dictionary();
				result.put("friends", friends.toArray());
				succeed(id, result);
			} finally {
				if (buffer != null) {
					buffer.release();
				}
			}
		});
	}

	@UsedByGodot
	public void nextScores(int id, int count) {
		loadScores(id, "", 3, count, LeaderboardVariant.TIME_SPAN_ALL_TIME);
	}

	@UsedByGodot
	public void saveLimits(int id) {
		snapshots().getMaxDataSize().addOnCompleteListener(bytes -> {
			if (!bytes.isSuccessful()) {
				fail(id, "limits_unavailable", bytes.getException());
				return;
			}
			snapshots().getMaxCoverImageSize().addOnCompleteListener(cover -> {
				if (!cover.isSuccessful()) {
					fail(id, "limits_unavailable", cover.getException());
					return;
				}
				Dictionary result = new Dictionary();
				result.put("data_bytes", bytes.getResult());
				result.put("cover_bytes", cover.getResult());
				succeed(id, result);
			});
		});
	}

	@UsedByGodot
	public void pickSave(int id, String title) {
		runOnHostThread(() -> {
			if (picker != 0) {
				fail(id, "busy", null);
				return;
			}
			picker = id;
			snapshots().getSelectSnapshotIntent(title, true, false, SnapshotsClient.DISPLAY_LIMIT_NONE).addOnCompleteListener(t -> {
				if (picker != id) {
					return;
				}
				if (t.isSuccessful() && getActivity() != null) {
					try {
						getActivity().startActivityForResult(t.getResult(), PICK_REQUEST);
						return;
					} catch (RuntimeException ignored) {}
				}
				picker = 0;
				fail(id, "picker_unavailable", t.getException());
			});
		});
	}

	@SuppressWarnings("deprecation") // Typed extras require API 33.
	private static SnapshotMetadata selectedSave(Intent data) {
		if (android.os.Build.VERSION.SDK_INT >= 33) {
			return data.getParcelableExtra(SnapshotsClient.EXTRA_SNAPSHOT_METADATA, SnapshotMetadata.class);
		}
		return data.getParcelableExtra(SnapshotsClient.EXTRA_SNAPSHOT_METADATA);
	}

	@Override
	public void onMainActivityResult(int requestCode, int resultCode, Intent data) {
		if (requestCode == PICK_REQUEST && picker != 0) {
			int id = picker;
			picker = 0;
			if (resultCode != Activity.RESULT_OK || data == null) {
				fail(id, "cancelled", null);
				return;
			}
			Dictionary result = new Dictionary();
			SnapshotMetadata metadata = selectedSave(data);
			result.put("new_slot", data.getBooleanExtra(SnapshotsClient.EXTRA_SNAPSHOT_NEW, false));
			if (metadata != null) {
				result.put("snapshot_name", metadata.getUniqueName());
			}
			succeed(id, result);
			return;
		}
		if (requestCode != FRIENDS_REQUEST || friendsCallId == 0) {
			return;
		}
		int callId = friendsCallId;
		if (resultCode == Activity.RESULT_OK) {
			loadFriendsPage(callId, playerId, 0, false);
		} else {
			friendsCallId = 0;
			fail(callId, "cancelled", null);
		}
	}

	@UsedByGodot
	public void setConflictPolicy(int value) {
		policy = value;
	}

	private void discard(SnapshotsClient.SnapshotConflict conflict) {
		snapshots().discardAndClose(conflict.getSnapshot());
		snapshots().discardAndClose(conflict.getConflictingSnapshot());
	}

	private void clearConflicts() {
		for (var conflict : conflicts.values()) {
			discard(conflict);
		}
		conflicts.clear();
	}

	private boolean owned(Snapshot snapshot, String expected) {
		var owner = snapshot.getMetadata().getOwner();
		return owner != null && expected.equals(owner.getPlayerId());
	}

	private Dictionary version(Snapshot snapshot) throws java.io.IOException {
		Dictionary result = new Dictionary();
		result.put("data", snapshot.getSnapshotContents().readFully());
		result.put("description", snapshot.getMetadata().getDescription());
		result.put("modified", snapshot.getMetadata().getLastModifiedTimestamp());
		return result;
	}

	private void conflict(int id, SnapshotsClient.SnapshotConflict value, String expected) {
		if (!expected.equals(playerId) || !owned(value.getSnapshot(), expected) || !owned(value.getConflictingSnapshot(), expected)) {
			discard(value);
			fail(id, "account_changed", null);
			return;
		}
		try {
			Dictionary result = new Dictionary();
			result.put("ok", false);
			result.put("error", "snapshot_conflict");
			result.put("message", "Choose one of the two Play Games snapshots.");
			result.put("conflict_id", value.getConflictId());
			result.put("snapshot_name", value.getSnapshot().getMetadata().getUniqueName());
			result.put("first", version(value.getSnapshot()));
			result.put("second", version(value.getConflictingSnapshot()));
			String name = value.getSnapshot().getMetadata().getUniqueName();
			for (var old : new ArrayList<>(conflicts.values())) {
				if (old.getSnapshot().getMetadata().getUniqueName().equals(name)) {
					conflicts.remove(old.getConflictId());
					discard(old);
				}
			}
			conflicts.put(value.getConflictId(), value);
			finish(id, result);
		} catch (java.io.IOException error) {
			discard(value);
			fail(id, "load_failed", error);
		}
	}

	@UsedByGodot
	public void resolveSnapshot(int id, String key, boolean second) {
		String expected = playerId;
		runOnHostThread(() -> {
			// A new sign-in may have started after the engine dispatched the choice.
			// Leave both versions open so the game can retry the same conflict.
			if (!authenticated) {
				fail(id, "busy", null);
				return;
			}
			if (!expected.equals(playerId)) {
				fail(id, "account_changed", null);
				return;
			}
			var value = conflicts.remove(key);
			if (value == null) {
				fail(id, "expired_conflict", null);
				return;
			}
			if (!owned(value.getSnapshot(), expected) || !owned(value.getConflictingSnapshot(), expected)) {
				discard(value);
				fail(id, "account_changed", null);
				return;
			}
			var chosen = second ? value.getConflictingSnapshot() : value.getSnapshot();
			snapshots().discardAndClose(second ? value.getSnapshot() : value.getConflictingSnapshot());
			snapshots().resolveConflict(key, chosen).addOnCompleteListener(t -> {
				if (!t.isSuccessful()) {
					fail(id, "resolution_failed", t.getException());
				} else if (t.getResult().isConflict()) {
					conflict(id, t.getResult().getConflict(), expected);
				} else {
					snapshots().discardAndClose(t.getResult().getData());
					succeed(id, new Dictionary());
				}
			});
		});
	}

	private SnapshotsClient snapshots() {
		return PlayGames.getSnapshotsClient(getActivity());
	}

	// Whether opening a saved game failed because there's none by that name, rather than for
	// another reason (offline, signed out), which mustn't read as it being gone.
	private static boolean notFound(Exception exception) {
		return exception instanceof ApiException && ((ApiException) exception).getStatusCode() == GamesClientStatusCodes.SNAPSHOT_NOT_FOUND;
	}

	@UsedByGodot
	public void listFiles(int callId, String expectedPlayer) {
		// Even an empty listing must belong to the account which opened the cache.
		PlayGames.getPlayersClient(getActivity()).getCurrentPlayerId().addOnCompleteListener(task -> {
			if (!task.isSuccessful()) {
				fail(callId, "player_unavailable", task.getException());
			} else if (!expectedPlayer.equals(task.getResult())) {
				fail(callId, "account_changed", null);
			} else {
				listSnapshots(callId, expectedPlayer);
			}
		});
	}

	private void listSnapshots(int callId, String expectedPlayer) {
		snapshots().load(true).addOnCompleteListener(task -> {
			if (!task.isSuccessful()) {
				fail(callId, "saved_games_unavailable", task.getException());
				return;
			}
			AnnotatedData<SnapshotMetadataBuffer> data = task.getResult();
			if (data == null || data.isStale() || data.get() == null) {
				if (data != null && data.get() != null) {
					data.get().release();
				}
				fail(callId, "saved_games_unavailable", null);
				return;
			}
			SnapshotMetadataBuffer buffer = data.get();
			ArrayList<Dictionary> files = new ArrayList<>();
			try {
				for (SnapshotMetadata metadata : buffer) {
					if (metadata.getOwner() == null || !expectedPlayer.equals(metadata.getOwner().getPlayerId())) {
						fail(callId, "account_changed", null);
						return;
					}
					Dictionary file = new Dictionary();
					file.put("name", metadata.getUniqueName());
					file.put("modified", metadata.getLastModifiedTimestamp());
					file.put("description", metadata.getDescription());
					file.put("played_ms", metadata.getPlayedTime());
					file.put("progress", metadata.getProgressValue());
					if (metadata.getCoverImageUri() != null) {
						file.put("cover", metadata.getCoverImageUri().toString());
					}
					files.add(file);
				}
			} finally {
				buffer.release();
			}
			Dictionary result = new Dictionary();
			result.put("files", files.toArray());
			succeed(callId, result);
		});
	}

	@UsedByGodot
	public void saveFile(int callId, String name, byte[] data, String description, String expectedPlayer) {
		saveWithCover(callId, name, data, description, expectedPlayer, new byte[0]);
	}

	@UsedByGodot
	public void saveWithCover(int callId, String name, byte[] data, String description, String expectedPlayer, byte[] cover) {
		snapshots().open(name, true, policy).addOnCompleteListener(open -> {
			if (open.isSuccessful() && open.getResult().isConflict()) {
				conflict(callId, open.getResult().getConflict(), expectedPlayer);
				return;
			}
			if (!open.isSuccessful()) {
				fail(callId, "saved_games_unavailable", open.getException());
				return;
			}
			Snapshot snapshot = open.getResult().getData();
			if (snapshot.getMetadata().getOwner() == null || !expectedPlayer.equals(snapshot.getMetadata().getOwner().getPlayerId())) {
				snapshots().discardAndClose(snapshot);
				fail(callId, "account_changed", null);
				return;
			}
			// Recheck the opened snapshot in case another device saved after listFiles.
			if (name.startsWith("purr_")) {
				try {
					JSONObject next = new JSONObject(description);
					String previous = snapshot.getMetadata().getDescription();
					if (next.has("purr_base") && !next.getString("purr_base").equals(
							previous == null || previous.isEmpty() ? "" : new JSONObject(previous).getString("revision"))) {
						snapshots().discardAndClose(snapshot);
						fail(callId, "conflict", null);
						return;
					}
				} catch (JSONException error) {
					snapshots().discardAndClose(snapshot);
					fail(callId, "conflict", error);
					return;
				}
			}
			if (!snapshot.getSnapshotContents().writeBytes(data)) {
				snapshots().discardAndClose(snapshot);
				fail(callId, "save_failed", null);
				return;
			}
			var builder = new SnapshotMetadataChange.Builder().setDescription(description);
			try {
				var metadata = new JSONObject(description);
				if (metadata.has("played_ms")) {
					builder.setPlayedTimeMillis(Math.max(0, metadata.optLong("played_ms")));
				}
				if (metadata.has("progress")) {
					builder.setProgressValue(Math.max(0, metadata.optLong("progress")));
				}
			} catch (JSONException ignored) {}
			if (cover.length > 0) {
				var bounds = new android.graphics.BitmapFactory.Options();
				bounds.inJustDecodeBounds = true;
				android.graphics.BitmapFactory.decodeByteArray(cover, 0, cover.length, bounds);
				if (bounds.outWidth <= 0 || bounds.outHeight <= 0 || (long) bounds.outWidth * bounds.outHeight > 4194304) {
					snapshots().discardAndClose(snapshot);
					fail(callId, "invalid_cover", null);
					return;
				}
				var bitmap = android.graphics.BitmapFactory.decodeByteArray(cover, 0, cover.length);
				if (bitmap == null) {
					snapshots().discardAndClose(snapshot);
					fail(callId, "invalid_cover", null);
					return;
				}
				builder.setCoverImage(bitmap);
			}
			SnapshotMetadataChange change = builder.build();
			snapshots().commitAndClose(snapshot, change).addOnCompleteListener(commit -> {
				if (!commit.isSuccessful()) {
					fail(callId, "save_failed", commit.getException());
					return;
				}
				Dictionary result = new Dictionary();
				result.put("modified", commit.getResult().getLastModifiedTimestamp());
				succeed(callId, result);
			});
		});
	}

	@UsedByGodot
	public void loadFile(int callId, String name, String expectedPlayer) {
		snapshots().open(name, false, policy).addOnCompleteListener(open -> {
			if (open.isSuccessful() && open.getResult().isConflict()) {
				conflict(callId, open.getResult().getConflict(), expectedPlayer);
				return;
			}
			if (!open.isSuccessful()) {
				fail(callId, !open.isSuccessful() && notFound(open.getException()) ? "not_found" : "load_failed", open.getException());
				return;
			}
			Snapshot snapshot = open.getResult().getData();
			if (snapshot.getMetadata().getOwner() == null || !expectedPlayer.equals(snapshot.getMetadata().getOwner().getPlayerId())) {
				snapshots().discardAndClose(snapshot);
				fail(callId, "account_changed", null);
				return;
			}
			Dictionary result = new Dictionary();
			try {
				result.put("data", snapshot.getSnapshotContents().readFully());
			} catch (java.io.IOException exception) {
				snapshots().discardAndClose(snapshot);
				fail(callId, "load_failed", exception);
				return;
			}
			result.put("modified", snapshot.getMetadata().getLastModifiedTimestamp());
			result.put("description", snapshot.getMetadata().getDescription());
			snapshots().discardAndClose(snapshot);
			succeed(callId, result);
		});
	}

	@UsedByGodot
	public void deleteFile(int callId, String name, String expectedPlayer) {
		snapshots().open(name, false, policy).addOnCompleteListener(open -> {
			if (open.isSuccessful() && open.getResult().isConflict()) {
				conflict(callId, open.getResult().getConflict(), expectedPlayer);
				return;
			}
			if (!open.isSuccessful() && notFound(open.getException())) {
				succeed(callId, new Dictionary()); // Nothing there to delete.
				return;
			}
			if (!open.isSuccessful()) {
				fail(callId, "delete_failed", open.getException());
				return;
			}
			Snapshot snapshot = open.getResult().getData();
			if (snapshot.getMetadata().getOwner() == null || !expectedPlayer.equals(snapshot.getMetadata().getOwner().getPlayerId())) {
				snapshots().discardAndClose(snapshot);
				fail(callId, "account_changed", null);
				return;
			}
			SnapshotMetadata metadata = snapshot.getMetadata().freeze();
			snapshots().discardAndClose(snapshot).addOnCompleteListener(closed -> snapshots().delete(metadata).addOnCompleteListener(deleted -> {
				if (deleted.isSuccessful()) {
					succeed(callId, new Dictionary());
				} else {
					fail(callId, "delete_failed", deleted.getException());
				}
			}));
		});
	}
}
