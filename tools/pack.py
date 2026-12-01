#!/usr/bin/env python3
"""Build or verify a pinned OpenPak Xbox 360 bundle.

The packager never downloads or extracts upstream archives. It copies a reviewed
source tree, verifies every pinned hash, reserves one DashLaunch plugin slot and
writes a medium-specific manifest.
"""
from __future__ import annotations

import argparse
import difflib
import hashlib
import json
import os
import re
import shutil
import sys
import tempfile
from pathlib import Path, PurePosixPath

SCHEMA = 1
BUNDLE_MANIFEST = "openpak-bundle.json"
MODULE_DEST = "OpenPak/openpak.xex"
LAUNCH_DEST = "launch.ini"
SETUP_XEX_DEST = "Applications/OpenPakSetup/default.xex"
SETUP_INI_DEST = "OpenPak/setup.ini"
XEUNSHACKLE_DEST = "BadUpdatePayload/default.xex"
XEUNSHACKLE_BACKUP_DEST = "BadUpdatePayload/default.xex.openpak-original"
XEUNSHACKLE_STAGED_DEST = "OpenPak/xeunshackle-autoexit.xex"
RESERVED_DESTS = {
    MODULE_DEST,
    LAUNCH_DEST,
    SETUP_XEX_DEST,
    SETUP_INI_DEST,
    XEUNSHACKLE_BACKUP_DEST,
    XEUNSHACKLE_STAGED_DEST,
}
PLUGIN_PREFIX = {"hdd": "Hdd:", "usb": "Usb:"}
CREDENTIAL_PARTS = {"credential", "credentials", "secret", "secrets"}
CREDENTIAL_SUFFIXES = {".pem", ".pfx", ".p12"}


def default_setup_ini() -> bytes:
    """The safe first-run state: status only, no consent, no slot edit."""
    return (
        b"version=1\n"
        b"consent=0\n"
        b"enrollment=unlinked\n"
        b"action=status\n"
        b"last_result=first-run\n"
        b"module_version=\n"
    )


class PackError(Exception):
    """A bundle input, pin or output failed validation."""


def sha256_file(path: Path) -> tuple[str, int]:
    digest = hashlib.sha256()
    size = 0
    with path.open("rb") as stream:
        for chunk in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(chunk)
            size += len(chunk)
    return digest.hexdigest(), size


def sha256_bytes(data: bytes) -> str:
    return hashlib.sha256(data).hexdigest()


def load_json(path: Path):
    try:
        with path.open("r", encoding="utf-8") as stream:
            return json.load(stream)
    except (OSError, UnicodeDecodeError) as exc:
        raise PackError(f"cannot read {path}: {exc}") from exc
    except json.JSONDecodeError as exc:
        raise PackError(f"invalid JSON in {path}: {exc}") from exc


def write_atomic(target: Path, data: bytes) -> None:
    target.parent.mkdir(parents=True, exist_ok=True)
    descriptor, name = tempfile.mkstemp(prefix=target.name + ".", dir=target.parent)
    temporary = Path(name)
    try:
        with os.fdopen(descriptor, "wb") as stream:
            stream.write(data)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary, target)
    finally:
        if temporary.exists():
            temporary.unlink()


def copy_atomic(source: Path, target: Path) -> None:
    target.parent.mkdir(parents=True, exist_ok=True)
    descriptor, name = tempfile.mkstemp(prefix=target.name + ".", dir=target.parent)
    temporary = Path(name)
    try:
        with source.open("rb") as src, os.fdopen(descriptor, "wb") as dst:
            shutil.copyfileobj(src, dst)
            dst.flush()
            os.fsync(dst.fileno())
        os.replace(temporary, target)
    finally:
        if temporary.exists():
            temporary.unlink()


def write_json(path: Path, data) -> None:
    text = json.dumps(data, indent=2, sort_keys=True) + "\n"
    if str(path) == "-":
        sys.stdout.write(text)
        return
    write_atomic(path, text.encode("utf-8"))


def relative_path(value, field: str) -> str:
    if not isinstance(value, str) or not value:
        raise PackError(f"{field} must be a non-empty string")
    if "\\" in value:
        raise PackError(f"{field} must use forward slashes: {value!r}")
    pure = PurePosixPath(value)
    if pure.is_absolute() or any(part in ("", ".", "..") for part in pure.parts):
        raise PackError(f"{field} must be a clean relative path: {value!r}")
    if value != pure.as_posix():
        raise PackError(f"{field} is not canonical: {value!r}")
    return pure.as_posix()


def check_secret_path(value: str, field: str) -> None:
    pure = PurePosixPath(value.lower())
    if any(part in CREDENTIAL_PARTS for part in pure.parts):
        raise PackError(f"{field} looks like credential storage: {value!r}")
    if pure.suffix in CREDENTIAL_SUFFIXES:
        raise PackError(f"{field} looks like a key store: {value!r}")


