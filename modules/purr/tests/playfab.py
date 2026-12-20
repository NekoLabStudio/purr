"""Exercise the editor's PlayFab REST client against a loopback fixture."""
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
import json
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import threading
import uuid


class Service(BaseHTTPRequestHandler):
    objects = {}
    version = 7
    writes = 0
    restore_reads = 0
    restoring = False
    errors = []

    def do_POST(self):
        try:
            body = json.loads(self.rfile.read(int(self.headers["Content-Length"])))
            assert "X-SecretKey" not in self.headers
            status, result = self.route(body)
        except Exception as exc:
            self.errors.append((self.path, repr(exc)))
            status, result = 400, "BadRequest"
        reply = {"code": status, "data" if status == 200 else "error": result}
        self.send_response(status)
        self.send_header("Content-Type", "application/json")
        payload = json.dumps(reply).encode()
        self.send_header("Content-Length", str(len(payload)))
        self.end_headers()
        self.wfile.write(payload)

    def route(self, body):
        if self.path == "/Client/LoginWithCustomID":
            assert not body["CreateAccount"] and "X-Authorization" not in self.headers
            user = body["CustomId"]
            return 200, {"PlayFabId": user, "SessionTicket": "session-" + user,
                         "EntityToken": {"EntityToken": "token-" + user,
                                         "Entity": {"Id": user, "Type": "title_player_account"}}}
        if self.path.startswith("/Client/LoginWith"):
            expected = {
                "/Client/LoginWithApple": {"IdentityToken": "apple"},
                "/Client/LoginWithGooglePlayGamesServices": {"ServerAuthCode": "google"},
                "/Client/LoginWithSteam": {"SteamTicket": "aabb", "TicketIsServiceSpecific": True},
            }
            assert body == {"TitleId": "0000000000000000", "CreateAccount": True, **expected[self.path]}
            return 400, "AccountNotFound"
        if self.path.startswith("/Client/"):
            assert self.headers["X-Authorization"] == "session-A"
            assert "X-EntityToken" not in self.headers
            if self.path == "/Client/GetTitleData":
                return 200, {"Data": {"mode": "test"}}
            if self.path == "/Client/LinkApple":
                assert not body["ForceLink"] and body["IdentityToken"] == "apple"
                return 200, {}
            if self.path == "/Client/GetFriendsList":
                return 401, "InvalidSessionTicket"
            raise ValueError(self.path)
        assert "X-Authorization" not in self.headers
        user = self.headers["X-EntityToken"].removeprefix("token-")
        key = {"Id": user, "Type": "title_player_account"}
        if self.path == "/Object/GetObjects":
            assert body["Entity"] == key
            if user == "D":
                return 200, {"Entity": {"Id": "A", "Type": "title_player_account"},
                             "ProfileVersion": self.version, "Objects": self.objects["A"]}
            if user == "C":
                return 200, {"ProfileVersion": self.version, "Objects": {"PurrSaves": {}}}
            if self.restoring:
                Service.restore_reads += 1
                if self.restore_reads == 2:
                    # Another device wrote a different, valid revision of this slot.
                    slots = self.objects[user]["PurrSaves"]["DataObject"]
                    slots["purr_m-one"] = slots["purr_m-two"]
                    Service.version += 1
            return 200, {"Entity": key, "ProfileVersion": self.version, "Objects": self.objects.get(user, {})}
        if self.path == "/Object/SetObjects":
            assert body["Entity"] == key and body["ExpectedProfileVersion"] == self.version
            Service.version += 1
            Service.writes += 1
            if self.writes == 1:
                return 400, "EntityProfileVersionMismatch"
            obj, = body["Objects"]
            assert obj["ObjectName"] == "PurrSaves" and user == "A"
            assert len(obj["DataObject"]) == 2
            self.objects[user] = {"PurrSaves": obj}
            return 200, {"SetResults": [{"SetResult": "Created"}]}
        if self.path == "/Statistic/UpdateStatistics":
            return 400, "EntityTokenRevoked"
        if self.path == "/Lobby/CreateLobby":
            assert not body["UseConnections"] and body["Owner"] == key
            assert body["Members"] == [{"MemberEntity": key}]
        elif self.path == "/Match/CreateMatchmakingTicket":
            assert body["Creator"]["Entity"] == key
        elif self.path == "/Event/WriteTelemetryEvents":
            assert [entry["Name"] for entry in body["Events"]] == ["a", "b"]
        elif self.path not in ("/Catalog/SearchItems", "/Inventory/GetInventoryItems",
                               "/Statistic/GetStatistics", "/Leaderboard/GetLeaderboard",
                               "/CloudScript/ExecuteFunction", "/MultiplayerServer/RequestMultiplayerServer"):
            raise ValueError(self.path)
        return 200, {}


with tempfile.TemporaryDirectory() as temp, ThreadingHTTPServer(("127.0.0.1", 0), Service) as server:
    threading.Thread(target=server.serve_forever, daemon=True).start()
    project = Path(temp)
    (project / "project.godot").write_text(f'''config_version=5
[application]
config/name="PlayFab test {uuid.uuid4().hex}"
[playfab]
title_id="0000000000000000"
[saves]
backend="playfab"
sync_controls=false
synced_options=PackedStringArray("game/subtitles")
[options]
game/subtitles=false
''')
    (project / "test.gd").write_bytes(Path(__file__).with_suffix(".gd").read_bytes())
    env = {**os.environ, "PURR_PLAYFAB_TEST_PORT": str(server.server_port)}
    editor = sys.argv[1] if len(sys.argv) > 1 else "purr"
    if os.name == "nt":
        # Keep the fixture beside an isolated copy of the editor. The runtime
        # comes from a different directory, just as in a release installation.
        source = Path(shutil.which(editor) or editor).resolve()
        binary = source.with_name(source.name.replace(".console.exe", ".exe"))
        tools = project / "tools"
        tools.mkdir()
        (tools / ".gdignore").touch()
        shutil.copy2(binary, tools)
        editor = shutil.copy2(source, tools) if source != binary else tools / binary.name
        library = tools / "purr_party.dll"
        subprocess.run(["g++", "-std=c++17", "-static", "-shared", Path(__file__).with_name("party_fixture.cpp"),
                        "-o", library], check=True)
        shutil.copy2(library, project / "PartyWin.dll")
        env["PLAYFAB_PARTY_PATH"] = temp
    result = subprocess.run([editor, "--headless", "--path", temp, "-s", "test.gd"],
                            env=env, timeout=35, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    print(result.stdout)
    assert not Service.errors, Service.errors
    assert result.returncode == 0 and "PlayFab tests passed" in result.stdout and Service.writes == 2

    Service.restoring = True
    config = project / "project.godot"
    config.write_text(config.read_text().replace("PlayFab test", "PlayFab restore"))
    result = subprocess.run([editor, "--headless", "--path", temp, "-s", "test.gd"],
                            env={**env, "PURR_PLAYFAB_RESTORE": "1"}, timeout=35,
                            stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    print(result.stdout)
    assert not Service.errors, Service.errors
    assert result.returncode == 0 and "PlayFab restore passed" in result.stdout and Service.writes == 2
