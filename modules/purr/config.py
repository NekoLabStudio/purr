def can_build(env, platform):
    env.module_add_dependencies("purr", ["controls", "options"])
    return True


def configure(env):
    pass


def get_doc_classes():
    return ["LocalPlayers", "LocalPlayer", "Saves", "PlayerSaves"]


def get_doc_path():
    return "doc_classes"
