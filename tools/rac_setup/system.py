"""What a game's build needs on this computer, checked before the setup starts building: a missing tool stops the setup with the
line that installs it, not with an error later.

A game names what it needs by the keys of TABLE, in its tools/setup.json: "needs" (the setup stops without them), "wants" (said,
and the setup goes on), each a list, or {"linux": [...], "windows": [...], "macos": [...]}. What the build downloads itself is
not checked."""
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

from .console import ask, color, fail, ok, warn

WINDOWS = os.name == "nt"
MACOS = sys.platform == "darwin"
SYSTEM = "windows" if WINDOWS else "macos" if MACOS else "linux"
SETUP_CMD = "setup.cmd" if WINDOWS else "./setup.sh"


def detect_distro():
    """debian, fedora or arch (os-release's ID and ID_LIKE), or None."""
    data = {}
    try:
        with open("/etc/os-release", encoding="utf-8") as f:
            for line in f:
                if "=" in line:
                    k, v = line.rstrip("\n").split("=", 1)
                    data[k] = v.strip('"').lower()
    except OSError:
        return None
    ids = [data.get("ID", "")] + data.get("ID_LIKE", "").split()
    for family, names in (("debian", ("debian", "ubuntu")), ("fedora", ("fedora", "rhel", "centos")),
                          ("arch", ("arch",))):
        if any(i in names for i in ids):
            return family
    return None


def pkg_config(*modules):
    if not shutil.which("pkg-config"):
        return False
    return subprocess.run(["pkg-config", "--exists", *modules], stdout=subprocess.DEVNULL,
                          stderr=subprocess.DEVNULL).returncode == 0


def has_header(*paths):
    return any(Path(root, p).exists() for root in ("/usr/include", "/usr/local/include") for p in paths)


def cmake_ok():
    """CMake 3.20 or newer (CMakeLists.txt's cmake_minimum_required)."""
    if not shutil.which("cmake"):
        return False
    try:
        ver = subprocess.check_output(["cmake", "--version"], text=True).split()[2]
        return tuple(int(x) for x in ver.split(".")[:2]) >= (3, 20)
    except (subprocess.SubprocessError, ValueError, IndexError, OSError):
        return False


def compiler_version(name):
    """(is clang, major version) of a C++ compiler in PATH, or None."""
    path = shutil.which(name)
    if not path:
        return None
    try:
        out = subprocess.check_output([path, "--version"], text=True)
        ver = int(subprocess.check_output([path, "-dumpversion"], text=True).strip().split(".")[0])
    except (subprocess.SubprocessError, ValueError, OSError):
        return None
    return "clang" in out.lower(), ver


def compiler_ok():
    """A C++20 compiler: clang 15+ (the one the game is built and checked with), or GCC 13+."""
    for name in ("clang++", "c++", "g++"):
        v = compiler_version(name)
        if v is not None and v[1] >= (15 if v[0] else 13):
            return True
    return False


def make_ok():
    """The build tool CMake's default generator uses (make; Ninja when CMAKE_GENERATOR says so)."""
    if os.environ.get("CMAKE_GENERATOR", "").lower().startswith("ninja"):
        return shutil.which("ninja") is not None
    return shutil.which("make") is not None or shutil.which("gmake") is not None


def opengl_ok():
    return pkg_config("gl") or has_header("GL/gl.h")


def x11_ok():
    """GLFW 3.4's X11 backend: Xlib with RandR, Xinerama, Xcursor and XInput2's headers."""
    return all(has_header(h) for h in ("X11/Xlib.h", "X11/extensions/Xrandr.h", "X11/extensions/Xinerama.h",
                                       "X11/Xcursor/Xcursor.h", "X11/extensions/XInput2.h"))


def wayland_ok():
    """GLFW 3.4's Wayland backend: libwayland, wayland-scanner and xkbcommon."""
    return (shutil.which("wayland-scanner") is not None and (pkg_config("wayland-client") or has_header("wayland-client.h"))
            and (pkg_config("xkbcommon") or has_header("xkbcommon/xkbcommon.h")))


