# Crash reports

If a game stops unexpectedly, `CrashReports` looks for evidence of the interrupted run on the next launch. Reports stay on the device. A crash, a forced shutdown and a power cut can all leave the same evidence.

Test with an exported game. Purr ignores runs started from the editor because stopping the game there can look like a crash.

```gdscript
func _ready() -> void:
	var reports := CrashReports.get_reports()
	if CrashReports.previous_run_crashed() and not reports.is_empty():
		$CrashDialog.show_report(reports[0])
```

The reports are in `user://crashes`, newest first in `get_reports()`, and the newest 20 are kept. Each has:

- the engine's and the game's versions (`application/config/version`);
- the OS, processor, memory and GPU;
- anything you added with `set_context()`;
- up to 200 lines from the end of the previous log, if available. A backtrace appears only if the engine recorded one before the process stopped.

## Adding context

What the game was doing helps most: add it as it changes, and it's in the report should the run crash.

```gdscript
CrashReports.set_context("level", level.name)
CrashReports.set_context("save", save_name)
```

## Sharing a report

Reports stay on the device. They can contain personal information from the log. Let the player review the text and choose whether to share it. Use `CrashReports.delete_report(path)` to remove a report.

```gdscript
var reports := CrashReports.get_reports()
if not reports.is_empty():
    OS.shell_show_in_file_manager(ProjectSettings.globalize_path(reports[0]))
```

## How it knows

Each run leaves a note in `user://crashes` while it runs and removes it when it ends cleanly. A note whose process has gone is a run that didn't end cleanly. Two copies of the game running at once (testing multiplayer, say) don't mistake each other for crashes. Phones, tablets and Apple TV close games in the background whenever they need the memory, so the note is removed while the game is in the background, and that isn't reported either.

Turn off crash reporting with `crash_reports/enabled` in Project Settings.
