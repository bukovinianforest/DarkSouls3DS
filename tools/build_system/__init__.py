"""DarkSouls3DS cross-platform build orchestrator (Windows 10/11 x64 and Linux x86-64).

One pipeline for build.sh, build.ps1 and build.bat: dependency checks, devkitPro discovery, the
converter's Python 3.13 environment, asset conversion from a local Dark Souls Remastered install,
the production runtime, CIA/3DSX packaging, validation and a manifest. Standard library only.
"""

BUILD_SYSTEM_VERSION = "1.0.0"
