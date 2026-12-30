"""Offline import checks. No converted pack is written."""
import io
import json
import os
from pathlib import Path
import subprocess
import sys
import tempfile
import unittest
from zipfile import ZipFile

HERE = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(HERE / "tools"))
import moves_import as imp

DATA = Path(os.getenv("MOVES_INPUT", HERE / "inputs"))
PACK = DATA / "Fluid-Foolish-1.0.2.zip"
JAR = DATA / "punchy-moves-1.1d-fabric-26.4.jar"
BINDIR = Path(os.getenv("MOVES_BIN", HERE))
PROBE = BINDIR / ("BundleProbe.exe" if os.name == "nt" else "BundleProbe")
SAMPLER = BINDIR / ("SamplerTests.exe" if os.name == "nt" else "SamplerTests")
CACHE = HERE.parent / "animation-cache/fluid102/moves"


def synthetic():
    data = {"animation_length": 1, "bones": {"body": {"rotation": {
        "0.5": {"pre": [1, 2, 3], "post": [1, -2, 3], "easing": "easeInOutSine"},
        "0": [0, 0, 0]}}}, "timeline": {"0.25": ["a", "b"], "0": "start"},
            "sound_effects": {"0.25": {"effect": "tick"}}}
    return {"schema": imp.SCHEMA, "source": {"mod": "punchy_moves"},
            "rig": list(imp.RIG), "clips": [imp.clip("synthetic", "synthetic", data)],
            "compat": {"format_version": 2, "defaults": {}, "item_groups": {}, "empty_hand": {},
                       "cameras": {}, "emotes": {"entries": []}}}


def native(bundle):
    return subprocess.run([PROBE], input=imp.encode(bundle), capture_output=True, check=False)


class Format(unittest.TestCase):
    def test_preserve_discontinuities_and_cues(self):
        row = synthetic()["clips"][0]
        self.assertEqual(row["tracks"]["body"]["rotation"][1],
                         [0.5, [1, 2, 3], [1, -2, 3], "easeInOutSine"])
        self.assertEqual(row["cues"], [[0, "timeline", "start"], [.25, "timeline", ["a", "b"]],
                                       [.25, "sound_effects", {"effect": "tick"}]])
        self.assertEqual(imp.frames(2, "scale"), [[0, [2, 2, 2], [2, 2, 2], "linear"]])

    def test_invalid_keys(self):
        for channel in [{"0": [1, 2, 3], "0.0": [1, 2, 3]}, {"NaN": [1, 2, 3]},
                        {"-1": [1, 2, 3]}, [1, True, 1], [1, float("inf"), 1], [0, 0],
                        {"0": {"post": [0, 0, 0], "lerp_mode": "approximate"}}]:
            with self.assertRaises(ValueError):
                imp.frames(channel, "position")
        with self.assertRaises(ValueError):
            imp.clip("x", "f", {"bones": {"cape": {"position": [1, 2, 3]}}})

    def test_pack_stack(self):
        def archive(path, members):
            with ZipFile(path, "w") as z:
                for name, value in members.items():
                    z.writestr(name, json.dumps(value))
            return path

        def step(height):
            return {"animations": {"rise": {"bones": {"root": {"position": [0, height, 0]}}}}}

        with tempfile.TemporaryDirectory() as work:
            folder = Path(work)
            jar = archive(folder / "moves.jar", {"fabric.mod.json": {
                "id": "punchy_moves", "version": "1.1+d", "depends": {"minecraft": "26.4"}}})
            base = archive(folder / "base.zip", {
                imp.ROOT + "animations/z/step.json": step(2),
                imp.ROOT + "animations/a/step.json": step(1),
                imp.ROOT + "compat/nested/ride.json": {
                    "format_version": 2, "defaults": {"animations": {
                        "climbing": {"clip": "rise", "timer_scale": 8, "timer_effect": "vertical_delta"}}}}})
            before = imp.load(base, jar)
            self.assertEqual(before["clips"][0]["tracks"]["root"]["position"][0][1], [0, 2, 0])
            self.assertEqual(before["compat"]["emotes"]["entries"], [])
            self.assertNotIn("overlay_sha256", before["source"])
            middle = archive(folder / "middle.zip", {
                imp.ROOT + "animations/z/step.json": step(3),
                imp.ROOT + "compat/tune.json": {"format_version": 2, "defaults": {
                    "animations": {"climbing": {"clip": "rise", "timer_scale": 3}}}}})
            top = archive(folder / "top.zip", {
                imp.ROOT + "animations/z/step.json": step(4),
                imp.ROOT + "animations/a/step.json": step(5),
                "assets/other/animations/x.json": step(90)})
            after = imp.load(base, jar, [middle, top])
            self.assertEqual(after["source"]["overlay_sha256"], [imp.digest(middle), imp.digest(top)])
            self.assertEqual(after["clips"][0]["tracks"]["root"]["position"][0][1], [0, 4, 0])
            self.assertEqual(after["compat"]["defaults"]["animations"]["climbing"],
                             {"clip": "rise", "timer_scale": 3, "timer_effect": "vertical_delta"})
            self.assertEqual(imp.load(base, jar, [top, middle])["clips"][0]["tracks"]["root"]["position"][0][1],
                             [0, 3, 0])
            if PROBE.is_file():
                verified = native(after)
                self.assertEqual(verified.returncode, 0, verified.stderr)


    def test_duplicate_json_fields(self):
        archive = io.BytesIO()
        with ZipFile(archive, "w") as file:
            file.writestr("data.json", '{"repeated":true,"repeated":false}')
        with self.assertRaises(ValueError):
            list(imp.documents(archive, lambda key: True))

    @unittest.skipUnless(PROBE.is_file(), "build the C++ reader first")
    def test_native_validation(self):
        bundle = synthetic()
        probe = native(bundle)
        self.assertEqual(probe.returncode, 0, probe.stderr)
        self.assertEqual(json.loads(probe.stdout)["events"], 3)
        for invalid in ("version", "duplicate", "curve", "ordering", "bone", "loop", "emote"):
            bundle = synthetic()
            clip = bundle["clips"][0]
            keys = clip["tracks"]["body"]["rotation"]
            if invalid == "version": bundle["schema"] = "future"
            if invalid == "duplicate": bundle["clips"].append(clip)
            if invalid == "curve": keys[0][3] = "impossible"
            if invalid == "ordering": keys[1][0] = keys[0][0]
            if invalid == "bone": clip["tracks"]["cape"] = clip["tracks"].pop("body")
            if invalid == "loop": clip["loop"] = "once"
            if invalid == "emote": bundle["compat"]["emotes"]["entries"].append({"id": "x", "animation": "?"})
            self.assertEqual(native(bundle).returncode, 1, invalid)


