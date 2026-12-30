"""Check a Moves client ZIP and simulate manual and lip upgrades in memory. Requires Python 3.11+."""
import argparse
from hashlib import file_digest, sha256
import json
from pathlib import Path
import re
import stat
from string import Template
import struct
import tomllib
from zipfile import BadZipFile, ZIP_DEFLATED, ZIP_STORED, ZipFile
from zlib import error as ZlibError

ROOT = Path(__file__).resolve().parents[1]
MOD = "fABsPunchyMoves"
TITLE = "fABs’ Punchy! Moves"
REPO = "github.com/fABsonSwitch/" + MOD
DEST = "mods/" + MOD + "/"
SETTINGS = DEST + "config/moves.json"
DLL = MOD + ".dll"
BUNDLE = "config/animations.bundle"
FILES = {"manifest.json", "icon.png", DLL, BUNDLE}
MIB = 1 << 20
NUMBER = r"(0|[1-9][0-9]*)"
VERSION = rf"{NUMBER}\.{NUMBER}\.{NUMBER}(?:-(dev|beta)\.{NUMBER})?"
# Exact moves_import.encode output for the pinned Fluid & Foolish 1.0.2 and Moves 1.1+d
# inputs in tests/test_import.py. This covers all 273 clips, their keys and compat data.
BUNDLE_SHA256 = "b8c1173d8a864d885e40b2183b68f3918d7611635aa4c3a49ed63091d8a150df"


def require(ok, reason):
    if not ok:
        raise ValueError(reason)


def version_key(value):
    match = re.fullmatch(VERSION, value, flags=re.ASCII)
    require(match, "invalid version")
    return (*map(int, match.groups()[:3]), match[4] is None, match[4] or "", int(match[5] or 0))


def launcher(root, version):
    build = (root / "xmake.lua").read_text("utf-8-sig")
    require(re.findall(r'(?m)^local version = "([^"]+)"', build) == [version], "xmake version")
    spec = tomllib.loads((root / "lip.toml").read_text("utf-8-sig"))
    require((spec["format"], spec["id"], spec["version"]) == (4, REPO, version), "lip identity")
    info = spec["info"]
    require(info["name"] == TITLE and info["logo"].replace("{{version}}", version) ==
            f"https://raw.githubusercontent.com/fABsonSwitch/{MOD}/v{version}/icon.png", "lip name or logo")
    require(set(spec["variants"]) == {""} and len(spec["variants"][""]) == 1, "one client variant required")
    variant = spec["variants"][""][0]
    require((variant["side"], variant["platform"]) == ("client", "win-x64"), "lip platform")
    require(variant["deps"] == {"github.com/LiteLDev/LeviLamina": "26.60.14"}, "loader dependency")
    require(variant["preserve"] == [SETTINGS], "preserve only moves.json")
    asset, = variant["assets"]
    url, = asset["urls"]
    place, = asset["place"]
    require(asset["type"] == "zip" and place == {"src": MOD + "/", "dest": DEST}, "lip placement")
    require(url.replace("{{id}}", REPO).replace("{{version}}", version) ==
            f"https://{REPO}/releases/download/v{version}/{MOD}-{version}-client.zip", "lip URL")
    return place, variant["preserve"]


def binary(raw, version):
    require(len(raw) >= 64 and raw.startswith(b"MZ"), "invalid DLL")
    pe, = struct.unpack_from("<I", raw, 60)
    require(64 <= pe <= len(raw) - 26 and raw[pe:pe+6] == b"PE\0\0\x64\x86"
            and raw[pe+23] & 0x20 and raw[pe+24:pe+26] == b"\x0b\x02", "expected an x64 DLL")
    require(b"ll_mod_load\0" in raw and b"PunchyMoves_ViewV1\0" in raw
            and f"Punchy! Moves {version} loaded ".encode() in raw, "wrong DLL build or export")
    text = raw.lower().replace(b"\0", b"")
    require(b"animations.bundle" in text and b"moves.json" in text, "DLL configuration paths")
    return text


def release_only(text):
    # MovesDiagnostics.h writes motion.log. Look for distinct call sites too, including UTF-16LE.
    markers = (b"punchy_moves_trace", b"motion.log", b"after draw", b"tick difference", b"player hierarchy",
               b"shoulder selection hook", b"shoulder native", b"shoulder ray", b"shoulder view")
    found = [marker.decode() for marker in markers if marker in text]
    require(not found, "traced DLL (" + ", ".join(found) + "). Rebuild with PUNCHY_MOVES_TRACE off")
    require(not re.search(rb"qa\d{2,4}[a-z]?\d?[-._ ]|[a-z]:[\\/]+users[\\/]", text),
            "diagnostic or private path in DLL")


def unique_fields(pairs):
    fields = dict(pairs)
    require(len(fields) == len(pairs), "duplicate manifest field")
    return fields