def source_file(root: Path, rel: str) -> Path:
    path = root / rel
    if path.is_symlink():
        raise PackError(f"refusing symlink source: {rel}")
    resolved = path.resolve()
    try:
        resolved.relative_to(root)
    except ValueError as exc:
        raise PackError(f"source escapes the tree: {rel}") from exc
    if not resolved.is_file():
        raise PackError(f"missing source file: {rel}")
    return resolved


def output_file(root: Path, rel: str) -> Path:
    path = root / rel
    if path.is_symlink():
        raise PackError(f"refusing symlink output: {rel}")
    resolved = path.resolve()
    try:
        resolved.relative_to(root)
    except ValueError as exc:
        raise PackError(f"output escapes the tree: {rel}") from exc
    if not resolved.is_file():
        raise PackError(f"missing output file: {rel}")
    return resolved


def plugin_values(text: str) -> dict[str, str]:
    values: dict[str, str] = {}
    in_plugins = False
    for line in text.splitlines():
        stripped = line.strip()
        if stripped.startswith("[") and stripped.endswith("]"):
            in_plugins = stripped.lower() == "[plugins]"
            continue
        if in_plugins:
            match = re.match(r"^\s*(plugin[1-5])\s*=\s*(.*)$", line, re.IGNORECASE)
            if match:
                values[match.group(1).lower()] = match.group(2).strip()
    return values


def reserve_slot(text: str, plugin_path: str) -> tuple[str, str]:
    lines = text.splitlines(keepends=True)
    in_plugins = False
    found_section = False
    free_index = None
    free_prefix = None
    free_eol = None

    def split_eol(line: str) -> tuple[str, str]:
        if line.endswith("\r\n"):
            return line[:-2], "\r\n"
        if line.endswith("\n"):
            return line[:-1], "\n"
        return line, ""

    for index, line in enumerate(lines):
        body, eol = split_eol(line)
        stripped = body.strip()
        if stripped.startswith("[") and stripped.endswith("]"):
            in_plugins = stripped.lower() == "[plugins]"
            found_section = found_section or in_plugins
            continue
        if not in_plugins:
            continue
        match = re.match(r"^(\s*(plugin[1-5])\s*=\s*)(.*)$", body, re.IGNORECASE)
        if not match:
            continue
        value = match.group(3).strip()
        if value.casefold() == plugin_path.casefold():
            return text, match.group(2).lower()
        if not value and free_index is None:
            free_index = index
            free_prefix = match.group(1)
            free_eol = eol

    if not found_section:
        raise PackError("launch.ini has no [Plugins] section")
    if free_index is None:
        raise PackError("launch.ini has no free [Plugins] slot")
    lines[free_index] = f"{free_prefix}{plugin_path}{free_eol}"
    return "".join(lines), re.search(r"plugin[1-5]", free_prefix, re.IGNORECASE).group(0).lower()


def validate_pins(pins) -> dict:
    if not isinstance(pins, dict):
        raise PackError("pins must be a JSON object")
    if pins.get("schema") != SCHEMA:
        raise PackError(f"unsupported pins schema: {pins.get('schema')!r}")
    name = pins.get("name", "openpak")
    if not isinstance(name, str) or not name:
        raise PackError("pins name must be a non-empty string")
    files = pins.get("files")
    if not isinstance(files, list) or not files:
        raise PackError("pins must list at least one file")
    seen: set[str] = set()
    result = []
    for index, item in enumerate(files):
        if not isinstance(item, dict):
            raise PackError(f"files[{index}] must be an object")
        source = relative_path(item.get("source"), f"files[{index}].source")
        dest = relative_path(item.get("dest"), f"files[{index}].dest")
        check_secret_path(source, f"files[{index}].source")
        check_secret_path(dest, f"files[{index}].dest")
        digest = item.get("sha256")
        if not isinstance(digest, str) or not re.fullmatch(r"[0-9a-f]{64}", digest):
            raise PackError(f"files[{index}].sha256 must be 64 lowercase hex characters")
        if dest in seen:
            raise PackError(f"duplicate destination: {dest}")
        seen.add(dest)
        result.append({"source": source, "dest": dest, "sha256": digest})
    if seen & RESERVED_DESTS:
        raise PackError("pins must not contain the module, launch.ini or setup files")
    return {"schema": SCHEMA, "name": name, "files": result}