def glslc_ok():
    return shutil.which("glslc") is not None or shutil.which("glslangValidator") is not None


def avcodec_ok():
    return pkg_config("libavcodec", "libavutil") or has_header("libavcodec/avcodec.h")


def vulkan_driver_ok():
    """A Vulkan driver (an ICD's manifest where the loader looks for it): Mesa's, or a GPU vendor's."""
    dirs = ["/usr/share/vulkan/icd.d", "/etc/vulkan/icd.d", "/usr/local/share/vulkan/icd.d"]
    return any(Path(d).is_dir() and any(Path(d).glob("*.json")) for d in dirs)


def prefixes():
    """Where CMake looks for a library that no option places: the system's folders, the Vulkan SDK's and CMAKE_PREFIX_PATH's
    when they are set, and the folder above each bin in PATH."""
    out = ["/usr", "/usr/local", os.environ.get("VULKAN_SDK")] + os.environ.get("CMAKE_PREFIX_PATH", "").split(os.pathsep)
    out += [os.path.dirname(d) for d in os.environ.get("PATH", "").split(os.pathsep) if os.path.basename(d) in ("bin", "sbin")]
    return [Path(p) for p in dict.fromkeys(out) if p]


def vulkan_ok():
    """Vulkan's headers and its loader's library, as CMake's FindVulkan wants them: both. pkg-config alone does not say so, as
    some systems (Arch) keep vulkan.pc in the loader's package and the headers in another."""
    if MACOS:
        return brew_file("include/vulkan/vulkan.h")
    if WINDOWS:
        return pkg_config("vulkan")
    at = prefixes()
    return (any((p / "include/vulkan/vulkan.h").is_file() for p in at)
            and (pkg_config("vulkan") or any(next(p.glob(lib), None) for p in at
                                             for lib in ("lib/libvulkan.so", "lib64/libvulkan.so", "lib/*-linux-gnu/libvulkan.so"))))


def brew_file(path):
    return any(Path(root, path).exists() for root in ("/opt/homebrew", "/usr/local"))


def lib_ok(module, header, brew):
    """A library's development files: by pkg-config, or its header; on macOS, the file Homebrew's formula puts there."""
    return lambda: brew_file(brew) if MACOS else pkg_config(*module.split()) or (not WINDOWS and has_header(header))


def program_ok(*names):
    return lambda: any(shutil.which(n) for n in names)


