"""Build a local client ZIP using an explicitly provided local animation bundle."""
import argparse
import hashlib
import json
from pathlib import Path
from zipfile import ZipFile, ZIP_DEFLATED

ROOT = Path(__file__).resolve().parents[1]
NAME = "fABsPunchyMoves"


def package(bundle):
    root = ROOT / "bin" / NAME
    manifest = (root / "manifest.json").read_bytes()
    mod = json.loads(manifest)
    if (mod["name"], mod["entry"], mod["platform"]) != (NAME, NAME + ".dll", "client"):
        raise ValueError("Invalid client manifest")
    version = mod["version"]
    if not all(c.isalnum() or c in ".-" for c in version):
        raise ValueError("Invalid version")
    dll = (root / mod["entry"]).read_bytes()
    if not dll.startswith(b"MZ") or b"PunchyMoves_ViewV1\0" not in dll:
        raise ValueError("Missing client view export")
    icon = (ROOT / "icon.png").read_bytes()
    if (not icon.startswith(b"\x89PNG\r\n\x1a\n") or mod.get("modmenu", {}).get("icon") != "icon.png"
            or (root / "icon.png").read_bytes() != icon):
        raise ValueError("Rebuild the client to refresh the Punchy! Moves icon")
    data = bundle.read_bytes()
    if not 0 < len(data) <= 64 * 1024 * 1024 or not json.loads(data)["clips"]:
        raise ValueError("Missing animation pack")
    files = {NAME + "/manifest.json": manifest, NAME + "/icon.png": icon, NAME + "/" + mod["entry"]: dll,
             NAME + "/config/animations.bundle": data}
    out = ROOT / "build" / "local" / (NAME + "-" + version + "-client.zip")
    out.parent.mkdir(parents=True, exist_ok=True)
    with ZipFile(out, "w", ZIP_DEFLATED) as z:
        for key, body in files.items():
            z.writestr(key, body)
    with ZipFile(out) as z:
        if z.namelist() != list(files) or any(z.read(k) != v for k, v in files.items()):
            raise ValueError("ZIP failed round trip")
    out.with_suffix(".zip.sha256").write_text(hashlib.sha256(out.read_bytes()).hexdigest()
                                             + "  " + out.name + "\n", encoding="ascii")
    return out


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--bundle", required=True, type=Path)
    print(package(parser.parse_args().bundle))