def generate_pins(source: Path, layout) -> dict:
    source = source.resolve()
    if not source.is_dir():
        raise PackError(f"source directory does not exist: {source}")
    if not isinstance(layout, dict):
        raise PackError("layout must be a JSON object")
    name = layout.get("name", "openpak")
    if not isinstance(name, str) or not name:
        raise PackError("layout name must be a non-empty string")
    files = layout.get("files")
    if not isinstance(files, list) or not files:
        raise PackError("layout must list at least one file")
    seen: set[str] = set()
    result = []
    for index, item in enumerate(files):
        if not isinstance(item, dict):
            raise PackError(f"files[{index}] must be an object")
        rel = relative_path(item.get("source"), f"files[{index}].source")
        dest = relative_path(item.get("dest"), f"files[{index}].dest")
        check_secret_path(rel, f"files[{index}].source")
        check_secret_path(dest, f"files[{index}].dest")
        if dest in seen:
            raise PackError(f"duplicate destination: {dest}")
        seen.add(dest)
        digest, size = sha256_file(source_file(source, rel))
        result.append({"source": rel, "dest": dest, "sha256": digest, "bytes": size})
    if seen & RESERVED_DESTS:
        raise PackError("layout must not contain the module, launch.ini or setup files")
    return {"schema": SCHEMA, "name": name, "files": result}


def prepare_bundle(
    source: Path | None,
    pins,
    module_path: Path,
    launch_ini_path: Path,
    medium: str,
    setup_xex_path: Path | None = None,
    xeunshackle_autoexit_path: Path | None = None,
) -> tuple[dict, list[dict], str, str]:
    if medium not in PLUGIN_PREFIX:
        raise PackError(f"unsupported medium: {medium!r}")
    if pins is not None:
        pins = validate_pins(pins)
        if source is None:
            raise PackError("pins require a source directory")
        source = source.resolve()
        if not source.is_dir():
            raise PackError(f"source directory does not exist: {source}")
    if xeunshackle_autoexit_path is not None:
        if pins is None or not any(item["dest"] == XEUNSHACKLE_DEST for item in pins["files"]):
            raise PackError(
                f"xeunshackle auto-exit requires pinned {XEUNSHACKLE_DEST} to back up"
            )
        if xeunshackle_autoexit_path.is_symlink() or not xeunshackle_autoexit_path.is_file():
            raise PackError(f"xeunshackle auto-exit XEX is not a regular file: {xeunshackle_autoexit_path}")
        xeunshackle_autoexit_path = xeunshackle_autoexit_path.resolve()
        autoexit_digest, autoexit_bytes = sha256_file(xeunshackle_autoexit_path)
    else:
        autoexit_digest = None
        autoexit_bytes = 0

    if module_path.is_symlink() or not module_path.is_file():
        raise PackError(f"module is not a regular file: {module_path}")
    module_path = module_path.resolve()
    module_digest, module_bytes = sha256_file(module_path)

    if launch_ini_path.is_symlink() or not launch_ini_path.is_file():
        raise PackError(f"launch.ini is not a regular file: {launch_ini_path}")
    launch_ini_path = launch_ini_path.resolve()
    try:
        launch_text = launch_ini_path.read_bytes().decode("utf-8")
    except UnicodeDecodeError as exc:
        raise PackError(f"launch.ini is not UTF-8: {exc}") from exc
    plugin_path = PLUGIN_PREFIX[medium] + "\\" + MODULE_DEST.replace("/", "\\")
    edited_text, slot = reserve_slot(launch_text, plugin_path)
    launch_data = edited_text.encode("utf-8")

    entries = []
    xeunshackle_backup_entry = None
    if pins is not None:
        for item in pins["files"]:
            path = source_file(source, item["source"])
            digest, size = sha256_file(path)
            if digest != item["sha256"]:
                raise PackError(f"pin mismatch for {item['source']}: {digest}")
            if xeunshackle_autoexit_path is not None and item["dest"] == XEUNSHACKLE_DEST:
                xeunshackle_backup_entry = {
                    "dest": XEUNSHACKLE_BACKUP_DEST,
                    "sha256": digest,
                    "bytes": size,
                    "source": path,
                }
                entries.append(xeunshackle_backup_entry)
                entries.append(
                    {
                        "dest": XEUNSHACKLE_DEST,
                        "sha256": autoexit_digest,
                        "bytes": autoexit_bytes,
                        "source": xeunshackle_autoexit_path,
                    }
                )
            else:
                entries.append(
                    {"dest": item["dest"], "sha256": digest, "bytes": size, "source": path}
                )
    entries.append(
        {"dest": LAUNCH_DEST, "sha256": sha256_bytes(launch_data), "bytes": len(launch_data), "data": launch_data}
    )
    entries.append(
        {"dest": MODULE_DEST, "sha256": module_digest, "bytes": module_bytes, "source": module_path}
    )
    setup_entry = None
    setup_ini_entry = None
    if setup_xex_path is not None:
        if medium != "hdd":
            raise PackError("setup XEX is HDD-only; build a USB bundle without it")
        if setup_xex_path.is_symlink() or not setup_xex_path.is_file():
            raise PackError(f"setup XEX is not a regular file: {setup_xex_path}")
        setup_xex_path = setup_xex_path.resolve()
        setup_digest, setup_bytes = sha256_file(setup_xex_path)
        setup_ini_data = default_setup_ini()
        setup_entry = {
            "dest": SETUP_XEX_DEST,
            "sha256": setup_digest,
            "bytes": setup_bytes,
            "source": setup_xex_path,
        }
        setup_ini_entry = {
            "dest": SETUP_INI_DEST,
            "sha256": sha256_bytes(setup_ini_data),
            "bytes": len(setup_ini_data),
            "data": setup_ini_data,
        }
        entries.extend((setup_entry, setup_ini_entry))
    entries.sort(key=lambda item: item["dest"])

    bundle = {
        "schema": SCHEMA,
        "name": pins["name"] if pins is not None else "openpak",
        "medium": medium,
        "module": {"dest": MODULE_DEST, "sha256": module_digest, "bytes": module_bytes},
        "plugin": {"slot": slot, "path": plugin_path},
        "files": [
            {"dest": item["dest"], "sha256": item["sha256"], "bytes": item["bytes"]}
            for item in entries
        ],
    }
    if setup_entry is not None:
        bundle["setup"] = {
            "xex": {
                "dest": SETUP_XEX_DEST,
                "sha256": setup_entry["sha256"],
                "bytes": setup_entry["bytes"],
            },
            "ini": {
                "dest": SETUP_INI_DEST,
                "sha256": setup_ini_entry["sha256"],
                "bytes": setup_ini_entry["bytes"],
            },
        }
    if xeunshackle_backup_entry is not None:
        bundle["xeunshackle"] = {
            "dest": XEUNSHACKLE_DEST,
            "sha256": autoexit_digest,
            "bytes": autoexit_bytes,
            "backup": {
                "dest": XEUNSHACKLE_BACKUP_DEST,
                "sha256": xeunshackle_backup_entry["sha256"],
                "bytes": xeunshackle_backup_entry["bytes"],
            },
        }

    return bundle, entries, launch_text, edited_text