def read_zip(path, version, previous=False):
    require(path.name == f"{MOD}-{version}-client.zip", "archive filename")
    require(path.stat().st_size <= 128*MIB, "oversized ZIP")
    with path.open("rb") as stream:
        digest = file_digest(stream, "sha256").hexdigest()
        checksum = path.with_suffix(".zip.sha256").read_text("ascii").rstrip("\r\n")
        require(checksum == f"{digest}  {path.name}", "ZIP checksum or filename mismatch")
        stream.seek(0)
        with ZipFile(stream) as z:
            require(sum(e.file_size for e in z.infolist()) <= 128*MIB, "oversized archive contents")
            files = {}
            for entry in z.infolist():
                raw = entry.filename
                require(raw == entry.orig_filename and raw.startswith(MOD + "/"), "invalid installation root")
                name = raw[len(MOD)+1:]
                # The exact allowlist excludes alternate case, traversal, devices and extra directories.
                require(name in FILES and name not in files, "unexpected or duplicate path " + repr(raw))
                require(stat.S_IFMT(entry.external_attr >> 16) in (0, stat.S_IFREG)
                        and not entry.external_attr & 0x410 and not entry.flag_bits & 1,
                        "non-regular or encrypted ZIP entry")
                require(entry.compress_type in (ZIP_DEFLATED, ZIP_STORED)
                        and 0 < entry.file_size <= 64*MIB, "invalid ZIP entry")
                files[name] = z.read(entry)
    missing = FILES - files.keys()
    # Older previews had no logo. They are allowed only as the upgrade source.
    require(not missing or (previous and missing == {"icon.png"}), "missing files " + repr(sorted(missing)))
    manifest = json.loads(files["manifest.json"], object_pairs_hook=unique_fields)
    identity = dict(name=MOD, entry=DLL, version=version, type="native", platform="client")
    require(identity.items() <= manifest.items() and not manifest.get("dependencies"), "native manifest")
    return files, manifest, binary(files[DLL], version), digest


def simulate(files, place, preserve, old):
    """Map ZIP paths without extracting any files or touching a real profile."""
    manual = {"mods/" + MOD + "/" + name: data for name, data in files.items()}
    sources = {MOD + "/" + name: data for name, data in files.items()}
    placed = {place["dest"] + name[len(place["src"]):]: data for name, data in sources.items()
              if name.startswith(place["src"])}
    require(manual == placed and SETTINGS not in placed, "manual and lip installs differ")
    adjacent = {"mods/fABsPunchy/config/punchy_config.json": b'{"saved":true}',
                "mods/fABsEpicFight/manifest.json": b"other"}
    saved = {SETTINGS: b'{"unknown":"keep","enabled":false}\r\n'}
    before = {DEST + name: data for name, data in old.items()} | saved | adjacent
    upgraded = {path: data for path, data in before.items() if not path.startswith(DEST) or path in preserve}
    require(upgraded == saved | adjacent, "lip would lose settings or preserve stale managed files")
    require(upgraded | placed == before | manual == saved | adjacent | manual, "upgrade mismatch")


def check(version, archive=None, previous=None, root=ROOT):
    current = version_key(version)
    place, preserve = launcher(root, version)
    path = archive or root / "build/local" / f"{MOD}-{version}-client.zip"
    files, manifest, text, digest = read_zip(path, version)
    template = Template((root / "manifest.json").read_text("utf-8-sig"))
    source = template.substitute(modName=MOD, modFile=DLL, modPlatform="client", modVersion=version)
    require(manifest == json.loads(source, object_pairs_hook=unique_fields), "manifest differs from source")
    require(manifest["optionalDependencies"] == [{"name": name} for name in
            ("ModMenuBE", "fABsPunchy", "fABsEpicFight")], "optional integrations")
    menu = manifest["modmenu"]
    require(menu["name"] == TITLE and menu["icon"] == "icon.png", "ModMenu name or icon")
    icon = (root / "icon.png").read_bytes()
    require(icon.startswith(b"\x89PNG\r\n\x1a\n") and len(icon) >= 24 and icon[12:16] == b"IHDR"
            and struct.unpack_from(">II", icon, 16) == (1024, 1024) and files["icon.png"] == icon,
            "icon mismatch")
    require(sha256(files[BUNDLE]).hexdigest() == BUNDLE_SHA256, "missing or changed animation bundle")
    old = {DLL: b"old DLL", BUNDLE: b"old bundle"}
    if previous:
        match = re.fullmatch(MOD + "-(" + VERSION + r")-client\.zip", previous.name)
        require(match and version_key(match[1]) < current, "expected an earlier client ZIP")
        old, _, _, _ = read_zip(previous, match[1], previous=True)
    simulate(files, place, preserve, old)
    release_only(text)
    return f"Verified {MOD} {version}, {len(files)} files, manual and lip paths, moves.json preserved, SHA256 {digest}"


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("version")
    parser.add_argument("--archive", type=Path, help="complete client ZIP, defaults to build/local")
    parser.add_argument("--previous", type=Path, help="previous client ZIP for the upgrade simulation")
    args = parser.parse_args()
    try:
        print(check(args.version, archive=args.archive, previous=args.previous))
    except (BadZipFile, OSError, ValueError, KeyError, TypeError, IndexError, AttributeError,
            struct.error, ZlibError) as exc:
        parser.error(str(exc))
