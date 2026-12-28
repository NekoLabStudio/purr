# Getting started

Purr is NekoLab's game engine, based on Godot. If you've used Godot before, you can keep working with scenes, nodes and GDScript. These guides cover what Purr adds and changes. See [Godot's documentation](https://docs.godotengine.org/en/latest/) for the editor and scripting basics.

## Install the editor

[Download Purr](https://github.com/NekoLabStudio/purr/releases) for macOS (Apple silicon), Windows or Linux. Unzip the download and open the editor. On a Mac you can also use Homebrew.

```sh
brew install --cask nekolabstudio/tap/purr
```

Purr keeps its settings, templates and project list separate from Godot's. You can install both on the same computer.

Choose your editor's release series in the documentation version menu. Edge describes the development version and can include features your editor doesn't have yet.

## Make a game

[Your first game](first-game.md) walks you through making a button that adds a coin and saving the total between runs. You can do this entirely in the editor without a platform account.

Already have a project? [Explore Purr's features](overview.md) or press F1 in the editor to look up a class.

## Install export templates

To produce a standalone build, choose Editor > Manage Export Templates > Download and Install. For an offline installation, download the matching release's `.tpz` file on another computer, transfer it and choose Install from File.

Templates must match your editor version. See [Exporting](exporting.md) for supported targets and platform requirements.

## Coming from Godot

Purr opens Godot projects of the Godot version it's based on (see the release notes). Five things work differently:

- There's no C#. Games are written in GDScript, and code that needs to be closer to the engine in C++, as an engine module or a GDExtension. A C# project opens, but its C# scripts don't run.
- Purr uses one clustered renderer across desktop and mobile, with Vulkan, Direct3D 12 and Metal drivers. OpenGL and web exports are unsupported.
- 3D physics is always Jolt, including in projects that never chose a physics engine. 2D physics is Godot's.
- APIs Godot has deprecated are left out. Check the parser errors for calls you need to update.
- Every 3D view uses the Parametric display curve. It anchors middle grey and rolls highlights toward the display peak. Set exposure for the scene and adjust the slope, toe, shoulder or white clip to shape contrast. Offscreen HDR textures preserve linear values until the final view.

GDExtensions need to be built against Purr's API. Run the editor with `--headless --dump-extension-api` and build the extension against the `extension_api.json` it writes.

## The `purr` command

Use `purr` in scripts so they launch the right engine even when Godot is also installed. For example, run the [project checks](../modules/testing.md) from a terminal.

```sh
purr --headless --path my_game --check-project
```

- macOS: Homebrew adds `purr` to your path. With the downloaded app, link it yourself: `ln -s /Applications/Purr.app/Contents/MacOS/Purr /usr/local/bin/purr`.
- Linux: the editor is `purr`. Put its folder on your path.
- Windows: put the editor's folder on your path and run `Purr_console`, which prints to the terminal (`Purr.exe` is the editor without a console).
