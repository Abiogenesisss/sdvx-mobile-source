"""Compile and run the synthetic StageChart audio regression on the host.

Example (PowerShell, VS developer shell):
  python -B tools/test_stage_audio.py --cxx cl --json-include D:/path/to/json/include
With GCC/Clang use --cxx g++ or --cxx clang++. No Android SDK or HDD is required.
"""

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import tempfile


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--cxx", default=os.environ.get("CXX"))
    parser.add_argument("--json-include", type=Path, help="directory containing nlohmann/json.hpp")
    args = parser.parse_args()
    names = (args.cxx,) if args.cxx else ("clang++", "g++", "cl")
    compiler = next((path for name in names if (path := shutil.which(name))), None)
    if not compiler:
        parser.error("a host C++20 compiler is required; use --cxx")

    tools = Path(__file__).resolve().parent
    source = tools.parent / "development" / "android-native" / "src" / "main" / "cpp"
    includes = []
    if args.json_include:
        json_include = args.json_include.resolve()
        if not (json_include / "nlohmann" / "json.hpp").is_file():
            parser.error("--json-include must contain nlohmann/json.hpp")
        includes.append(json_include)
    elif os.name == "nt":
        toolchain = Path(os.environ.get("SDVX_TOOLCHAIN", "D:/Dev/sdvx-source-tools"))
        candidate = toolchain / "native-deps" / "json-3.12.0" / "include"
        if (candidate / "nlohmann" / "json.hpp").is_file():
            includes.append(candidate.resolve())

    with tempfile.TemporaryDirectory(prefix="sdvx-stage-audio-") as tmp:
        binary = str(Path(tmp) / ("stage-audio.exe" if os.name == "nt" else "stage-audio"))
        # Use relative filenames so a Windows compiler need not open the checkout's
        # Unicode path directly. Preserve the runtime's include paths.
        files = ["chart/stage_chart.cpp", "chart/judgment.cpp", "audio/chart_dsp.cpp"]
        for name in [*files, "chart/stage_chart.h"]:
            dest = Path(tmp) / name
            dest.parent.mkdir(exist_ok=True)
            shutil.copyfile(source / name, dest)
        shutil.copyfile(tools / "test_stage_audio.cpp", Path(tmp) / "test_stage_audio.cpp")
        files.insert(0, "test_stage_audio.cpp")
        includes.append(Path("."))
        if Path(compiler).stem.lower() in ("cl", "clang-cl"):
            command = [compiler, "/nologo", "/std:c++20", "/EHsc", "/utf-8",
                       *[f"/I{path}" for path in includes], *files, f"/Fe{binary}"]
        else:
            command = [compiler, "-std=c++20", *[f"-I{path}" for path in includes],
                       *files, "-o", binary]
        subprocess.run(command, cwd=tmp, check=True)
        subprocess.run([binary], cwd=tmp, check=True)


if __name__ == "__main__":
    main()
