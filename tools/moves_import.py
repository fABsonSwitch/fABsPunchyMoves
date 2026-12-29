"""Read a Moves animation pack and Fabric manifest without loading any classes.

The default command prints counts. The library returns the data in memory.
"""
import argparse
from collections import Counter
import hashlib
import json
import math
from pathlib import Path
from zipfile import ZipFile

SCHEMA = "fabs-punchy-moves/1"
ROOT = "assets/punchy_moves/"
RIG = ("root", "waist", "body", "head", "right_arm", "left_arm",
       "right_leg", "left_leg", "right_item", "left_item")
CUES = ("timeline", "sound_effects", "particle_effects", "oar")
CURVES = ("linear", "catmullrom", "easeInOutSine", "easeOutBack")
MAX_BYTES = 64 << 20


def unique(items):
    out = {}
    for key, value in items:
        if key in out:
            raise ValueError(f"Repeated field {key!r}")
        out[key] = value
    return out


def invalid(value):
    raise ValueError(f"Invalid number {value}")


def finite(value):
    if type(value) not in (int, float) or not math.isfinite(value):
        invalid(value)
    return value


def timestamp(value):
    t = finite(float(value))
    if t < 0:
        invalid(t)
    return t


def vector(raw, kind):
    if kind == "scale" and type(raw) in (float, int):
        raw = [raw] * 3
    if not isinstance(raw, list) or len(raw) != 3:
        raise ValueError(f"Invalid {kind} vector")
    return [finite(x) for x in raw]


def frames(raw, kind):
    if kind not in ("rotation", "position", "scale"):
        raise ValueError(f"Unknown channel {kind}")
    if not isinstance(raw, dict):
        raw = {"0": raw}
    if not raw:
        raise ValueError("Empty channel")
    keys = []
    for stamp, value in raw.items():
        if not isinstance(value, dict):
            value = {"post": value}
        if ("post" not in value or value.keys() - {"pre", "post", "lerp_mode", "easing"}
                or {"lerp_mode", "easing"} <= value.keys()):
            raise ValueError(f"Invalid curve at {stamp}")
        post = vector(value["post"], kind)
        pre = vector(value.get("pre", post), kind)
        mode = value.get("lerp_mode", value.get("easing", "linear"))
        if mode not in CURVES:
            raise ValueError(f"Unknown curve {mode}")
        keys.append([timestamp(stamp), pre, post, mode])
    keys.sort(key=lambda k: k[0])
    if any(a[0] >= b[0] for a, b in zip(keys, keys[1:])):
        raise ValueError("Duplicate numeric time")
    return keys


def clip(name, source, data):
    extra = data.keys() - {"bones", "animation_length", "loop", "blend_weight", *CUES}
    if not name or extra:
        raise ValueError(f"Unknown fields in {name!r} {extra}")
    loop = data.get("loop", False)
    if type(loop) is not bool and loop != "hold_on_last_frame":
        raise ValueError(f"Unsupported loop {loop}")
    duration = data.get("animation_length")
    if "animation_length" in data and finite(duration) < 0:
        invalid(duration)
    weight = data.get("blend_weight")
    if "blend_weight" in data and not isinstance(weight, str):
        finite(weight)
    tracks = {}
    for bone, channels in data.get("bones", {}).items():
        if bone not in RIG or not channels:
            raise ValueError(f"Unsupported or empty bone {bone} in {name}")
        tracks[bone] = {kind: frames(raw, kind) for kind, raw in channels.items()}
    # Keep payloads opaque, including any arrays or compound cue strings.
    cues = [[timestamp(t), field, payload]
            for field, group in data.items() if field in CUES for t, payload in group.items()]
    cues.sort(key=lambda cue: cue[0])
    return {"id": name, "file": source, "duration": duration, "loop": loop,
            "blend": weight, "tracks": tracks, "cues": cues}


def documents(archive, wanted):
    with ZipFile(archive) as z:
        names = z.namelist()
        if len(names) != len(set(names)):
            raise ValueError("Duplicate archive member")
        selected = sorted(k for k in names if wanted(k))
        if sum(z.getinfo(k).file_size for k in selected) > MAX_BYTES:
            raise ValueError("Animation data over budget")
        for key in selected:
            yield key, json.loads(z.read(key).decode("utf-8-sig"), object_pairs_hook=unique,
                                  parse_constant=invalid, parse_float=lambda x: finite(float(x)))


def digest(path):
    with open(path, "rb") as stream:
        return hashlib.file_digest(stream, "sha256").hexdigest()


