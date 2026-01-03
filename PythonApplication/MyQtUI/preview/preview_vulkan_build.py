"""预览 Vulkan 动态库构建脚本（仅需运行 Python）。

说明：
    - 用于在本地调用 CMake 编译 `cpp/preview_vulkan`。
    - 若编译产物已存在则直接返回路径。
"""

from __future__ import annotations

import os
import platform
import shutil
import subprocess
from pathlib import Path


class BuildError(RuntimeError):
    """构建失败异常。"""


def _project_root() -> Path:
    """获取项目根目录。"""

    return Path(__file__).resolve().parents[2]


def _detect_lib_name() -> str:
    """根据平台返回动态库文件名。"""

    system = platform.system().lower()
    if system == "windows":
        return "preview_vulkan.dll"
    if system == "darwin":
        return "libpreview_vulkan.dylib"
    return "libpreview_vulkan.so"

def _detect_sdl_prefix_override() -> Path | None:
    """读取用户指定的 SDL 前缀路径。"""

    env_keys = ["SDL3_PREFIX", "SDL_PREFIX", "SDL_PREFIX_PATH"]
    for key in env_keys:
        value = os.environ.get(key)
        if not value:
            continue
        path = Path(value)
        if path.exists():
            return path
    return None


def _detect_macos_sdk_path() -> str | None:
    """在 macOS 上获取 SDK 路径。"""

    if platform.system().lower() != "darwin":
        return None
    xcrun = shutil.which("xcrun")
    if xcrun is None:
        return None
    try:
        result = subprocess.run(
            [xcrun, "--sdk", "macosx", "--show-sdk-path"],
            check=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
    except Exception:
        return None
    sdk_path = result.stdout.strip()
    return sdk_path if sdk_path else None

def _find_built_library(build_dir: Path) -> Path | None:
    """在构建目录中查找动态库产物。"""

    lib_name = _detect_lib_name()
    for path in build_dir.rglob(lib_name):
        return path
    return None


def _lib_links_to_homebrew_qt(lib_path: Path) -> bool:
    """兼容旧缓存：判断是否链接到了 Homebrew Qt。"""

    if platform.system().lower() != "darwin":
        return False

    otool = shutil.which("otool")
    if otool is None:
        return False

    try:
        result = subprocess.run(
            [otool, "-L", str(lib_path)],
            check=True,
            stdout=subprocess.PIPE,
            stderr=subprocess.PIPE,
            text=True,
        )
    except Exception:
        return False

    output = result.stdout
    return "/Cellar/qtbase" in output or "/Cellar/qt@6" in output


def _clean_build_cache(build_dir: Path) -> None:
    """清理构建缓存，避免 Qt 路径缓存导致链接错误。"""

    cache = build_dir / "CMakeCache.txt"
    if cache.exists():
        cache.unlink()
    cmake_files = build_dir / "CMakeFiles"
    if cmake_files.exists():
        shutil.rmtree(cmake_files, ignore_errors=True)


def build_preview_vulkan(force: bool = False) -> Path:
    """构建 preview_vulkan 动态库。

    Args:
        force: 是否强制重建（保留参数；当前始终清缓存并重新配置）。

    Returns:
        Path: 动态库路径。

    Raises:
        BuildError: 构建失败或找不到 CMake。
    """

    root = _project_root()
    source_dir = root / "cpp" / "preview_vulkan"
    build_dir = root / "build" / "preview_vulkan"

    if not source_dir.exists():
        raise BuildError("未找到 cpp/preview_vulkan，请确认目录是否存在")

    # 强制清理缓存，避免旧的构建产物残留导致符号不一致。
    cmake = shutil.which("cmake")
    if cmake is None:
        raise BuildError("未找到 cmake，请先安装 CMake 后再运行")

    build_dir.mkdir(parents=True, exist_ok=True)
    _clean_build_cache(build_dir)

    configure_cmd = [cmake, "-S", str(source_dir), "-B", str(build_dir)]
    build_cmd = [cmake, "--build", str(build_dir), "--config", "Release"]

    make_program = shutil.which("make")
    if make_program is None and Path("/usr/bin/make").exists():
        make_program = "/usr/bin/make"
    ninja_program = shutil.which("ninja")

    if make_program:
        configure_cmd.extend(["-G", "Unix Makefiles", "-DCMAKE_MAKE_PROGRAM=" + make_program])
    elif ninja_program:
        configure_cmd.extend(["-G", "Ninja"])

    c_compiler = shutil.which("clang")
    cxx_compiler = shutil.which("clang++")
    if c_compiler is None and Path("/Library/Developer/CommandLineTools/usr/bin/clang").exists():
        c_compiler = "/Library/Developer/CommandLineTools/usr/bin/clang"
    if cxx_compiler is None and Path("/Library/Developer/CommandLineTools/usr/bin/clang++").exists():
        cxx_compiler = "/Library/Developer/CommandLineTools/usr/bin/clang++"

    if c_compiler:
        configure_cmd.extend(["-DCMAKE_C_COMPILER=" + c_compiler])
    if cxx_compiler:
        configure_cmd.extend(["-DCMAKE_CXX_COMPILER=" + cxx_compiler])

    env = os.environ.copy()
    sdl_prefix = _detect_sdl_prefix_override()
    if sdl_prefix is not None:
        env["CMAKE_PREFIX_PATH"] = str(sdl_prefix)
        configure_cmd.extend(["-DCMAKE_PREFIX_PATH=" + str(sdl_prefix)])

    sdk_path = _detect_macos_sdk_path()
    if sdk_path:
        configure_cmd.extend(["-DCMAKE_OSX_SYSROOT=" + sdk_path])

    try:
        subprocess.run(configure_cmd, check=True, env=env)
        subprocess.run(build_cmd, check=True, env=env)
    except subprocess.CalledProcessError as exc:
        raise BuildError("CMake 构建失败，请检查日志输出") from exc

    built = _find_built_library(build_dir)
    if built is None:
        raise BuildError("构建完成但未找到动态库产物，请检查构建目录")

    return built


def ensure_preview_vulkan_built() -> Path:
    """确保预览 Vulkan 动态库已构建。"""

    return build_preview_vulkan(force=False)


if __name__ == "__main__":
    try:
        path = build_preview_vulkan()
    except BuildError as exc:
        print(str(exc))
        raise SystemExit(1) from exc
    print(f"构建完成：{path}")
