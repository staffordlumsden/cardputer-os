#!/usr/bin/env python3
"""Interactive full-flash backup and restore utility for Cardputer ADV."""

from __future__ import annotations

import argparse
import datetime as dt
import glob
import hashlib
import json
import os
from pathlib import Path
import re
import shlex
import shutil
import subprocess
import sys
from typing import Iterable


CHIP = "esp32s3"
EXPECTED_FLASH_SIZE = 8 * 1024 * 1024
REPO_ROOT = Path(__file__).resolve().parents[1]
DEFAULT_BACKUP_ROOT = REPO_ROOT.parent / "Cardputer Backups"
PORT_PATTERNS = (
    "/dev/cu.usbmodem*",
    "/dev/cu.usbserial*",
    "/dev/cu.SLAB_USBtoUART*",
    "/dev/cu.wchusbserial*",
)


class RecoveryError(RuntimeError):
    """A recoverable validation or tool error."""


def python_from_script_shebang(script: str | Path) -> str | None:
    """Return a usable absolute Python path from a command's shebang."""
    try:
        lines = Path(script).resolve().read_text(encoding="utf-8").splitlines()
    except (OSError, UnicodeError):
        return None
    first_line = lines[0].strip() if lines else ""
    if not first_line.startswith("#!"):
        return None
    parts = shlex.split(first_line[2:])
    if len(parts) != 1:
        return None
    interpreter = Path(parts[0])
    return str(interpreter) if interpreter.is_file() else None


def find_esptool() -> list[str]:
    configured = os.environ.get("CARDPUTER_ESPTOOL")
    if configured:
        command = shlex.split(configured)
        if not command:
            raise RecoveryError("CARDPUTER_ESPTOOL is empty")
        return command

    pio_esptool = Path.home() / ".platformio/packages/tool-esptoolpy/esptool.py"
    if pio_esptool.is_file():
        for name in ("pio", "platformio"):
            pio = shutil.which(name)
            pio_python = python_from_script_shebang(pio) if pio else None
            if pio_python:
                return [pio_python, str(pio_esptool)]

        legacy_python = Path.home() / ".platformio/penv/bin/python"
        if legacy_python.is_file():
            return [str(legacy_python), str(pio_esptool)]

    for name in ("esptool", "esptool.py"):
        executable = shutil.which(name)
        if executable:
            return [executable]

    raise RecoveryError(
        "esptool was not found. Install it or set CARDPUTER_ESPTOOL to its command."
    )


def run(command: list[str], *, capture: bool = False) -> str:
    printable = " ".join(shlex.quote(part) for part in command)
    print(f"\n$ {printable}", flush=True)
    result = subprocess.run(
        command,
        check=False,
        text=True,
        stdout=subprocess.PIPE if capture else None,
        stderr=subprocess.STDOUT if capture else None,
    )
    output = result.stdout or ""
    if capture and output:
        print(output, end="" if output.endswith("\n") else "\n")
    if result.returncode != 0:
        raise RecoveryError(f"command failed with exit code {result.returncode}")
    return output


def esptool_command(
    esptool: list[str], port: str, operation: Iterable[str], *, baud: int | None = None
) -> list[str]:
    command = [*esptool, "--chip", CHIP, "--port", port]
    if baud:
        command.extend(("--baud", str(baud)))
    command.extend(operation)
    return command


def discover_ports() -> list[str]:
    ports: set[str] = set()
    for pattern in PORT_PATTERNS:
        ports.update(glob.glob(pattern))
    return sorted(ports, key=lambda value: ("usbmodem" not in value, value))


def choose_port(requested: str | None) -> str:
    if requested:
        if not Path(requested).exists():
            raise RecoveryError(f"serial device does not exist: {requested}")
        return requested

    ports = discover_ports()
    if not ports:
        entered = input("Serial device path: ").strip()
        if not entered or not Path(entered).exists():
            raise RecoveryError("no valid serial device selected")
        return entered

    print("\nDetected serial devices:")
    for index, port in enumerate(ports, 1):
        print(f"  {index}. {port}")
    answer = input(f"Select device [1]: ").strip()
    if not answer:
        return ports[0]
    try:
        return ports[int(answer) - 1]
    except (ValueError, IndexError) as exc:
        raise RecoveryError("invalid serial-device selection") from exc


def parse_mac(output: str) -> str | None:
    match = re.search(r"\bMAC:\s*([0-9a-f]{2}(?::[0-9a-f]{2}){5})\b", output, re.I)
    return match.group(1).lower() if match else None


