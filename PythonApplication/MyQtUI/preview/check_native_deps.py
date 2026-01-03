from __future__ import annotations

import shutil
import subprocess
from pathlib import Path


def _check_cmd(name: str) -> bool:
    return shutil.which(name) is not None


def _run(cmd: list[str]) -> bool:
    try:
        subprocess.run(cmd, check=True, stdout=subprocess.PIPE, stderr=subprocess.PIPE)
        return True
    except Exception:
        return False


def _check_cmake() -> bool:
    return _check_cmd("cmake")


def _check_qmake_or_qtpaths() -> bool:
    return _check_cmd("qmake") or _check_cmd("qtpaths")


def _check_vulkan_loader() -> bool:
    return _check_cmd("vulkaninfo")


def _check_moltenvk() -> bool:
    candidates = [
        "/Library/Frameworks/MoltenVK.framework",
        "/usr/local/lib/libMoltenVK.dylib",
        "/opt/homebrew/lib/libMoltenVK.dylib",
    ]
    return any(Path(p).exists() for p in candidates)


def main() -> None:
    print("CMake:", "OK" if _check_cmake() else "缺失")
    print("Qt6 (qmake/qtpaths):", "OK" if _check_qmake_or_qtpaths() else "缺失")
    print("Vulkan SDK (vulkaninfo):", "OK" if _check_vulkan_loader() else "缺失")
    print("MoltenVK:", "OK" if _check_moltenvk() else "缺失")


if __name__ == "__main__":
    main()
