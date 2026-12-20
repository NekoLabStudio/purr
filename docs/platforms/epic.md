# Epic Online Services

Use [EpicOnlineServices](../reference/EpicOnlineServices.md) for EOS Connect, lobbies and invitations, and [EOSMultiplayerPeer](../reference/EOSMultiplayerPeer.md) for Godot multiplayer over EOS P2P. The integration supports one local user and one lobby at a time. It leaves saves, achievements and the game's sign-in UI to the game and its platform.

## Set up a game

Download the EOS C SDK for each target from the [Epic Developer Portal](https://dev.epicgames.com/portal/). Keep these directories outside the project. In Editor Settings under `platforms/epic_online_services`, set `sdk_path` to the folder containing the extracted `EOS-SDK-*` directories. Purr picks the newest recognised package for each target, so you can leave both mobile paths empty.

For separate downloads, select each extracted package, its `SDK` folder or its `Bin` folder. A target-specific path overrides automatic detection. For command-line use you can set the corresponding environment variable. An Editor Settings path takes precedence.

| Target | Setting | Environment variable |
| --- | --- | --- |
| macOS, Windows, Linux | `sdk_path` | `EOS_SDK_PATH` |
| Android | `android_sdk_path` | `EOS_ANDROID_SDK_PATH` |
| iOS | `ios_sdk_path` | `EOS_IOS_SDK_PATH` |

Editor Settings shows the detected SDK and the minimum version. A newer SDK is fine if it still supplies the required APIs. Each template checks against the version it was built with, including the hotfix number. Keep `eos_version.h` and the runtime from the same package. Purr checks the header before export and the loaded library's version and functions when the game starts.

## Configure the game client

In the portal, create a product and a game client with permission to use Connect, lobbies and P2P. In Project Settings under `epic_online_services`, enter `product_id`, `sandbox_id`, `deployment_id`, `client_id` and `client_secret`. These values ship in the game. Use an untrusted game client with only the permissions the game needs. Keep server credentials out of the project.

## Export a game

The Android Gradle template enables core library desugaring for Epic's AAR and supplies its login URL scheme (`eos.` followed by the lowercased client ID). If you maintain a custom Gradle build, regenerate it from the matching Purr templates after backing up your changes. Epic works independently of the Google Play export options.

Enable `platforms/epic_online_services` on each export preset that needs the runtime. You can enable [Steam](steam.md) on the same desktop preset. Android needs Gradle Build, a 64-bit architecture, internet access and Purr's Android templates. The iOS export stages Epic's framework under the project's generated data directory for Xcode. Keep generated files out of source control. EOS is unavailable on tvOS and visionOS.

## Try a match

Open `samples/eos` and configure it as above. Use two devices on the same deployment.

1. Sign in on each device. Create a public lobby on the first device.
2. On the second device, join by lobby ID. Send a greeting and check the first device receives it.
3. Leave the lobby on the second device. Copy its Product User ID into the first device's invitation field and send an invite.
4. Accept the invitation on the second device and try another greeting.

Here is the host side of a four-player public match.

```gdscript
func host() -> void:
    if not EpicOnlineServices.is_available():
        return
    var login: Dictionary = await EpicOnlineServices.authenticate(
        EpicOnlineServices.DEVICE_ID, "", "Player", true)
    if not login.ok:
        push_warning(login.message)
        return
    var lobby: Dictionary = await EpicOnlineServices.create_lobby(4, true)
    if not lobby.ok:
        push_warning(lobby.message)
        return
    var peer := EOSMultiplayerPeer.new()
    if peer.create() == OK:
        multiplayer.multiplayer_peer = peer
```

Device sign-in is handy for testing. Its identity stays on that device. The final argument explicitly allows creating a Product User ID for a new identity. For platform sign-in, configure the identity provider in the portal and pass a fresh Epic, Apple or Google ID token or a Steam session ticket. For Steam, request a Web API ticket with `Steam.getAuthTicketForWebApi()` using the service identity configured for Epic. On a successful `get_ticket_for_web_api` callback pass `ticket_buffer.slice(0, ticket_size).hex_encode()` with `STEAM_SESSION_TICKET`. Keep the ticket valid while in use.

Await each request before starting another. Handle `authentication_expiring` by calling `authenticate()` again with fresh credentials for the same user and `create_user` set to false. After `signed_out`, sign in again and rejoin.

## Join and play

- `create_lobby(4)` creates an invite-only lobby. Pass true as the second argument to list it publicly. Use `find_lobbies()` for open public lobby IDs and `join_lobby(id)` to join one. Handle a lobby filling up between search and join.
- Invite with `invite_player(product_user_id)`. Show the player a choice when `invite_received` fires and pass its invitation ID to `accept_invite()`. This uses EOS Product User IDs. The game supplies the player list and invitation UI.
- Create a peer after joining. The owner is peer 1. On `lobby_changed` check the owner. If it changes, recreate the peer on each device and restore game state. The sample demonstrates replacing the peer.
- Call `leave_lobby()` before joining another lobby. A lost lobby closes its peer.


## Troubleshooting

If `is_available()` returns false, check the SDK path and minimum version, then check all five client settings. In an exported game, confirm that the preset includes EOS. If authentication works but a lobby is missing, check the deployment, visibility and available slots. Invite-only lobbies don't appear in public search results.
