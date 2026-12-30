# Bundle schema v1

The encoded bundle is a UTF-8 JSON document. The Python importer is the trusted producer. The native reader consumes that document in memory, with a 64 MiB bound. It rejects malformed curves, missing referenced emotes, invalid time ordering and unsupported schema versions. It does not execute cues, expressions or classes.

| Field | Value |
|---|---|
| schema | Literal fabs-punchy-moves/1 |
| source | Manifest mod ID, version, Minecraft constraint and SHA-256 of both inputs |
| rig | Ten exact names for root, waist, body, head, right_arm, left_arm, right_leg, left_leg, right_item and left_item |
| clips | Array of clip records with unique case-sensitive IDs |
| compat | The complete compat/develop.json format 2 document, including cameras, emotes and all item groups |

The optional `compat.items` map addresses exact registry IDs. For example, an animation pack can provide `items["epicfight:iron_greatsword"].animations.attack`. Moves checks the named item before its animation group, then falls back to default actions. With Epic Fight loaded, the 32 members of its Java sword tag use the pack’s SWORD group. This includes Epic Fight’s spears and glove, and excludes Bokken. A recorded Epic Fight body track takes precedence over these fallback animations.

Each clip stores id, file, duration, loop, blend, tracks and cues. The duration is a number of seconds or null when the author supplied none. Keep keys after the stated end. Sample to the positive declared duration if present. Otherwise take the last track timestamp, with a minimum duration of 0.0001 seconds. A loop can be false, true or hold_on_last_frame. The hold_last_frame action flag is different. It starts a sequence at its final pose. A blend expression remains a string for the controller.

A track is addressed by bone then position, rotation or scale. Its value is an ordered list of [seconds, preXYZ, postXYZ, curve]. Each vector has three finite numbers. Rotation is in degrees. The curve is linear or catmullrom in the supplied pack. The reader also accepts easeInOutSine and easeOutBack. Explicit pre and post values are retained. Constants become a key at zero and scalar scales become uniform vectors. Cues are sorted by time as [seconds, kind, raw payload] with stable source order on ties. Supported kinds are timeline, sound_effects, particle_effects and oar.

The reference archive contains 40 animation files, 273 clips, 2,332 channels and 50,667 keys. Of those, 441 are Catmull-Rom controls. There are 98 repeat flags, 39 hold flags and 34 omitted durations. Four clips extend their data beyond the playback end. These are both hands of attack_1_add and step_add. The 43 clips in event files contain no timestamped event payloads. Their selection uses controller state. The two blend expressions remain metadata. The reference inventory finds 201 clip references, 156 distinct names and 241 matched clips. All 273 clips remain accessible, including 32 without a direct declarative match.

The adapter preserves 36 default actions, 25 item groups, four emotes and the complete compat document. Do not lowercase hello_nlegB, replace the hyphen in jump-landing or normalize debug names. In hand-aware lookup, try the requested hand suffix first. For a missing name ending in _alt, insert the hand before _alt. Only then use the original generic name. The original ZIP and JAR hashes are pinned in tests/test_import.py.