def load(pack, jar):
    meta = dict(documents(jar, lambda k: k == "fabric.mod.json")).get("fabric.mod.json", {})
    if meta.get("id") != "punchy_moves" or not isinstance(meta.get("version"), str):
        raise ValueError("Expected a Punchy Moves Fabric manifest")
    bindings = ROOT + "compat/develop.json"
    prefix = ROOT + "animations/"
    def selected(key):
        return key == bindings or key.startswith(prefix) and key.endswith(".animation.json")
    clips = {}
    compat = None
    for name, doc in documents(pack, selected):
        if name == bindings:
            compat = doc
            continue
        if set(doc) != {"format_version", "animations"} or doc["format_version"] != "1.8.0":
            raise ValueError(f"Unexpected animation format {name}")
        for identity, raw in doc["animations"].items():
            if identity in clips:
                raise ValueError(f"Duplicate clip {identity!r}")
            clips[identity] = clip(identity, name, raw)
    if not clips or not isinstance(compat, dict) or compat.get("format_version") != 2:
        raise ValueError("Expected animation files and compat version 2")
    for field in ("defaults", "item_groups", "empty_hand", "cameras", "emotes"):
        if not isinstance(compat.get(field), dict):
            raise ValueError(f"Missing compat section {field}")
    ids = set()
    for entry in compat["emotes"]["entries"]:
        if not entry["id"] or entry["id"] in ids or entry["animation"] not in clips:
            raise ValueError("Duplicate or unresolved emote")
        ids.add(entry["id"])
    return {"schema": SCHEMA, "source": {"mod": meta["id"], "version": meta["version"],
            "minecraft": meta["depends"]["minecraft"], "pack_sha256": digest(pack),
            "jar_sha256": digest(jar)}, "rig": list(RIG), "clips": list(clips.values()),
            "compat": compat}


def candidates(name, ids):
    """Catalogue matches only. Leave hand and fallback precedence to the runtime."""
    variants = [name]
    for hand in ("right", "left"):
        variants.append(f"{name}_{hand}")
        if name.endswith("_alt"):
            variants.append(f"{name[:-4]}_{hand}_alt")
    return [k for k in variants if k in ids]


def report(bundle):
    clips, compat = bundle["clips"], bundle["compat"]
    stats = Counter()
    kinds, bones, files = Counter(), Counter(), set()
    beyond = []
    for row in clips:
        files.add(row["file"])
        stats["clips"] += 1
        stats["event_file_clips"] += "/events-" in row["file"]
        stats["no_duration"] += row["duration"] is None
        stats["hold"] += row["loop"] == "hold_on_last_frame"
        stats["repeat"] += row["loop"] is True
        stats["blend_expressions"] += isinstance(row["blend"], str)
        stats["cues"] += len(row["cues"])
        last = 0
        for bone, channels in row["tracks"].items():
            bones[bone] += 1
            for keys in channels.values():
                stats["channels"] += 1
                stats["keys"] += len(keys)
                kinds.update(k[3] for k in keys)
                last = max(last, keys[-1][0])
        if row["duration"] is not None and last > row["duration"]:
            beyond.append(row["id"])
    return {**stats, "files": len(files), "curves": kinds, "bones": bones,
            "keys_past_end": beyond, "emotes": len(compat["emotes"]["entries"]),
            "item_groups": len(compat["item_groups"]), "defaults": len(compat["defaults"]["animations"])}


def encode(bundle):
    return json.dumps(bundle, ensure_ascii=False, separators=(",", ":"), allow_nan=False).encode()


if __name__ == "__main__":
    args = argparse.ArgumentParser(description=__doc__)
    args.add_argument("pack", type=Path)
    args.add_argument("jar", type=Path)
    args.add_argument("--output", type=Path, help="Write a local animation bundle for the client")
    opts = args.parse_args()
    bundle = load(opts.pack, opts.jar)
    if opts.output:
        import tempfile
        data = encode(bundle)
        if not 0 < len(data) <= 64 * 1024 * 1024:
            raise ValueError("Animation bundle exceeds the client size limit")
        if opts.output.resolve() in (opts.pack.resolve(), opts.jar.resolve()):
            raise ValueError("Output cannot replace an input")
        opts.output.parent.mkdir(parents=True, exist_ok=True)
        with tempfile.NamedTemporaryFile(dir=opts.output.parent, delete=False) as f:
            temp = Path(f.name)
            f.write(data)
        try:
            temp.replace(opts.output)
        finally:
            temp.unlink(missing_ok=True)
    print(json.dumps(report(bundle), indent=2))
