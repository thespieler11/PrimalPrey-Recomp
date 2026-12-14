"""Build and inspect Windows x64 targets on macOS. Never execute the outputs."""
import argparse
import os
from pathlib import Path
import subprocess
import sys
import tempfile

ROOT = Path(__file__).resolve().parent
TESTS = {"input_tests", "controller_tests", "replay_tests", "route_tests", "profile_tests",
         "store_tests", "menu_tests", "picker_tests", "host_tests", "driver_tests",
         "host_route_audit", "profile_conflict_tests", "recovery_prompt_tests", "calibration_tests"}
OUTPUT_APIS = {"SendInput", "keybd_event", "mouse_event", "SetCursorPos", "SDL_StartTextInput",
               "SDL_WarpMouseInWindow", "SDL_WarpMouseGlobal", "SDL_SetWindowRelativeMouseMode"}


def inspect(reader, path):
    output = subprocess.check_output([reader, "--coff-imports", path], text=True)
    if "Format: COFF-x86-64" not in output.splitlines():
        raise ValueError(f"{path.name} expected Windows x64")
    symbols = {line.split()[1] for line in output.splitlines() if line.startswith("  Symbol: ")}
    if not symbols or symbols & OUTPUT_APIS:
        raise ValueError(f"{path.name} missing imports or unexpected desktop API {symbols & OUTPUT_APIS}")
    if path.stem == "pad_monitor":
        needed = {"XInputGetState", "SDL_GetGamepads", "SDL_GetGamepadAxis", "SDL_GetGamepadButton"}
        if needed - symbols:
            raise ValueError(f"Monitor missing imports {needed - symbols}")
    elif "XInputGetState" in symbols:
        raise ValueError(f"{path.name} imports the live slot reader")


def build(tools, sdk):
    tools = tools.resolve(strict=True) / "bin"
    sdk = sdk.resolve(strict=True)
    env = dict(os.environ, PATH=str(tools) + os.pathsep + os.environ["PATH"])
    parent = ROOT / "build/mac"
    parent.mkdir(parents=True, exist_ok=True)
    root = Path(tempfile.mkdtemp(prefix="cross-", dir=parent))
    for variant in ("default", "sdl"):
        out = root / variant
        sdl = variant == "sdl"
        options = ["-DPREY_INPUT_SDL=ON", f"-DSDL3_DIR={sdk / 'cmake'}"] if sdl else ["-DPREY_INPUT_SDL=OFF"]
        subprocess.run([
            "cmake", "-S", ROOT, "-B", out, "-G", "Unix Makefiles", "-DCMAKE_SYSTEM_NAME=Windows",
            "-DCMAKE_SYSTEM_PROCESSOR=x86_64", "-DCMAKE_TRY_COMPILE_TARGET_TYPE=STATIC_LIBRARY",
            "-DCMAKE_CXX_COMPILER=x86_64-w64-mingw32-clang++", "-DCMAKE_RC_COMPILER=x86_64-w64-mingw32-windres",
            "-DCMAKE_REQUIRE_FIND_PACKAGE_Python3=ON", "-DCMAKE_BUILD_TYPE=Release",
            "-DCMAKE_CXX_FLAGS=-Wall -Wextra -Wpedantic -Werror", *options,
        ], env=env, check=True)
        subprocess.run(["cmake", "--build", out, "--parallel", "4"], env=env, check=True)
        binaries = sorted(out.glob("*.exe"))
        expected = TESTS | ({"pad_monitor", "timing_tests", "handoff_tests"} if sdl else set())
        if {p.stem for p in binaries} != expected:
            raise ValueError(f"Unexpected target set in {out}")
        for path in binaries:
            inspect(tools / "llvm-readobj", path)
        if sdl and (out / "SDL3.dll").read_bytes() != (sdk / "lib/x64/SDL3.dll").read_bytes():
            raise ValueError("Staged SDL3.dll differs from supplied x64 SDK")
        print(variant, len(binaries), "Windows x64 files linked and inspected", flush=True)
    print("No Windows programs executed. Keep cross-build output local.", root)


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("llvm_mingw", type=Path, help="unpacked macOS LLVM-MinGW directory")
    parser.add_argument("sdl_vc", type=Path, help="SDL3 VC development directory containing cmake and lib")
    args = parser.parse_args()
    if sys.platform != "darwin":
        parser.error("This cross-check is for macOS hosts")
    try:
        build(args.llvm_mingw, args.sdl_vc)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        sys.exit(str(error))
