# Offline Moves tests

Use Python 3.11 or newer, C++20, GLM and nlohmann/json. Run from the project root in a Visual Studio developer shell, or select a compiler with `--compiler`.

    python -B tools/check.py --include path/to/glm/include --include path/to/json/include
    python -B tools/check.py --include path/to/include --inputs path/to/authorized/files --bundle path/to/animations.bundle

Each include directory should contain either `glm/glm.hpp` or `nlohmann/json.hpp`. A single directory can contain both. Use `--jobs 1` to build serially.

The first command exercises synthetic curves, presentation, ownership receipts, stock and articulated rig signatures, key assignment, camera motion, selection and facial overlays. Face tests use synthetic skin grids, geometry measurements and aggregate eyelid and gaze timing from the supplied Expressions classes. The harness also compiles the private-data tests and lists skips. It extracts selected host functions from the current sources into a temporary directory and compiles them against small client stand-ins. A renamed host function or changed interface may require updating the extraction markers in `tools/check.py`.

Supply the authorized `Fluid-Foolish-1.0.2.zip` and `punchy-moves-1.1d-fabric-26.4.jar` together with `--inputs` to test private source hashes, clips, groups, pose playback, emotes, controls and dive transitions. The optional `--bundle` flag compares a built bundle byte for byte with a fresh import. It can also be used alone for playback tests. The suite removes its temporary files on exit.

No launcher, world, native mod installation or running game is required. These tests cannot verify SDK hook registration, final GPU geometry, actual font rendering, camera obstruction in a live world or multiplayer and replay behavior.