@unittest.skipUnless(PACK.is_file() and JAR.is_file(), "supply the private inputs for corpus tests")
class SuppliedPack(unittest.TestCase):
    @classmethod
    def setUpClass(cls):
        cls.bundle = imp.load(PACK, JAR)
        cls.clips = {c["id"]: c for c in cls.bundle["clips"]}
        cls.rules = cls.bundle["compat"]
        cls.report = imp.report(cls.bundle)

    @unittest.skipUnless(SAMPLER.is_file(), "build the C++ sampler first")
    def test_native_sampler(self):
        p = subprocess.run([SAMPLER], input=imp.encode(self.bundle), capture_output=True)
        self.assertEqual(p.returncode,0,p.stderr)
        self.assertFalse(p.stderr)
        self.assertIn(b"304 item cases",p.stdout)
        print(p.stdout.decode("utf-8").strip())

    def test_counts_and_sources(self):
        self.assertEqual(self.bundle["source"]["pack_sha256"], "0defccbad6b06ed947ee91f2c12cd735bb5431960de9b56d1c81d531f26e0967")
        self.assertEqual(self.bundle["source"]["jar_sha256"], "524b9af288f792e77c92d68f97beed13744393d04ff5d29b7b6559032fa24728")
        self.assertEqual(self.bundle["source"]["version"], "1.1+d")
        for k, v in {"files": 40, "clips": 273, "event_file_clips": 43, "keys": 50667, "channels": 2332,
                     "cues": 0, "no_duration": 34, "repeat": 98, "hold": 39, "blend_expressions": 2,
                     "emotes": 4, "item_groups": 25, "defaults": 36}.items():
            self.assertEqual(self.report[k], v, k)
        self.assertEqual(self.report["curves"], {"linear": 50226, "catmullrom": 441})
        self.assertEqual(set(self.report["bones"]), set(imp.RIG))
        self.assertEqual(set(self.report["keys_past_end"]),
                         {base + hand for base in ("step_add_", "attack_1_add_") for hand in ("right", "left")})

    def test_complete_compatibility_data(self):
        with ZipFile(PACK) as z:
            expected = json.loads(z.read("assets/punchy_moves/compat/develop.json"))
        self.assertEqual(self.rules, expected)
        self.assertEqual(self.rules["emotes"]["menu_key"], "C")
        self.assertEqual(self.rules["emotes"]["retrigger_progress"], 50)
        entries = self.rules["emotes"]["entries"]
        self.assertEqual([v["keybind"] for v in entries], ["H", "J", "K", "L"])
        self.assertTrue(all(v["animation"] in self.clips for v in entries))
        self.assertIn("hello_nlegB", self.clips)
        self.assertNotIn("hello_nlegb", self.clips)
        self.assertIn("jump-landing", self.clips)

    def test_reference_inventory(self):
        # These string fields in compat v2 are metadata, filters or policy,
        # never animation names. Keep them intact without trying to resolve them.
        skip = set(("$schema entities timer_effect source item_hand pose_layer event_layer mode behavior "
                    "bones menu_key id display_name keybind").split())
        refs = []
        def walk(v, key=""):
            if isinstance(v, list):
                for child in v: walk(child, key)
            elif isinstance(v, dict):
                for field, child in v.items(): walk(child, field)
            elif isinstance(v, str) and key not in skip:
                refs.append(v)
        walk(self.rules)
        unresolved = [ref for ref in refs if not imp.candidates(ref, self.clips)]
        self.assertFalse(unresolved)
        self.assertEqual(len(refs),201)
        self.assertEqual(len(set(refs)),156)
        self.assertEqual(len({clip for ref in refs for clip in imp.candidates(ref, self.clips)}),241)
        self.assertEqual(imp.candidates("flint_use_alt", self.clips), ["flint_use_right_alt", "flint_use_left_alt"])
        self.assertEqual(len(imp.candidates("shield_blocking", self.clips)), 3)

    @unittest.skipUnless((CACHE / "index.json").exists(), "optional prior numeric export")
    def test_prior_cache(self):
        index = json.loads((CACHE / "index.json").read_bytes())
        bank = json.loads((CACHE / "animations/player.animation.json").read_bytes())["animations"]
        self.assertEqual(set(self.clips), {row["name"] for row in index["clips"].values()})
        matched = 0
        for generated, meta in index["clips"].items():
            row = self.clips[meta["name"]]
            body = bank[generated]
            self.assertEqual(row["file"], meta["source"])
            self.assertEqual(row["duration"], body.get("animation_length"))
            self.assertEqual(row["loop"], body.get("loop", False))
            self.assertEqual(row["blend"], body.get("blend_weight"))
            self.assertEqual(set(row["tracks"]), set(body["bones"]))
            for bone, channels in body["bones"].items():
                self.assertEqual(set(row["tracks"][bone]), set(channels))
                for kind, raw in channels.items():
                    if isinstance(raw, (float, int)): raw = [raw] * 3
                    if isinstance(raw, list): raw = {"0": raw}
                    frames = row["tracks"][bone][kind]
                    self.assertEqual(len(frames), len(raw))
                    for (stamp, data), result in zip(sorted(raw.items(), key=lambda x: float(x[0])), frames):
                        point = data if isinstance(data, list) else data["post"]
                        mode = "linear" if isinstance(data, list) else data["lerp_mode"]
                        self.assertEqual(result, [float(stamp), point, point, mode])
                        matched += 1
        self.assertEqual(matched, 50667)

    @unittest.skipUnless(PROBE.is_file(), "build the C++ reader first")
    def test_native_bundle(self):
        probe = native(self.bundle)
        self.assertEqual(probe.returncode, 0, probe.stderr)
        self.assertEqual(json.loads(probe.stdout), {"clips": 273, "keys": 50667, "catmullrom": 441,
                         "events": 0, "past": 4, "channels": 2332, "hold": 39, "no_duration": 34,
                         "emotes": 4, "groups": 25})


if __name__ == "__main__":
    unittest.main(verbosity=2)
