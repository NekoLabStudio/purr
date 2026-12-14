"""Generate private typed forwarders from the Steamworks C declarations at build time."""
from pathlib import Path
import re
import sys

# Non-flat entry points used by GodotSteam and the SDK's inline accessors.
extra = {
    "SteamAPI_GetHSteamUser", "SteamAPI_GetHSteamPipe", "SteamAPI_IsSteamRunning",
    "SteamAPI_RegisterCallback", "SteamAPI_UnregisterCallback", "SteamAPI_RegisterCallResult",
    "SteamAPI_UnregisterCallResult", "SteamAPI_ReleaseCurrentThreadMemory", "SteamAPI_RestartAppIfNecessary",
    "SteamAPI_RunCallbacks", "SteamAPI_Shutdown", "SteamInternal_ContextInit", "SteamInternal_CreateInterface",
    "SteamInternal_FindOrCreateUserInterface", "SteamInternal_SteamAPI_Init",
}


def generate(headers):
    symbols = {}
    for header in headers:
        for line in header.read_text(encoding="utf-8-sig").splitlines():
            match = re.match(r"S_API (.+?)\b(Steam\w+)\((.*)\);", line)
            if not match:
                continue
            ret, name, params = match.groups()
            if header.name != "steam_api_flat.h" and name not in extra:
                continue
            symbols[name] = (ret.strip(), params.strip())
    if not extra.issubset(symbols):
        raise ValueError(f"Missing Steamworks declarations: {extra - symbols.keys()}")
    for name, (ret, params) in symbols.items():
        args = ", ".join(re.search(r"(\w+)\s*$", arg)[1] for arg in params.split(",") if arg.strip())
        yield f"static decltype(&{name}) ptr_{name} = nullptr;"
        yield f'extern "C" {ret} {name}({params}) {{'
        yield f"    if (ptr_{name}) return ptr_{name}({args});"
        if name == "SteamInternal_SteamAPI_Init":
            yield '    if (pOutErrMsg) strcpy(*pOutErrMsg, "Steamworks runtime missing or incompatible.");'
            yield "    return k_ESteamAPIInitResult_FailedGeneric;"
        elif name == "SteamInternal_ContextInit":
            # Inline accessors dereference the returned address.
            yield "    static void *empty = nullptr; return &empty;"
        elif ret.split()[0] != "void" or "*" in ret:
            yield "    return {};"
        yield "}"
    yield "static bool bind_steam(void *library) {"
    for name in symbols:
        yield f'    if (!bind_symbol(library, "{name}", ptr_{name})) return false;'
    yield "    return true;"
    yield "}"


if __name__ == "__main__":
    Path(sys.argv[1]).write_text("\n".join(generate(map(Path, sys.argv[2:]))) + "\n", encoding="utf-8")
