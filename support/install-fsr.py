#!/usr/bin/env python3
"""Install the unmodified x64 FSR runtime and its notices beside a Windows editor or templates."""

import argparse
import hashlib
from pathlib import Path
from tempfile import TemporaryDirectory
from urllib.request import urlopen


# AMD FSR SDK 2.4.0. Never combine a loader and provider from different packages.
ORIGIN = "https://raw.githubusercontent.com/GPUOpen-LibrariesAndSDKs/FidelityFX-SDK/7539ae8b6568ad29ed78a753404351daf3b5cca7/"
BIN = "Kits/FidelityFX/signedbin/"
FILES = {
    "fsr-license.md": ("docs/license.md", "410f9c138e766e846acf2dc93db768198def0293a017d7e3296815b451688dbe"),
    "fsr-third-party.md": ("3rdpartynotice.md", "3b69b1a1011622557a81b55a9a211dd797d01b8160924a5ec51b4c3432d33a4f"),
    "amd_fidelityfx_loader_dx12.dll": (BIN, "e2191d3c0828be45eb8affd4e3ec0378f2293adc345b772a7170edcf3b021ecb"),
    "amd_fidelityfx_loader_vk.dll": (BIN, "38a56a01fb3565c0757d9f5c1e4e69de4b65e5f2e5769b323b200dc1f142bab9"),
    "amd_fidelityfx_upscaler_dx12.dll": (BIN, "aad4fccccb29084a655f9a4f9f613bd22c8c03fb4a0f8840148cc6543b4ccace"),
    "amd_fidelityfx_upscaler_vk.dll": (BIN, "4a7e895af6e0b615d40a84d59eb8c2b1054ad91cdd0c739567940270d51bdab7"),
}


def install(destination: Path) -> None:
    destination.mkdir(parents=True, exist_ok=True)
    with TemporaryDirectory(dir=destination) as temp:
        for name, (path, expected) in FILES.items():
            if (destination / name).is_file() and hashlib.sha256((destination / name).read_bytes()).hexdigest() == expected:
                continue
            url = ORIGIN + (BIN + name if path == BIN else path)
            digest = hashlib.sha256()
            with urlopen(url, timeout=90) as response, (Path(temp) / name).open("wb") as output:
                while chunk := response.read(1024 * 1024):
                    digest.update(chunk)
                    output.write(chunk)
            if digest.hexdigest() != expected:
                raise ValueError(f"Unexpected SHA-256 for {name}")
        for name in FILES:
            staged = Path(temp) / name
            if staged.exists():
                staged.replace(destination / name)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("destination", type=Path)
    install(parser.parse_args().destination)