def build_bundle(
    source: Path | None,
    pins,
    module_path: Path,
    launch_ini_path: Path,
    out: Path,
    medium: str,
    setup_xex_path: Path | None = None,
    xeunshackle_autoexit_path: Path | None = None,
    force: bool = False,
    dry_run: bool = False,
) -> dict:
    bundle, entries, _, _ = prepare_bundle(
        source,
        pins,
        module_path,
        launch_ini_path,
        medium,
        setup_xex_path,
        xeunshackle_autoexit_path,
    )
    if dry_run:
        return bundle

    out = out.resolve()
    if out.exists() and not out.is_dir():
        raise PackError(f"output is not a directory: {out}")
    if out.exists() and any(out.iterdir()) and not force:
        raise PackError(f"output directory is not empty: {out}")
    out.mkdir(parents=True, exist_ok=True)

    for item in entries:
        target = output_file_parent(out, item["dest"])
        if "data" in item:
            write_atomic(target, item["data"])
        else:
            copy_atomic(item["source"], target)
        digest, size = sha256_file(target)
        if digest != item["sha256"] or size != item["bytes"]:
            raise PackError(f"copy verification failed: {item['dest']}")

    write_json(out / BUNDLE_MANIFEST, bundle)
    return bundle


def plan_bundle(
    source: Path | None,
    pins,
    module_path: Path,
    launch_ini_path: Path,
    medium: str,
    setup_xex_path: Path | None = None,
    xeunshackle_autoexit_path: Path | None = None,
) -> dict:
    bundle, entries, original, edited = prepare_bundle(
        source,
        pins,
        module_path,
        launch_ini_path,
        medium,
        setup_xex_path,
        xeunshackle_autoexit_path,
    )
    diff = "".join(
        difflib.unified_diff(
            original.splitlines(keepends=True),
            edited.splitlines(keepends=True),
            fromfile="launch.ini",
            tofile="launch.ini (planned)",
        )
    )
    return {"bundle": bundle, "diff": diff, "files": [item["dest"] for item in entries]}