# key: (what, check, the packages: Debian / Ubuntu's, Fedora's, Arch's, MSYS2 CLANG64's, Homebrew's; None: not there)
TABLE = {
    "cmake": ("CMake 3.20 or newer", cmake_ok, "cmake", "cmake", "cmake", "cmake", "cmake"),
    "make": ("make (the build tool)", make_ok, "make", "make", "make", None, None),
    "ninja": ("Ninja (the build tool)", program_ok("ninja"), "ninja-build", "ninja-build", "ninja", "ninja", "ninja"),
    "compiler": ("clang 15 or newer (or GCC 13+)", compiler_ok, "clang", "clang", "clang", "clang", None),
    "pkg-config": ("pkg-config", program_ok("pkg-config"), "pkg-config", "pkgconf-pkg-config", "pkgconf", "pkgconf", "pkgconf"),
    "opengl": ("OpenGL's development files", opengl_ok, "libgl-dev", "mesa-libGL-devel", "mesa", None, None),
    "x11": ("X11's development files (the window, GLFW)", x11_ok,
            "libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev",
            "libX11-devel libXrandr-devel libXinerama-devel libXcursor-devel libXi-devel",
            "libx11 libxrandr libxinerama libxcursor libxi", None, None),
    "wayland": ("Wayland's development files (the window, GLFW)", wayland_ok,
                "libwayland-dev libxkbcommon-dev wayland-protocols", "wayland-devel libxkbcommon-devel wayland-protocols-devel",
                "wayland libxkbcommon wayland-protocols", None, None),
    "sdl3": ("SDL3's development files (the window, the sound, the gamepads)",
             lib_ok("sdl3", "SDL3/SDL.h", "include/SDL3/SDL.h"), "libsdl3-dev", "SDL3-devel", "sdl3", "sdl3", "sdl3"),
    "vulkan": ("Vulkan's development files (the headers and the loader)", vulkan_ok,
               "libvulkan-dev", "vulkan-headers vulkan-loader-devel", "vulkan-headers vulkan-icd-loader",
               "vulkan-headers vulkan-loader", "vulkan-headers vulkan-loader"),
    "vulkan-loader": ("the Vulkan loader", lambda: not MACOS or brew_file("lib/libvulkan.1.dylib"),
                      "libvulkan1", "vulkan-loader", "vulkan-icd-loader", "vulkan-loader", "vulkan-loader"),
    "moltenvk": ("MoltenVK (Vulkan on Metal)", lambda: not MACOS or brew_file("lib/libMoltenVK.dylib"),
                 None, None, None, None, "molten-vk"),
    "glslc": ("glslc (the shader compiler: the Vulkan renderer)", program_ok("glslc"),
              "glslc", "glslc", "shaderc", "shaderc", "shaderc"),
    "glsl": ("glslc (the shader compiler: the Vulkan renderer)", program_ok("glslc", "glslangValidator"),
             "glslc", "glslc", "shaderc", "shaderc", "shaderc"),
    "avcodec": ("FFmpeg's libavcodec (the game's movies)", lib_ok("libavcodec libavutil", "libavcodec/avcodec.h", "include/libavcodec/avcodec.h"),
                "libavcodec-dev", "libavcodec-free-devel", "ffmpeg", "ffmpeg", "ffmpeg"),
    "vulkan-driver": ("a Vulkan driver (the game needs one to start; the build does not)", vulkan_driver_ok,
                      "mesa-vulkan-drivers", "mesa-vulkan-drivers", "vulkan-radeon", None, None),
}
INSTALL = {"debian": "sudo apt install", "fedora": "sudo dnf install", "arch": "sudo pacman -S --needed"}
DISTRO_NAME = {"debian": "Debian / Ubuntu", "fedora": "Fedora", "arch": "Arch"}


def missing(game, which):
    keys = game.get(which, [])
    if isinstance(keys, dict):
        keys = keys.get(SYSTEM, [])
    return [TABLE[k] for k in keys if not TABLE[k][1]()]


def packages(deps, column):
    return list(dict.fromkeys(p for d in deps if d[column] for p in d[column].split()))


def bad_folder_char(root):
    """The character in the game's folder that cuts a build command in two on Windows, or None (toolchain.ps1 says the same
    before it downloads the tools: this is for a shell with its own)."""
    bad = re.search(r"[&^;]" if " " in str(root) else r"[&^;(,=]", str(root))
    return bad.group() if bad else None


