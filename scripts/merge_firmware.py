#!/usr/bin/env python3
"""Package PlatformIO ESP32-C3 build outputs into OTA + merged factory binaries."""

import argparse
import glob
import hashlib
import json
import os
import re
import shutil
import subprocess
import sys


def read_fw_version(config_path: str) -> str:
    with open(config_path, "r", encoding="utf-8") as f:
        match = re.search(r'#define\s+FW_VERSION\s+"([^"]+)"', f.read())
    if not match:
        raise RuntimeError(f"Could not find FW_VERSION in {config_path}")
    return match.group(1).strip()


def find_file(candidates: list[str], label: str, required: bool = True, build_dir: str | None = None) -> str | None:
    for pattern in candidates:
        matches = sorted(glob.glob(pattern, recursive=True))
        if matches:
            return matches[0]
    if not required:
        return None
    listing = ""
    if build_dir and os.path.isdir(build_dir):
        listing = f" Build dir contents: {sorted(os.listdir(build_dir))}"
    raise FileNotFoundError(f"Could not locate {label}. Checked: {candidates}.{listing}")


def sha256_file(path: str) -> str:
    h = hashlib.sha256()
    with open(path, "rb") as f:
        for chunk in iter(lambda: f.read(65536), b""):
            h.update(chunk)
    return h.hexdigest()


def get_esptool_cmd(pio_home: str) -> list[str]:
    esptool_candidates = [
        os.path.join(pio_home, "packages", "tool-esptoolpy", "esptool.py"),
        os.path.join(pio_home, "packages", "tool-esptoolpy", "esptool"),
    ]
    esptool_bin = next((p for p in esptool_candidates if os.path.isfile(p)), None)

    if esptool_bin and esptool_bin.endswith(".py"):
        return [sys.executable, esptool_bin]
    if esptool_bin:
        return [esptool_bin]
    if shutil.which("esptool.py"):
        return [shutil.which("esptool.py")]
    if shutil.which("esptool"):
        return [shutil.which("esptool")]
    return [sys.executable, "-m", "esptool"]


def build_bootloader_from_elf(pio_home: str, elf_path: str, out_path: str) -> str:
    cmd = get_esptool_cmd(pio_home) + [
        "--chip",
        "esp32c3",
        "elf2image",
        "--flash_mode",
        "dio",
        "--flash_freq",
        "80m",
        "--flash_size",
        "4MB",
        "-o",
        out_path,
        elf_path,
    ]
    print("Building bootloader.bin from ELF:", " ".join(cmd))
    subprocess.run(cmd, check=True)
    return out_path


def run_esptool_merge(
    pio_home: str,
    out_path: str,
    bootloader: str,
    partitions: str,
    boot_app0: str,
    app_bin: str,
) -> None:
    cmd = get_esptool_cmd(pio_home) + [
        "--chip",
        "esp32c3",
        "merge_bin",
        "-o",
        out_path,
        "--flash_mode",
        "dio",
        "--flash_freq",
        "80m",
        "--flash_size",
        "4MB",
        "0x0",
        bootloader,
        "0x8000",
        partitions,
        "0xe000",
        boot_app0,
        "0x10000",
        app_bin,
    ]

    print("Running:", " ".join(cmd))
    subprocess.run(cmd, check=True)