def format_plan(plan: dict, verbose: bool = False) -> str:
    bundle = plan["bundle"]
    module = bundle["module"]
    setup = [dest for dest in plan["files"] if dest in (SETUP_XEX_DEST, SETUP_INI_DEST)]
    xeunshackle = bundle.get("xeunshackle")
    xeunshackle_dests = (
        [XEUNSHACKLE_DEST, XEUNSHACKLE_BACKUP_DEST] if xeunshackle is not None else []
    )
    managed = RESERVED_DESTS | set(xeunshackle_dests)
    static = [dest for dest in plan["files"] if dest not in managed]
    parts = [f"{len(static)} pinned static", "module", "launch.ini"]
    if setup:
        parts.append("setup")
    if xeunshackle is not None:
        parts.append("xeunshackle auto-exit + backup")
    lines = [
        f"bundle: {bundle['name']}",
        f"medium: {bundle['medium']}",
        f"module: {module['dest']} ({module['bytes']} bytes, sha256 {module['sha256']})",
        f"plugin: {bundle['plugin']['slot']} = {bundle['plugin']['path']}",
        f"files: {len(plan['files'])} ({', '.join(parts)})",
    ]
    if setup:
        lines.append("setup: " + ", ".join(setup))
    if xeunshackle is not None:
        lines.append(
            f"xeunshackle: {xeunshackle['dest']} (sha256 {xeunshackle['sha256']}, "
            f"backup: {xeunshackle['backup']['dest']})"
        )
    if verbose:
        lines.extend(f"  {dest}" for dest in plan["files"])
    else:
        lines.extend(
            f"  {dest}" for dest in (MODULE_DEST, LAUNCH_DEST) if dest in plan["files"]
        )
        lines.extend(f"  {dest}" for dest in setup)
        lines.extend(f"  {dest}" for dest in xeunshackle_dests)
        if static:
            lines.append("  (use --verbose to list the pinned static files)")
    lines.append("launch.ini diff:")
    lines.append(plan["diff"].rstrip("\n") or "  (no change)")
    return "\n".join(lines) + "\n"


def output_file_parent(root: Path, rel: str) -> Path:
    target = root / rel
    if target.is_symlink():
        raise PackError(f"refusing symlink output: {rel}")
    parent = target.parent
    parent.mkdir(parents=True, exist_ok=True)
    resolved_parent = parent.resolve()
    try:
        resolved_parent.relative_to(root)
    except ValueError as exc:
        raise PackError(f"output escapes the tree: {rel}") from exc
    resolved = resolved_parent / target.name
    if resolved.is_symlink():
        raise PackError(f"refusing symlink output: {rel}")
    return resolved


def verify_bundle(root: Path, pins=None, medium: str | None = None) -> dict:
    root = root.resolve()
    if not root.is_dir():
        raise PackError(f"bundle root does not exist: {root}")
    manifest = load_json(root / BUNDLE_MANIFEST)
    if manifest.get("schema") != SCHEMA:
        raise PackError(f"unsupported bundle schema: {manifest.get('schema')!r}")
    if medium is not None and manifest.get("medium") != medium:
        raise PackError(f"bundle medium is {manifest.get('medium')!r}, not {medium!r}")
    files = manifest.get("files")
    if not isinstance(files, list) or not files:
        raise PackError("bundle manifest lists no files")
    for item in files:
        rel = relative_path(item.get("dest"), "bundle.dest")
        check_secret_path(rel, "bundle.dest")
        path = output_file(root, rel)
        digest, size = sha256_file(path)
        if digest != item.get("sha256") or size != item.get("bytes"):
            raise PackError(f"bundle mismatch: {rel}")
    setup = manifest.get("setup")
    if setup is not None:
        if not isinstance(setup, dict):
            raise PackError("bundle setup entry must be an object")
        for key, dest in (("xex", SETUP_XEX_DEST), ("ini", SETUP_INI_DEST)):
            item = setup.get(key)
            if not isinstance(item, dict) or item.get("dest") != dest:
                raise PackError(f"bundle setup is missing {key}")
            path = output_file(root, dest)
            digest, size = sha256_file(path)
            if digest != item.get("sha256") or size != item.get("bytes"):
                raise PackError(f"bundle setup {key} does not match the manifest")
    module = manifest.get("module")
    if not isinstance(module, dict) or module.get("dest") != MODULE_DEST:
        raise PackError("bundle manifest is missing the module")
    path = output_file(root, MODULE_DEST)
    digest, size = sha256_file(path)
    if digest != module.get("sha256") or size != module.get("bytes"):
        raise PackError("module hash does not match the bundle manifest")
    plugin = manifest.get("plugin")
    if not isinstance(plugin, dict) or plugin.get("slot") not in {f"plugin{number}" for number in range(1, 6)}:
        raise PackError("bundle manifest is missing a valid plugin slot")
    launch = output_file(root, LAUNCH_DEST)
    try:
        launch_text = launch.read_bytes().decode("utf-8")
    except UnicodeDecodeError as exc:
        raise PackError(f"launch.ini is not UTF-8: {exc}") from exc
    values = plugin_values(launch_text)
    expected = plugin.get("path")
    if values.get(plugin["slot"]) != expected:
        raise PackError(f"launch.ini slot {plugin['slot']} does not hold the plugin path")
    if sum(1 for value in values.values() if value.casefold() == str(expected).casefold()) != 1:
        raise PackError("launch.ini holds the plugin path in more than one slot")
    xeunshackle = manifest.get("xeunshackle")
    if xeunshackle is not None:
        if not isinstance(xeunshackle, dict) or xeunshackle.get("dest") != XEUNSHACKLE_DEST:
            raise PackError("bundle xeunshackle entry is malformed")
        path = output_file(root, XEUNSHACKLE_DEST)
        digest, size = sha256_file(path)
        if digest != xeunshackle.get("sha256") or size != xeunshackle.get("bytes"):
            raise PackError("xeunshackle auto-exit XEX does not match the bundle manifest")
        backup = xeunshackle.get("backup")
        if not isinstance(backup, dict) or backup.get("dest") != XEUNSHACKLE_BACKUP_DEST:
            raise PackError("bundle xeunshackle entry is missing backup metadata")
        backup_path = output_file(root, XEUNSHACKLE_BACKUP_DEST)
        backup_digest, backup_size = sha256_file(backup_path)
        if backup_digest != backup.get("sha256") or backup_size != backup.get("bytes"):
            raise PackError("xeunshackle backup does not match the bundle manifest")
    if pins is not None:
        pins = validate_pins(pins)
        for item in pins["files"]:
            target_dest = (
                XEUNSHACKLE_BACKUP_DEST
                if xeunshackle is not None and item["dest"] == XEUNSHACKLE_DEST
                else item["dest"]
            )
            path = output_file(root, target_dest)
            digest, _ = sha256_file(path)
            if digest != item["sha256"]:
                raise PackError(f"pinned file drifted: {target_dest}")
    return manifest


