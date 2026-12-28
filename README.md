# Purr

Purr is NekoLab's game engine, based on Godot. It includes cloud saves, local multiplayer profiles, native platform APIs and tools for building and testing games in GDScript.

## Try Purr

[Download the editor](https://github.com/NekoLabStudio/purr/releases) for macOS (Apple silicon), Windows or Linux. On a Mac you can also install it with Homebrew.

```sh
brew install --cask nekolabstudio/tap/purr
```

Open the editor and follow [Your first game](https://oss.nekolab.studio/purr/start/first-game/) to save a player's progress between runs. When you're ready to export, choose Editor > Manage Export Templates > Download and Install.

## What's built in

- [Saves and local players](https://oss.nekolab.studio/purr/api/) with optional Steam Cloud, iCloud or Play Games sync.
- Game Center, Play Games, StoreKit 2, Google Play Billing and WebRTC. Steam and Epic Online Services use SDKs you supply.
- Configurable controls, steering wheel force feedback, virtual cameras, behaviour trees and state machines.
- Graphics settings, terrain, weather, water, large worlds and VR on a Mac.
- Local crash reports, debug drawing, a console, automated tests and an MCP server.

[Explore the guides](https://oss.nekolab.studio/purr/start/overview/) or try a [sample project](samples/). The Edge documentation describes the current branch of development. Select your release series for the features in an installed editor.

## Coming from Godot

Check [the Godot version](UPSTREAM.txt) before opening an existing project. Purr uses Jolt for 3D physics and Godot Physics for 2D. It leaves out C#, deprecated APIs, the Compatibility renderer and web exports. [Getting started](https://oss.nekolab.studio/purr/start/getting-started/) covers rendering differences and rebuilding GDExtensions.

## Building

On a Mac with Xcode and SCons, run `./build.sh` for the editor. See [Building from source](docs/start/building.md) for SDKs and templates and [Contributing](CONTRIBUTING.md) for the repository layout, upstream integration and release process.

## License

Purr's code and Godot's are MIT licensed, see [LICENSE.txt](LICENSE.txt). The Purr name and logo aren't covered by that license. Third-party components are listed in [THIRDPARTY.md](THIRDPARTY.md).