def main() -> int:
    parser = argparse.ArgumentParser(
        description="Build versioned OTA and merged factory firmware binaries."
    )
    parser.add_argument(
        "--project-dir",
        default=os.path.dirname(os.path.dirname(os.path.abspath(__file__))),
        help="Path to the PlatformIO project root.",
    )
    parser.add_argument(
        "--env",
        default="esp32-c3-supermini",
        help="PlatformIO build environment name.",
    )
    parser.add_argument(
        "--version",
        default=None,
        help="Version string (without leading 'v'). Defaults to FW_VERSION in include/config.h.",
    )
    parser.add_argument(
        "--variant",
        default="",
        help="Optional screen/hardware variant tag (e.g. '1.28-gc9a01' or '2.1-gc9b72').",
    )
    parser.add_argument(
        "--append-checksums",
        action="store_true",
        help="Append to SHA256SUMS.txt instead of overwriting it.",
    )
    parser.add_argument(
        "--out-dir",
        default="dist",
        help="Output directory for packaged firmware artifacts.",
    )
    args = parser.parse_args()

    project_dir = os.path.abspath(args.project_dir)
    build_dir = os.path.join(project_dir, ".pio", "build", args.env)
    pio_home = os.environ.get("PLATFORMIO_CORE_DIR") or os.path.expanduser("~/.platformio")

    raw_version = args.version or read_fw_version(
        os.path.join(project_dir, "include", "config.h")
    )
    clean_version = raw_version.lstrip("v")
    safe_version = re.sub(r"[^0-9A-Za-z._-]", "_", clean_version)
    safe_variant = re.sub(r"[^0-9A-Za-z._-]", "_", args.variant.strip()) if args.variant else ""
    variant_part = f"-{safe_variant}" if safe_variant else ""

    bootloader = find_file(
        [
            os.path.join(build_dir, "bootloader.bin"),
            os.path.join(build_dir, "bootloader*.bin"),
            os.path.join(pio_home, "packages", "framework-arduinoespressif32*", "**", "esp32c3", "**", "bootloader_dio_80m.bin"),
            os.path.join(pio_home, "packages", "framework-arduinoespressif32*", "**", "esp32c3", "**", "bootloader*.bin"),
        ],
        "bootloader.bin",
        required=False,
    )
    if not bootloader:
        bootloader_elf = find_file(
            [
                os.path.join(pio_home, "packages", "framework-arduinoespressif32*", "**", "esp32c3", "**", "bootloader_dio_80m.elf"),
                os.path.join(pio_home, "packages", "framework-arduinoespressif32*", "**", "esp32c3", "**", "bootloader*.elf"),
            ],
            "bootloader.bin or bootloader_dio_80m.elf",
            build_dir=build_dir,
        )
        os.makedirs(build_dir, exist_ok=True)
        bootloader = build_bootloader_from_elf(
            pio_home=pio_home,
            elf_path=bootloader_elf,
            out_path=os.path.join(build_dir, "bootloader.bin"),
        )

    partitions = find_file(
        [os.path.join(build_dir, "partitions.bin")],
        "partitions.bin",
        build_dir=build_dir,
    )
    boot_app0 = find_file(
        [
            os.path.join(pio_home, "packages", "framework-arduinoespressif32*", "**", "boot_app0.bin"),
        ],
        "boot_app0.bin",
        build_dir=build_dir,
    )
    app_bin = find_file(
        [
            os.path.join(build_dir, "firmware_v*.bin"),
            os.path.join(build_dir, "firmware.bin"),
        ],
        "compiled firmware binary",
        build_dir=build_dir,
    )

    out_dir = os.path.abspath(args.out_dir)
    os.makedirs(out_dir, exist_ok=True)

    ota_name = f"flightclock-v{safe_version}{variant_part}-ota.bin"
    factory_name = f"flightclock-v{safe_version}{variant_part}-factory.bin"
    ota_path = os.path.join(out_dir, ota_name)
    factory_path = os.path.join(out_dir, factory_name)

    shutil.copy2(app_bin, ota_path)
    run_esptool_merge(
        pio_home=pio_home,
        out_path=factory_path,
        bootloader=bootloader,
        partitions=partitions,
        boot_app0=boot_app0,
        app_bin=app_bin,
    )

    manifest = {
        "name": f"ESP32-C3 Flight Clock{f' ({safe_variant})' if safe_variant else ''}",
        "version": f"v{safe_version}",
        "new_install_prompt_erase": True,
        "builds": [
            {
                "chipFamily": "ESP32-C3",
                "parts": [{"path": factory_name, "offset": 0}],
            }
        ],
    }
    manifest_name = f"manifest{variant_part}.json"
    manifest_path = os.path.join(out_dir, manifest_name)
    with open(manifest_path, "w", encoding="utf-8") as f:
        json.dump(manifest, f, indent=2)
        f.write("\n")

    checksum_lines = [
        f"{sha256_file(factory_path)}  {factory_name}",
        f"{sha256_file(ota_path)}  {ota_name}",
    ]
    checksum_path = os.path.join(out_dir, "SHA256SUMS.txt")
    mode = "a" if args.append_checksums else "w"
    with open(checksum_path, mode, encoding="utf-8") as f:
        f.write("\n".join(checksum_lines) + "\n")

    print("Packaged firmware artifacts:")
    for line in checksum_lines:
        print(" ", line)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