def parse_flash_size(output: str) -> int | None:
    match = re.search(r"Detected flash size:\s*(\d+)\s*(KB|MB)\b", output, re.I)
    if not match:
        return None
    multiplier = 1024 if match.group(2).upper() == "KB" else 1024 * 1024
    return int(match.group(1)) * multiplier


def probe_device(esptool: list[str], port: str) -> dict[str, object]:
    print("\nVerifying the target as an ESP32-S3 Cardputer-class device...")
    mac_output = run(esptool_command(esptool, port, ["read-mac"]), capture=True)
    flash_output = run(esptool_command(esptool, port, ["flash-id"]), capture=True)
    flash_size = parse_flash_size(flash_output)
    if flash_size != EXPECTED_FLASH_SIZE:
        found = "unknown" if flash_size is None else f"{flash_size} bytes"
        raise RecoveryError(
            f"expected an 8 MiB flash device, but esptool reported {found}; refusing"
        )
    return {
        "chip": CHIP,
        "mac": parse_mac(mac_output),
        "flash_size": flash_size,
        "port": port,
    }


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def timestamp() -> str:
    return dt.datetime.now().astimezone().strftime("%Y%m%dT%H%M%S%z")


def make_backup(
    esptool: list[str], port: str, backup_root: Path, *, already_probed: bool = False
) -> Path:
    device = (
        {"chip": CHIP, "mac": None, "flash_size": EXPECTED_FLASH_SIZE, "port": port}
        if already_probed
        else probe_device(esptool, port)
    )
    stamp = timestamp()
    folder = backup_root / f"{stamp}-cardputer-adv-full-flash"
    folder.mkdir(parents=True, exist_ok=False)
    partial = folder / "cardputer-adv-full-flash-8MiB.bin.partial"
    image = folder / "cardputer-adv-full-flash-8MiB.bin"

    try:
        run(
            esptool_command(
                esptool,
                port,
                [
                    "read-flash",
                    "--no-progress",
                    "0x0",
                    hex(EXPECTED_FLASH_SIZE),
                    str(partial),
                ],
                baud=460800,
            )
        )
        if partial.stat().st_size != EXPECTED_FLASH_SIZE:
            raise RecoveryError(
                f"backup is {partial.stat().st_size} bytes; expected {EXPECTED_FLASH_SIZE}"
            )
        partial.rename(image)
        digest = sha256(image)
        (folder / f"{image.name}.sha256").write_text(
            f"{digest}  {image.name}\n", encoding="utf-8"
        )
        metadata = {
            "schema_version": 1,
            "created_at": dt.datetime.now().astimezone().isoformat(),
            "image": image.name,
            "sha256": digest,
            **device,
        }
        (folder / "metadata.json").write_text(
            json.dumps(metadata, indent=2, sort_keys=True) + "\n", encoding="utf-8"
        )
    except Exception:
        if partial.exists():
            partial.unlink()
        raise

    print("\nBackup complete:")
    print(f"  Image:  {image}")
    print(f"  SHA-256: {digest}")
    print("  Note: the full image may contain saved Wi-Fi credentials; keep it private.")
    return image


def backup_images(backup_root: Path) -> list[Path]:
    return sorted(
        backup_root.glob("**/cardputer-adv-full-flash-8MiB.bin"),
        key=lambda path: path.stat().st_mtime,
        reverse=True,
    ) if backup_root.exists() else []


def choose_backup(backup_root: Path, requested: Path | None) -> Path:
    if requested:
        image = requested.expanduser().resolve()
        if not image.is_file():
            raise RecoveryError(f"backup image does not exist: {image}")
        return image

    images = backup_images(backup_root)
    if not images:
        entered = input("Full path to backup .bin: ").strip()
        if not entered:
            raise RecoveryError("no backup selected")
        return choose_backup(backup_root, Path(entered))

    print("\nAvailable full-flash backups (newest first):")
    for index, image in enumerate(images, 1):
        print(f"  {index}. {image}")
    print("  m. enter another path")
    answer = input("Select backup [1]: ").strip().lower()
    if not answer:
        return images[0]
    if answer == "m":
        entered = input("Full path to backup .bin: ").strip()
        return choose_backup(backup_root, Path(entered))
    try:
        return images[int(answer) - 1]
    except (ValueError, IndexError) as exc:
        raise RecoveryError("invalid backup selection") from exc


def load_metadata(image: Path) -> dict[str, object]:
    metadata_path = image.parent / "metadata.json"
    if not metadata_path.is_file():
        return {}
    try:
        return json.loads(metadata_path.read_text(encoding="utf-8"))
    except (json.JSONDecodeError, OSError) as exc:
        raise RecoveryError(f"invalid backup metadata: {metadata_path}") from exc


