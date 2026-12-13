# Crash reports

When a run of your game crashes, is closed by force or loses power, `CrashReports` notices on the next start and writes a report: a text file with what the game was running on and the end of its log, where a crash's backtrace is. Nothing to set up, and nothing is sent anywhere.

```gdscript
func _ready() -> void:
	if CrashReports.previous_run_crashed():
		$CrashDialog.show_report(CrashReports.get_reports()[0])
```

The reports are in `user://crashes`, newest first in `get_reports()`, and the newest 20 are kept. Each has:

- the engine's and the game's versions (`application/config/version`);
- the OS, processor, memory and GPU;
- anything you added with `set_context()`;
- the last 200 lines of that run's log, with a crash's backtrace: the engine's and the GDScript one, naming the script and the line.

## Adding context

What the game was doing helps most: add it as it changes, and it's in the report should the run crash.

```gdscript
CrashReports.set_context("level", level.name)
CrashReports.set_context("save", save_name)
```

## Sharing a report

Reports stay on the device. They can contain personal information from the log. Let the player review the text and choose whether to share it. Use `CrashReports.delete_report(path)` to remove a report.

```gdscript
OS.shell_show_in_file_manager(ProjectSettings.globalize_path(CrashReports.get_reports()[0]))
```

## How it knows

Each run leaves a note in `user://crashes` while it runs and removes it when it ends cleanly. A note whose process has gone is a run that didn't end cleanly. Two copies of the game running at once (testing multiplayer, say) don't mistake each other for crashes. Phones, tablets and Apple TV close games in the background whenever they need the memory, so the note is removed while the game is in the background, and that isn't reported either.

Runs started from the editor aren't watched: stopping one kills it, which would read as a crash every time. Turn crash reports off with `crash_reports/enabled` in Project Settings.
