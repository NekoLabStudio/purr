# Local game

Export signed builds to two Apple devices on the same trusted LAN. The project supplies a local network permission reason. Enable incoming and outgoing network connections in the Mac sandbox. The app uses Network.framework Bonjour over TCP for invitations and Godot ENet over UDP for gameplay. It requires neither Game Center nor an Internet service. Wi-Fi client isolation, blocked multicast, scoped link-local addresses and blocked UDP can prevent joining. A device acting as host must stay active.

Choose a nickname on each device, host on one, find games on the other, then ask to join. Decline an invitation, try again, approve and exchange greetings. Stop either device and try a new game. Repeat with permission denied, after changing network, with a 30-second invitation timeout, and with a third uninvited ENet client. An unsolicited connection must never reach the scene.

The host checks the one-use ticket through SceneMultiplayer before gameplay. This prevents accidental admissions. Plain TCP and ENet offer no protection against interception, impersonation or active attackers. Avoid personal information in names and game packets. Use a trusted authenticated transport for sensitive applications.

Run the headless checks with `purr --headless --path samples/nearby -s test.gd`. They do not request network access. Compile `modules/nearby/tests/invitation.cpp` with a C++17 compiler and run the resulting executable to exercise the packet format.
