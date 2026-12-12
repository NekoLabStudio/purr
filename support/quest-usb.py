#!/usr/bin/env python3
"""Switch a USB-connected Quest to NCM. Leave Mac network settings to the user."""

import argparse
import ipaddress
import os
from pathlib import Path
import re
import shutil
import subprocess
import time


def addresses(output):
    for line in output.splitlines():
        match = re.search(r"\binet ([0-9.]+/\d+)\b", line)
        if match:
            address = ipaddress.ip_interface(match[1])
            if 16 <= address.network.prefixlen <= 30:
                yield address


def interfaces():
    return {name for name in subprocess.check_output(["ifconfig", "-l"], text=True).split()
            if re.fullmatch("en[0-9]+", name)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("action", choices=["enable", "status", "restore"])
    parser.add_argument("--serial", help="USB serial from adb devices")
    args = parser.parse_args()
    sdk = Path(os.environ.get("ANDROID_HOME", Path.home() / "Library/Android/sdk"))
    adb = shutil.which("adb") or str(sdk / "platform-tools/adb")
    if not Path(adb).is_file():
        parser.error("Install Android SDK Platform Tools first.")
    devices = subprocess.check_output([adb, "devices", "-l"], text=True)
    serials = [line.split()[0] for line in devices.splitlines()
               if re.search(r"\sdevice\s+usb:", line)]
    if args.serial:
        serials = [s for s in serials if s == args.serial]
    if len(serials) != 1:
        parser.error("Connect and authorise one USB headset or select it with --serial.")
    device = [adb, "-s", serials[0], "shell"]

    def shell(*command, check=True):
        result = subprocess.run([*device, *command], timeout=5, capture_output=True, text=True, check=check)
        return result.stdout.strip()

    brand = shell("getprop", "ro.product.manufacturer").lower()
    model = shell("getprop", "ro.product.model").lower()
    if brand not in ("oculus", "meta", "meta platforms, inc.") or "quest" not in model:
        parser.error("The selected USB device does not identify as a Meta Quest.")
    if args.action == "restore":
        shell("svc", "usb", "setFunctions", check=False)
        print("Requested the default USB mode. Remove any Mac address alias you added.")
        return
    before = interfaces()
    if args.action == "enable":
        print("Requesting USB Ethernet. The headset may briefly disappear from adb.", flush=True)
        shell("svc", "usb", "setFunctions", "ncm", check=False)
    deadline = time.monotonic() + (20 if args.action == "enable" else 0)
    while True:
        address = next(addresses(shell("ip", "-o", "-4", "addr", "show", "usb0", check=False)), None)
        new = interfaces() - before
        if address and (new or args.action == "status" or time.monotonic() >= deadline):
            break
        if time.monotonic() >= deadline:
            parser.error("No usb0 IPv4 address. Check adb authorisation and NCM support. "
                         "Firmware requiring DHCP needs a separately configured network.")
        time.sleep(0.5)
    peer = next(ip for ip in address.network.hosts() if ip != address.ip)
    interface = next(iter(new)) if len(new) == 1 else "enX"
    print(f"Quest USB address {address}. Verify the interface with networksetup -listallhardwareports.")
    print("On the dedicated USB interface only, check that the subnet is unused and replace enX if needed.")
    print(f"sudo ifconfig {interface} inet {peer} netmask {address.netmask} alias")
    print(f"route -n get {address.ip}")
    print("To remove that address afterwards, run")
    print(f"sudo ifconfig {interface} inet {peer} -alias")


if __name__ == "__main__":
    main()
