# Your first game

Make a button that adds one coin each time you press it. Close the game and start it again to check that it remembers the total.

## Make a scene

1. Choose Create in the Project Manager. Name the project, keep Forward+ and open the project.
2. Create a scene with a `VBoxContainer` as its root. In the 2D toolbar, choose the Center layout preset. The container places its children in a column.
3. Add a `Label` and a `Button` as children of the container. Keep their default names. Set the button's Text to **Collect a coin**.
4. Save the scene as `main.tscn`. Attach a GDScript to the root and replace its contents with the following code.

```gdscript
extends VBoxContainer

var coins := 0


func _ready() -> void:
    $Button.disabled = true
    if not Saves.is_ready():
        $Label.text = "Checking saves..."
        Saves.sync()
        await Saves.sync_finished
        if not Saves.is_ready():
            $Label.text = "Could not check saves. Try again later."
            return

    var saved = Saves.load("main")
    if saved is Dictionary:
        coins = saved.get("coins", 0)
    $Label.text = "Coins: %d" % coins
    $Button.pressed.connect(_on_button_pressed)
    $Button.disabled = false


func _on_button_pressed() -> void:
    var total := coins + 1
    if Saves.save("main", {"coins": total}, {"coins": total}):
        coins = total
        $Label.text = "Coins: %d" % coins
    else:
        $Label.text = "Could not save. Try again."
```

## Check the save

Press F5 and choose the current scene as the main scene when prompted. Press **Collect a coin** three times. The label should read `Coins: 3`. Stop the game and press F5 again. The label should still read `Coins: 3`.

The first argument to `Saves.save()` names the slot. The second holds the game data. The third is a summary you can show when two devices disagree. Here the coin count is enough for both.

The game saves locally by default. Before adding cloud storage, see [the first load](../api/saves.md#the-first-load) and [handling conflicts](../api/saves.md#two-devices-two-saves).
