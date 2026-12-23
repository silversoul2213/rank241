import os
import platform
import shlex
import shutil
import subprocess
import sys
from pathlib import Path


def version(command):
    try:
        result = subprocess.run([*command, "--version"], capture_output=True, text=True, check=True)
        return (result.stdout or result.stderr).splitlines()[0]
    except (FileNotFoundError, subprocess.CalledProcessError):
        return None


compiler = version(shlex.split(os.getenv("CXX", "c++")))
cmake = version([str(Path(".venv/bin/cmake").resolve())]) or version(["cmake"])
print(f"Platform {platform.platform()}")
print(f"Python {platform.python_version()} ({sys.executable})")
print(f"C++ {compiler or 'missing'}")
print(f"CMake {cmake or 'available through make setup-core'}")
print(f"Node {version(['node']) or 'missing (needed for the web workflow)'}")
print(f"Free disk {shutil.disk_usage('.').free / 2**30:.1f} GiB")
if sys.version_info[:2] != (3, 12) or compiler is None:
    sys.exit("Core setup requires CPython 3.12 and a C++20 compiler.")
