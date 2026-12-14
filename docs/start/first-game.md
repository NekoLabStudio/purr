# Your first game

Build a small game that remembers how many coins the player collected.

## Make a project

Open Purr, choose Create in the Project Manager, name the project and keep the Forward+ renderer. Add a scene with a `Control` as its root, save it as `main.tscn` and make it the main scene (Project > Project Settings > Application > Run > Main Scene).

Add a `Label` and a `Button` to the scene, then attach this script to the root:

```gdscript
extends Control

var coins := 0


func _ready() -> void:
	if not Saves.is_ready():
		await Saves.sync_finished
		if not Saves.is_ready():
			$Label.text = "Could not check cloud saves"
			return
	var saved = Saves.load("main")
	if saved is Dictionary:
		coins = saved.coins
	$Label.text = "Coins: %d" % coins
	$Button.pressed.connect(_on_button_pressed)


func _on_button_pressed() -> void:
	coins += 1
	$Label.text = "Coins: %d" % coins
	Saves.save("main", {"coins": coins}, {"coins": coins})
```

Press F5, collect a few coins, then close the game and run it again. The coins are still there. The final argument to `save()` gives the player a way to recognise the save if two devices disagree.

By default, the game runs locally until you configure a [platform cloud](../api/saves.md). A game with cloud saves should offer a retry if the first sync fails and [handle conflicts](../api/saves.md#two-devices-two-saves).