def command_pin(args) -> int:
    layout = load_json(args.layout)
    pins = generate_pins(args.source, layout)
    write_json(args.out, pins)
    if str(args.out) != "-":
        print(f"pinned {len(pins['files'])} files to {args.out}")
    return 0


def command_build(args) -> int:
    pins = load_json(args.pins) if args.pins is not None else None
    bundle = build_bundle(
        args.source,
        pins,
        args.module,
        args.launch_ini,
        args.out,
        args.medium,
        setup_xex_path=args.setup_xex,
        xeunshackle_autoexit_path=args.xeunshackle_autoexit,
        force=args.force,
        dry_run=args.dry_run,
    )
    if args.dry_run:
        print(json.dumps(bundle, indent=2, sort_keys=True))
    else:
        print(f"built {bundle['name']} for {bundle['medium']} at {args.out}")
    return 0


def command_plan(args) -> int:
    pins = load_json(args.pins) if args.pins is not None else None
    plan = plan_bundle(
        args.source,
        pins,
        args.module,
        args.launch_ini,
        args.medium,
        args.setup_xex,
        args.xeunshackle_autoexit,
    )
    sys.stdout.write(format_plan(plan, args.verbose))
    return 0


def command_verify(args) -> int:
    pins = load_json(args.pins) if args.pins is not None else None
    manifest = verify_bundle(args.root, pins, args.medium)
    print(f"verified {manifest['name']} for {manifest['medium']} at {args.root}")
    return 0


def setup_values(text: str) -> dict[str, str]:
    values: dict[str, str] = {}
    for line in text.splitlines():
        stripped = line.strip()
        if not stripped or stripped.startswith((";", "#")):
            continue
        key, separator, value = stripped.partition("=")
        if separator:
            values[key.strip().lower()] = value.strip()
    return values


