def can_build(env, platform):
    env.module_add_dependencies("play_games", ["purr"])
    return True


def configure(env):
    pass


def get_doc_classes():
    return ["PlayGames", "GooglePlayStore", "GooglePlay"]


def get_doc_path():
    return "doc_classes"