def check_system(game, root):
    """Stops the setup (exit 1), with the line that installs it, when something the build needs is missing."""
    if WINDOWS and bad_folder_char(root):
        fail(f"The game's folder has a character the build tools cannot handle: {bad_folder_char(root)}\n    {root}\n"
             f"  Move the game to a folder without it in its path, for example C:\\Games\\{game['project']}, then run {SETUP_CMD} again.")
    needs, wants = missing(game, "needs"), missing(game, "wants")
    for dep in wants:
        warn(f"Not found: {dep[0]}.")
    if not needs:
        ok("Everything needed to build the game is installed.")
    for dep in needs:
        print(color("1;31", f"  Missing: {dep[0]}"))
    if not needs and not wants:
        return
    if WINDOWS:
        cmd = "pacman -S --needed " + " ".join("mingw-w64-clang-x86_64-" + p for p in packages(needs + wants, 5))
        print("\n  setup.cmd prepares these tools itself (in .toolchain\\). From your own MSYS2 CLANG64 shell:\n    " + color("1", cmd))
    elif MACOS:
        if any(d is TABLE["compiler"] for d in needs):
            print(f"\n  Apple's tools: {color('1', 'xcode-select --install')}")
        brew = packages(needs + wants, 6)
        if brew:
            print(f"\n  With Homebrew (https://brew.sh): {color('1', 'brew install ' + ' '.join(brew))}")
    else:
        distro = detect_distro()
        if distro is None:
            print("\n  Install what is missing with your distribution's package manager.")
        else:
            # (the launcher shows this line and offers to copy it: "sudo apt install ...", at the line's start)
            cmd = f"{INSTALL[distro]} " + " ".join(packages(needs + wants, {"debian": 2, "fedora": 3, "arch": 4}[distro]))
            print(f"\n  To install what is missing on {DISTRO_NAME[distro]}:\n    {color('1', cmd)}")
            if needs and ask("Run this command now (it asks for your password)?", False):
                if subprocess.run(cmd, shell=True).returncode == 0 and not missing(game, "needs"):
                    ok("Installed.")
                    return
                fail(f"Something is still missing. Install it and run {SETUP_CMD} again.")
    if needs:
        print(f"\n  Then run {SETUP_CMD} again.", flush=True)
        sys.exit(1)


# ---- how many jobs at once (when no -j is given) ----
# How much one job takes is the game's to say (setup.json: "gen_gb_per_job", "build_gb_per_job"). The system and the desktop
# keep SYSTEM_GB.
SYSTEM_GB = 4.0


def memory_gb():
    """(total, available) in GB, or (None, None) when unknown. RAC_SETUP_MEMORY_GB=<total> pretends (testing)."""
    fake = os.environ.get("RAC_SETUP_MEMORY_GB")
    if fake:
        return float(fake), float(fake)
    try:
        if WINDOWS:
            import ctypes

            class Status(ctypes.Structure):
                _fields_ = [("dwLength", ctypes.c_ulong), ("dwMemoryLoad", ctypes.c_ulong),
                            ("ullTotalPhys", ctypes.c_ulonglong), ("ullAvailPhys", ctypes.c_ulonglong),
                            ("ullTotalPageFile", ctypes.c_ulonglong), ("ullAvailPageFile", ctypes.c_ulonglong),
                            ("ullTotalVirtual", ctypes.c_ulonglong), ("ullAvailVirtual", ctypes.c_ulonglong),
                            ("ullAvailExtendedVirtual", ctypes.c_ulonglong)]
            s = Status()
            s.dwLength = ctypes.sizeof(Status)
            if ctypes.windll.kernel32.GlobalMemoryStatusEx(ctypes.byref(s)):
                return s.ullTotalPhys / 2**30, s.ullAvailPhys / 2**30
            return None, None
        if MACOS:
            total = int(subprocess.run(["sysctl", "-n", "hw.memsize"], capture_output=True, text=True).stdout) / 2**30
            return total, total  # (macOS keeps its free memory in caches: the total is the better guide)
        info = {}
        with open("/proc/meminfo") as f:
            for line in f:
                k, v = line.split(":", 1)
                info[k] = int(v.split()[0]) / 2**20
        return info["MemTotal"], info.get("MemAvailable", info["MemTotal"])
    except Exception:
        return None, None


def auto_jobs(gb_per_job):
    """Jobs at once for work of gb_per_job each: the CPU's cores, and the memory left to the system (SYSTEM_GB of the
    total kept, and no more than what is free now); at least 1. 4 when the memory is unknown (the old default)."""
    cores = os.cpu_count() or 1
    total, available = memory_gb()
    if total is None:
        return max(1, min(cores, 4))
    budget = min(total - SYSTEM_GB, available - 1.0)
    return max(1, min(cores, int(budget // gb_per_job)))