def doctor_bundle(root: Path, pins=None, medium: str | None = None) -> dict:
    """Inspect a deployed tree, allowing user state in setup.ini."""
    root = root.resolve()
    if not root.is_dir():
        raise PackError(f"bundle root does not exist: {root}")
    manifest = load_json(root / BUNDLE_MANIFEST)
    if manifest.get("schema") != SCHEMA:
        raise PackError(f"unsupported bundle schema: {manifest.get('schema')!r}")
    if medium is not None and manifest.get("medium") != medium:
        raise PackError(f"bundle medium is {manifest.get('medium')!r}, not {medium!r}")
    warnings = []
    module = manifest.get("module")
    if not isinstance(module, dict) or module.get("dest") != MODULE_DEST:
        raise PackError("bundle manifest is missing the module")
    path = output_file(root, MODULE_DEST)
    digest, size = sha256_file(path)
    if digest != module.get("sha256") or size != module.get("bytes"):
        raise PackError("module hash does not match the bundle manifest")
    plugin = manifest.get("plugin")
    if not isinstance(plugin, dict) or plugin.get("slot") not in {f"plugin{number}" for number in range(1, 6)}:
        raise PackError("bundle manifest is missing a valid plugin slot")
    launch = output_file(root, LAUNCH_DEST)
    try:
        launch_text = launch.read_bytes().decode("utf-8")
    except UnicodeDecodeError as exc:
        raise PackError(f"launch.ini is not UTF-8: {exc}") from exc
    values = plugin_values(launch_text)
    expected = plugin.get("path")
    if values.get(plugin["slot"]) != expected:
        raise PackError(f"launch.ini slot {plugin['slot']} does not hold the plugin path")
    if sum(1 for value in values.values() if value.casefold() == str(expected).casefold()) != 1:
        raise PackError("launch.ini holds the plugin path in more than one slot")
    backup = root / "launch.ini.openpak-original"
    if not backup.is_file():
        warnings.append("launch.ini.openpak-original is missing")
    setup_report: dict = {"xex": "absent", "ini": None}
    setup = manifest.get("setup")
    if setup is not None:
        if not isinstance(setup, dict):
            raise PackError("bundle setup entry must be an object")
        xex = setup.get("xex")
        if not isinstance(xex, dict) or xex.get("dest") != SETUP_XEX_DEST:
            raise PackError("bundle setup is missing the XEX")
        path = output_file(root, SETUP_XEX_DEST)
        digest, size = sha256_file(path)
        if digest != xex.get("sha256") or size != xex.get("bytes"):
            raise PackError("setup XEX does not match the bundle manifest")
        setup_report["xex"] = "ok"
        ini = setup.get("ini")
        if not isinstance(ini, dict) or ini.get("dest") != SETUP_INI_DEST:
            raise PackError("bundle setup is missing the INI")
        ini_path = root / SETUP_INI_DEST
        if ini_path.is_file():
            try:
                ini_text = ini_path.read_bytes().decode("utf-8")
            except UnicodeDecodeError as exc:
                raise PackError(f"setup.ini is not UTF-8: {exc}") from exc
            state = setup_values(ini_text)
            setup_report["ini"] = {
                "present": True,
                "action": state.get("action", "unknown"),
                "consent": state.get("consent", "unknown"),
                "enrollment": state.get("enrollment", "unknown"),
                "last_result": state.get("last_result", "unknown"),
                "modified": sha256_bytes(ini_path.read_bytes()) != ini.get("sha256"),
            }
            if setup_report["ini"]["modified"]:
                warnings.append("OpenPak/setup.ini has local state (expected after first run)")
        else:
            setup_report["ini"] = {"present": False}
            warnings.append("OpenPak/setup.ini is missing; the setup title will create a first-run state")
    xeunshackle_report: dict = {"mode": "upstream", "backup": None}
    xeunshackle = manifest.get("xeunshackle")
    if xeunshackle is not None:
        if not isinstance(xeunshackle, dict) or xeunshackle.get("dest") != XEUNSHACKLE_DEST:
            raise PackError("bundle xeunshackle entry is malformed")
        path = output_file(root, XEUNSHACKLE_DEST)
        digest, size = sha256_file(path)
        if digest != xeunshackle.get("sha256") or size != xeunshackle.get("bytes"):
            raise PackError("xeunshackle auto-exit XEX does not match the bundle manifest")
        backup_info = xeunshackle.get("backup")
        if not isinstance(backup_info, dict) or backup_info.get("dest") != XEUNSHACKLE_BACKUP_DEST:
            raise PackError("bundle xeunshackle entry is missing backup metadata")
        backup_path = root / XEUNSHACKLE_BACKUP_DEST
        if not backup_path.is_file():
            xeunshackle_report = {"mode": "auto-exit", "backup": "missing"}
            warnings.append(f"{XEUNSHACKLE_BACKUP_DEST} is missing")
        else:
            b_digest, b_size = sha256_file(backup_path)
            if b_digest != backup_info.get("sha256") or b_size != backup_info.get("bytes"):
                xeunshackle_report = {"mode": "auto-exit", "backup": "drifted"}
                warnings.append(f"{XEUNSHACKLE_BACKUP_DEST} does not match the bundle manifest")
            else:
                xeunshackle_report = {"mode": "auto-exit", "backup": "ok"}
    if pins is not None:
        pins = validate_pins(pins)
        for item in pins["files"]:
            target_dest = (
                XEUNSHACKLE_BACKUP_DEST
                if xeunshackle is not None and item["dest"] == XEUNSHACKLE_DEST
                else item["dest"]
            )
            path = root / target_dest
            if not path.is_file():
                warnings.append(f"pinned file missing: {target_dest}")
                continue
            digest, _ = sha256_file(path)
            if digest != item["sha256"]:
                warnings.append(f"pinned file drifted: {target_dest}")
    return {
        "name": manifest.get("name"),
        "medium": manifest.get("medium"),
        "root": str(root),
        "module": "ok",
        "plugin": {"slot": plugin["slot"], "path": expected},
        "backup": backup.is_file(),
        "setup": setup_report,
        "xeunshackle": xeunshackle_report,
        "setup_log": (root / "openpak-setup.log").is_file(),
        "plugin_log": (root / "openpak-plugin.log").is_file(),
        "warnings": warnings,
        "manifest": manifest,
    }


