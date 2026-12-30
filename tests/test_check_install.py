"""Offline release checks with synthetic DLL bytes. Never load the DLL or install the ZIP."""
from hashlib import sha256
import json
from pathlib import Path
import shutil
from string import Template
import struct
import sys
from tempfile import TemporaryDirectory
import tomllib
import unittest
from unittest.mock import patch
import warnings
from zipfile import ZipFile, ZipInfo

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
import check_install as install

MOD, DLL = install.MOD, install.DLL
V = "0.1.0-dev.15"
BUNDLE = b'{"synthetic":true}'


def fake_dll(version):
    data = bytearray(128)
    data[0:2] = b"MZ"
    struct.pack_into("<I", data, 60, 64)
    data[64:70] = b"PE\0\0\x64\x86"
    data[87:90] = b"\x20\x0b\x02"
    return (bytes(data) + b"ll_mod_load\0PunchyMoves_ViewV1\0animations.bundle\0moves.json\0"
            + f"Punchy! Moves {version} loaded ".encode())


class CheckInstall(unittest.TestCase):
    def setUp(self):
        tmp = TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.root = Path(tmp.name)
        for name in ("icon.png", "manifest.json"):
            shutil.copyfile(ROOT / name, self.root / name)
        self.lip = self.root / "lip.toml"
        data = (ROOT / "lip.toml").read_text("utf-8-sig")
        version = tomllib.loads(data)["version"]
        self.spec = data.replace(f'version = "{version}"', f'version = "{V}"')
        self.lip.write_text(self.spec, "utf-8")
        (self.root / "xmake.lua").write_text(f'local version = "{V}"\n', "utf-8")
        self.files = self.members(V)
        self.zip = self.archive(self.files)
        pin = patch.object(install, "BUNDLE_SHA256", sha256(BUNDLE).hexdigest())
        pin.start()
        self.addCleanup(pin.stop)

    def members(self, version):
        template = Template((self.root / "manifest.json").read_text("utf-8-sig"))
        manifest = template.substitute(modName=MOD, modFile=DLL, modPlatform="client", modVersion=version)
        return {"manifest.json": manifest.encode(), "icon.png": (self.root / "icon.png").read_bytes(),
                DLL: fake_dll(version), install.BUNDLE: BUNDLE}

    def archive(self, files, version=V, extra=()):
        path = self.root / f"{MOD}-{version}-client.zip"
        with ZipFile(path, "w") as z, warnings.catch_warnings():
            warnings.filterwarnings("ignore", "Duplicate name:", UserWarning)
            for name, body in files.items():
                z.writestr(MOD + "/" + name, body)
            for key in extra:
                z.writestr(key, b"unexpected")
        path.with_suffix(".zip.sha256").write_text(f"{sha256(path.read_bytes()).hexdigest()}  {path.name}\n",
                                                   encoding="ascii")
        return path

    def check(self, previous=None):
        return install.check(V, self.zip, previous, self.root)

    def test_manual_lip_and_upgrade(self):
        self.assertIn("moves.json preserved", self.check())
        prev = "0.1.0-dev.9"
        old = self.members(prev)
        del old["icon.png"]
        old[DLL] += b"motion.log"
        old[install.BUNDLE] = b"old managed data"
        self.assertIn("moves.json preserved", self.check(self.archive(old, prev)))
        with self.assertRaisesRegex(ValueError, "earlier"):
            self.check(self.zip)
        with self.assertRaisesRegex(ValueError, "earlier"):
            self.check(self.archive(self.members("0.1.0"), "0.1.0"))

    def test_beta_upgrade(self):
        version = "0.2.0-beta.1"
        self.lip.write_text(self.spec.replace(V, version), "utf-8")
        (self.root / "xmake.lua").write_text(f'local version = "{version}"', "utf-8")
        archive = self.archive(self.members(version), version)
        self.assertIn("moves.json preserved", install.check(version, archive, self.zip, self.root))
        self.assertLess(install.version_key("0.2.0-beta.2"), install.version_key("0.2.0-beta.10"))
        self.assertLess(install.version_key("0.2.0-beta.10"), install.version_key("0.2.0"))
        with self.assertRaisesRegex(ValueError, "invalid version"):
            install.version_key("0.2.0-beta.01")

    def test_reject_trace_and_private_paths(self):
        for marker in (b"moTIOn.log", "Player hierarchy".encode("utf-16le"), b"After draw",
                       b"Tick difference", b"Shoulder selection hook", b"Shoulder native",
                       b"Shoulder view", b"Shoulder ray", b"PUNCHY_MOVES_TRACE", b"qa244.bin",
                       rb"C:\Users\tester\build"):
            with self.subTest(marker=marker), self.assertRaisesRegex(ValueError, "traced|diagnostic"):
                self.archive(self.files | {DLL: self.files[DLL] + marker})
                self.check()

    def test_reject_lip_drift(self):
        for old, new in (("moves.json", "animations.bundle"), ("config/moves.json", "config/"),
                         ("26.60.14", "26.60.13"), ("client.zip", "server.zip"),
                         ('dest = "mods/', 'dest = "mods/duplicated/'), ("icon.png", "logo.png"),
                         ("win-x64", "win-arm64"), ("side = \"client\"", "side = \"server\""),
                         (V, "0.1.0-dev.9")):
            self.assertIn(old, self.spec)
            with self.subTest(key=old), self.assertRaises(ValueError):
                self.lip.write_text(self.spec.replace(old, new), "utf-8")
                self.check()

    def test_reject_unsafe_and_extra_members(self):
        link = ZipInfo(MOD + "/icon.png")
        link.external_attr = 0o120777 << 16
        with self.assertRaisesRegex(ValueError, "non-regular"):
            self.archive({k: v for k, v in self.files.items() if k != "icon.png"}, extra=[link])
            self.check()
        for path in ("manifest.json", "/mods/manifest.json", "C:/x", MOD + r"\icon.png",
                     *(MOD + "/" + p for p in ("icon.png", "ICON.PNG", "../x", "icon.png:stream",
                      "config/moves.json", "config/motion.log", "aux", MOD + "/" + DLL, "extra.dll"))):
            with self.subTest(name=path), self.assertRaises(ValueError):
                self.archive(self.files, extra=[path])
                self.check()

    def test_reject_damaged_and_partial_payloads(self):
        for name in self.files:
            with self.subTest(missing=name), self.assertRaisesRegex(ValueError, "missing files"):
                self.archive({k: v for k, v in self.files.items() if k != name})
                self.check()
        for name, data in (("icon.png", b"replaced"), (install.BUNDLE, BUNDLE + b" "),
                           (DLL, fake_dll("0.1.0-dev.9")), (DLL, b"MZ"),
                           (DLL, self.files[DLL].replace(b"ViewV1", b"ViewV0")),
                           (DLL, self.files[DLL].replace(b"moves.json", b"wrong.json")),
                           (DLL, self.files[DLL].replace(b"\x64\x86", b"\x4c\x01"))):
            with self.subTest(changed=name), self.assertRaises(ValueError):
                self.archive(self.files | {name: data})
                self.check()

    def test_reject_bad_metadata(self):
        for key, value in (("platform", "server"), ("version", "0.1.0"), ("name", MOD.lower()),
                           ("entry", "../" + DLL), ("optionalDependencies", []),
                           ("dependencies", [{"name": "fABsPunchy"}]), ("modmenu", {"icon": "logo.png"})):
            with self.subTest(key=key), self.assertRaises(ValueError):
                body = json.loads(self.files["manifest.json"]) | {key: value}
                self.archive(self.files | {"manifest.json": json.dumps(body).encode()})
                self.check()
        with self.assertRaisesRegex(ValueError, "duplicate manifest field"):
            self.archive(self.files | {"manifest.json": b'{"entry":"other.dll",' + self.files["manifest.json"][1:]})
            self.check()

    def test_reject_stale_checksum_and_build(self):
        self.zip.with_suffix(".zip.sha256").write_text("wrong", encoding="ascii")
        with self.assertRaisesRegex(ValueError, "checksum"):
            self.check()
        self.archive(self.files)
        (self.root / "xmake.lua").write_text('local version = "0.1.0-dev.8"', "utf-8")
        with self.assertRaisesRegex(ValueError, "xmake"):
            self.check()


if __name__ == "__main__":
    unittest.main()
