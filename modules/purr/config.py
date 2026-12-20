def can_build(env, platform):
    env.module_add_dependencies("purr", ["controls", "options"] + (["zip"] if env.editor_build else []))
    return True


def configure(env):
    pass


def get_doc_classes():
    return ["PlayFab", "PlayFabMultiplayerPeer", "EpicOnlineServices", "EOSMultiplayerPeer", "LocalPlayers", "LocalPlayer", "Saves", "PlayerSaves"]


def get_doc_path():
    return "doc_classes"