def format_doctor(report: dict) -> str:
    lines = [
        f"doctor: {report['name']} ({report['medium']}) at {report['root']}",
        "module: ok",
        f"plugin: {report['plugin']['slot']} = {report['plugin']['path']}",
        f"backup: {'present' if report['backup'] else 'missing'}",
    ]
    xe = report.get("xeunshackle") or {"mode": "upstream", "backup": None}
    if xe["mode"] == "auto-exit":
        lines.append(f"xeunshackle: auto-exit (backup: {xe['backup']})")
    setup = report["setup"]
    if setup["xex"] == "ok":
        ini = setup["ini"] or {}
        if ini.get("present"):
            lines.append(
                "setup.ini: present "
                f"(action={ini.get('action')}, consent={ini.get('consent')}, "
                f"enrollment={ini.get('enrollment')}, last_result={ini.get('last_result')})"
            )
        else:
            lines.append("setup.ini: missing")
    else:
        lines.append("setup: absent")
    lines.append(f"logs: setup={'yes' if report['setup_log'] else 'no'}, "
                 f"plugin={'yes' if report['plugin_log'] else 'no'}")
    if report["warnings"]:
        lines.append("warnings:")
        lines.extend(f"  {warning}" for warning in report["warnings"])
    else:
        lines.append("warnings: none")
    return "\n".join(lines) + "\n"


def command_doctor(args) -> int:
    pins = load_json(args.pins) if args.pins is not None else None
    report = doctor_bundle(args.root, pins, args.medium)
    sys.stdout.write(format_doctor(report))
    return 0


def make_parser() -> argparse.ArgumentParser:
    parser = argparse.ArgumentParser(prog="pack.py", description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest="command", required=True)

    pin = sub.add_parser("pin", help="hash a reviewed source layout")
    pin.add_argument("--source", required=True, type=Path)
    pin.add_argument("--layout", required=True, type=Path)
    pin.add_argument("--out", required=True, type=Path)
    pin.set_defaults(func=command_pin)

    build = sub.add_parser("build", help="copy, pin-check and configure a bundle")
    build.add_argument("--source", type=Path)
    build.add_argument("--pins", type=Path)
    build.add_argument("--module", required=True, type=Path)
    build.add_argument("--launch-ini", required=True, type=Path)
    build.add_argument("--out", required=True, type=Path)
    build.add_argument("--medium", required=True, choices=sorted(PLUGIN_PREFIX))
    build.add_argument("--setup-xex", type=Path)
    build.add_argument("--xeunshackle-autoexit", type=Path)
    build.add_argument("--force", action="store_true")
    build.add_argument("--dry-run", action="store_true")
    build.set_defaults(func=command_build)

    plan = sub.add_parser("plan", help="show the install changes without writing")
    plan.add_argument("--source", type=Path)
    plan.add_argument("--pins", type=Path)
    plan.add_argument("--module", required=True, type=Path)
    plan.add_argument("--launch-ini", required=True, type=Path)
    plan.add_argument("--medium", required=True, choices=sorted(PLUGIN_PREFIX))
    plan.add_argument("--setup-xex", type=Path)
    plan.add_argument("--xeunshackle-autoexit", type=Path)
    plan.add_argument("--verbose", action="store_true")
    plan.set_defaults(func=command_plan)

    verify = sub.add_parser("verify", help="verify an existing bundle")
    verify.add_argument("--root", required=True, type=Path)
    verify.add_argument("--pins", type=Path)
    verify.add_argument("--medium", choices=sorted(PLUGIN_PREFIX))
    verify.set_defaults(func=command_verify)

    doctor = sub.add_parser("doctor", help="inspect a deployed tree, allowing setup.ini state")
    doctor.add_argument("--root", required=True, type=Path)
    doctor.add_argument("--pins", type=Path)
    doctor.add_argument("--medium", choices=sorted(PLUGIN_PREFIX))
    doctor.set_defaults(func=command_doctor)
    return parser


def main(argv=None) -> int:
    parser = make_parser()
    args = parser.parse_args(argv)
    try:
        return args.func(args)
    except PackError as exc:
        print(f"pack: error: {exc}", file=sys.stderr)
        return 2
    except OSError as exc:
        print(f"pack: error: {exc}", file=sys.stderr)
        return 2


if __name__ == "__main__":
    raise SystemExit(main())
