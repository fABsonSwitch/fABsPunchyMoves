"""Run the offline Moves suite with a C++20 compiler, GLM and nlohmann/json."""
import argparse
from concurrent.futures import ThreadPoolExecutor
import json
import os
from pathlib import Path
import subprocess
import sys
from tempfile import TemporaryDirectory

ROOT = Path(__file__).resolve().parents[1]
SRC, TESTS = ROOT / "src", ROOT / "tests"
EXE = ".exe" if os.name == "nt" else ""
PACK = "Fluid-Foolish-1.0.2.zip"
JAR = "punchy-moves-1.1d-fabric-26.4.jar"


def host_adapters(work):
    """Compile the current host logic against small stand-ins for the client."""
    def read(name):
        return (SRC / name).read_text(encoding="utf-8")

    def cut(source, first, end):
        start = source.index(first)
        return source[start:source.index(end, start)]

    def emit(name, text):
        (work / name).write_text(text + "\n", encoding="utf-8")

    settings = read("MovesConfig.cpp")
    emit("menu.inl", cut(settings, "using Json=", "void warn() noexcept") +
         cut(settings, "void save(void*)", "struct Menu {") +
         cut(settings, "constexpr Text id=", "} // namespace"))
    camera = read("MovesCamera.cpp")
    emit("Frame.inc", cut(camera, "Angles orbitInput(", "std::array<std::atomic<std::shared_ptr<Frame>>"))
    capture = read("MovesCapture.cpp")
    emit("Capture.inl", capture[capture.index("#include <array>"):])
    client = read("Client.cpp")
    emit("poses.inl", cut(client, "struct Poses {", "ModeSignal epicState()"))
    emit("lookup.inl", cut(client, "body::Receipt lookup(", "void clear()"))
    emit("view.inl", cut(client, "std::uint32_t PunchyMoves_ViewV1(", "class Mod {"))
    body = read("MovesBody.cpp")
    emit("scope.inl", cut(body, "struct Edit {", "LL_TYPE_INSTANCE_HOOK(BodyFrame,"))
    emit("keys.inl", cut(client, "    int code=e.keyCode();", "    if (!down ||"))
    dispatch, = (line for line in client.splitlines() if "emotes::take()" in line)
    emit("dispatch.inl", dispatch)
    for name in ("Editor", "Emotes"):
        source = read("Moves" + name + ".cpp")
        pointer = cut(source, "void pointer(ll::event::MouseInputEvent& e)", "\n}")
        emit("mouse" + name + ".inl", pointer[pointer.index("    if (!visible()"):])
    editor = read("MovesEditor.cpp")
    canvas = cut(editor, "struct Canvas {", "std::mutex lifecycle;")
    draw = cut(editor, "struct RestoreTextAlpha {", "close=panel.close;")
    emit("ActualCanvas.inl", canvas + "void drawActual(MinecraftUIRenderContext& ui) {" + draw + "}")


def compile_test(name, compiler, includes, work, env):
    msvc = Path(compiler).name.lower() in ("cl", "cl.exe", "clang-cl", "clang-cl.exe")
    if msvc:
        flags = ["/nologo", "/W4", "/WX", "/EHsc", "/MD", "/utf-8", "/std:c++20", "/UNDEBUG",
                 "/external:W0", "/I" + str(SRC), "/I" + str(work), "/Fe:" + name + EXE]
        flags += ["/external:I" + str(path) for path in includes]
    else:
        flags = ["-std=c++20", "-Wall", "-Wextra", "-Werror", "-UNDEBUG", "-pthread",
                 "-I", str(SRC), "-I", str(work), "-o", name + EXE]
        for path in includes:
            flags += ["-isystem", str(path)]
    return subprocess.run([compiler, *flags, TESTS / (name + ".cpp")], cwd=work, env=env,
                          stdout=subprocess.PIPE, stderr=subprocess.STDOUT)