def verify_backup_file(image: Path) -> tuple[str, dict[str, object]]:
    if image.stat().st_size != EXPECTED_FLASH_SIZE:
        raise RecoveryError(
            f"restore image is {image.stat().st_size} bytes; expected {EXPECTED_FLASH_SIZE}"
        )
    digest = sha256(image)
    metadata = load_metadata(image)
    expected = metadata.get("sha256")
    if expected and expected != digest:
        raise RecoveryError("backup SHA-256 does not match metadata; refusing restore")

    checksum_path = image.parent / f"{image.name}.sha256"
    if checksum_path.is_file():
        checksum = checksum_path.read_text(encoding="utf-8").split()[0].lower()
        if checksum != digest:
            raise RecoveryError("backup SHA-256 does not match checksum file; refusing restore")
    return digest, metadata


def restore_backup(
    esptool: list[str], port: str, backup_root: Path, requested: Path | None
) -> None:
    image = choose_backup(backup_root, requested)
    digest, metadata = verify_backup_file(image)
    device = probe_device(esptool, port)

    source_mac = metadata.get("mac")
    target_mac = device.get("mac")
    if source_mac and target_mac and source_mac != target_mac:
        print(f"\nWARNING: backup MAC {source_mac} differs from device MAC {target_mac}.")
        phrase = input("Type RESTORE DIFFERENT DEVICE to continue: ").strip()
        if phrase != "RESTORE DIFFERENT DEVICE":
            raise RecoveryError("restore cancelled")

    print("\nSelected full-chip restore:")
    print(f"  Device: {port} ({target_mac or 'MAC unavailable'})")
    print(f"  Image:  {image}")
    print(f"  SHA-256: {digest}")
    print("This overwrites firmware, partitions, NVS credentials and device data.")

    safety = input("Create a fresh safety backup first? [Y/n]: ").strip().lower()
    if safety not in ("n", "no"):
        make_backup(esptool, port, backup_root)

    phrase = input("Type RESTORE to overwrite the entire 8 MiB flash: ").strip()
    if phrase != "RESTORE":
        raise RecoveryError("restore cancelled")

    run(
        esptool_command(
            esptool,
            port,
            [
                "write-flash",
                "--no-progress",
                "--flash-size",
                "keep",
                "0x0",
                str(image),
            ],
            baud=460800,
        )
    )
    run(
        esptool_command(
            esptool, port, ["verify-flash", "0x0", str(image)], baud=460800
        )
    )
    print("\nRestore and full-image verification completed.")


def list_backups(backup_root: Path) -> None:
    images = backup_images(backup_root)
    if not images:
        print(f"No full-flash backups found under {backup_root}")
        return
    for image in images:
        print(f"{sha256(image)}  {image}")


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Back up or restore the complete 8 MiB flash of a Cardputer ADV."
    )
    actions = parser.add_mutually_exclusive_group()
    actions.add_argument("--backup", action="store_true", help="create a backup")
    actions.add_argument("--restore", type=Path, metavar="IMAGE", help="restore IMAGE")
    actions.add_argument("--list", action="store_true", help="list known backups")
    parser.add_argument("--port", help="serial device, for example /dev/cu.usbmodem13401")
    parser.add_argument(
        "--backup-root", type=Path, default=DEFAULT_BACKUP_ROOT, help="backup directory"
    )
    return parser.parse_args()


def interactive_action() -> str:
    print("\nCardputer ADV recovery")
    print("  1. Back up complete 8 MiB flash")
    print("  2. Restore a complete 8 MiB backup")
    print("  3. List backups")
    print("  q. Quit")
    answer = input("Select [1]: ").strip().lower() or "1"
    return {"1": "backup", "2": "restore", "3": "list", "q": "quit"}.get(
        answer, "invalid"
    )


def main() -> int:
    os.umask(0o077)
    args = parse_args()
    backup_root = args.backup_root.expanduser().resolve()
    if args.backup:
        action = "backup"
    elif args.restore:
        action = "restore"
    elif args.list:
        action = "list"
    else:
        action = interactive_action()
    if action == "quit":
        return 0
    if action == "invalid":
        raise RecoveryError("invalid action")
    if action == "list":
        list_backups(backup_root)
        return 0

    esptool = find_esptool()
    port = choose_port(args.port)
    print("If automatic connection fails, hold G0 while pressing reset, then retry.")
    if action == "backup":
        make_backup(esptool, port, backup_root)
    else:
        restore_backup(esptool, port, backup_root, args.restore)
    return 0


if __name__ == "__main__":
    try:
        raise SystemExit(main())
    except (RecoveryError, KeyboardInterrupt) as exc:
        print(f"\nStopped: {exc}", file=sys.stderr)
        raise SystemExit(1)