def suite(args, work):
    env = dict(os.environ, MOVES_BIN=str(work), TMP=str(work), TEMP=str(work), TMPDIR=str(work))
    bundle = b""
    if args.inputs:
        sys.dont_write_bytecode = True
        import moves_import
        env["MOVES_INPUT"] = str(args.inputs)
        bundle = moves_import.encode(moves_import.load(args.inputs / PACK, args.inputs / JAR))
    if args.bundle:
        data = args.bundle.read_bytes()
        if bundle and data != bundle:
            raise ValueError("Supplied bundle differs from the fresh private import")
        bundle = data
    if bundle:
        (work / "animations.bundle").write_bytes(bundle)
        (work / "compat.json").write_text(json.dumps(json.loads(bundle)["compat"]), encoding="utf-8")
        print("Testing the supplied animation data", flush=True)
    else:
        print("Synthetic fixtures only. Use --inputs to include private pack tests.", flush=True)

    host_adapters(work)
    names = ["BundleProbe", *sorted(p.stem for p in TESTS.glob("*Tests.cpp"))]
    with ThreadPoolExecutor(args.jobs) as pool:
        compiled = list(pool.map(lambda name: compile_test(name, args.compiler, args.include, work, env), names))

    def run(label, argv, data=b""):
        print(f"\n[{label}]", flush=True)
        result = subprocess.run(argv, input=data, cwd=work, env=env)
        if result.returncode:
            failed.append(label)

    failed, skipped = [], []
    for name, result in zip(names, compiled):
        if result.returncode:
            print(f"\n[{name}] compile failed", flush=True)
            sys.stdout.buffer.write(result.stdout)
            sys.stdout.flush()
            failed.append(name)
            continue
        if name == "BundleProbe":
            continue  # Invoked by the import tests with valid and rejected inputs.
        if not bundle and name in ("CaptureTests", "ControllerTests", "WheelTests", "HeldEmoteTests", "LifecycleTests"):
            skipped.append(name)
            continue
        argv = [work / (name + EXE)]
        if bundle:
            if name == "CameraTests":
                argv.append("compat.json")
            if name in ("DiveTests", "HeldEmoteTests", "LifecycleTests"):
                argv.append("animations.bundle")
        data = bundle if name in ("RigTests", "ControllerTests", "WheelTests", "CaptureTests") else b""
        if name == "SamplerTests" and not args.inputs:
            data = bundle
        run(name, argv, data)
    run("Import", [sys.executable, "-B", TESTS / "test_import.py"])
    if skipped:
        print("Private data required for", ", ".join(skipped))
    if failed:
        print("FAILED", ", ".join(failed), file=sys.stderr)
        return 1
    print(f"PASS {len(names)} native programs compiled and {len(names)-1-len(skipped)} test suites run plus import checks")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--include", type=Path, action="append", default=[],
                        help="include directory, repeat for separate GLM and nlohmann roots")
    parser.add_argument("--inputs", type=Path, help="directory containing the matching private ZIP and JAR")
    parser.add_argument("--bundle", type=Path, help="check an existing animation bundle, optionally against --inputs")
    parser.add_argument("--compiler", default="cl.exe" if os.name == "nt" else "c++")
    parser.add_argument("--jobs", type=int, default=2, help="parallel C++ builds")
    args = parser.parse_args()
    args.include = [p.resolve() for p in args.include]
    if args.jobs < 1:
        parser.error("--jobs must be positive")
    if not args.inputs and os.getenv("MOVES_INPUT"):
        args.inputs = Path(os.environ["MOVES_INPUT"])
    if not args.inputs and (ROOT / "inputs" / PACK).is_file():
        args.inputs = ROOT / "inputs"
    if args.inputs:
        args.inputs = args.inputs.resolve()
        for name in (PACK, JAR):
            if not (args.inputs / name).is_file():
                parser.error("missing input " + name)
    if args.bundle and not args.bundle.is_file():
        parser.error("missing bundle " + str(args.bundle))
    with TemporaryDirectory(dir=TESTS) as tmp:
        return suite(args, Path(tmp))


if __name__ == "__main__":
    sys.exit(main())
