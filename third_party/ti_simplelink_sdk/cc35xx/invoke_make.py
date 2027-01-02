#!/usr/bin/env python3
"""Invoke the Simplelink Wi-Fi Toolbox makefile for CC35XX post-build steps and image signing."""

import subprocess
import sys
import os

# Arguments from GN
makefile_path = sys.argv[1]  # Path to the makefile in toolbox for running post-build steps
sdk_dir = sys.argv[2]
sysconfig_artifact = sys.argv[3]
build_dir = sys.argv[4]  # Path to create toolbox/ folder which contains artifacts for programming application
build_artifact = sys.argv[5]
toolbox_dir = sys.argv[6]
matter_software_ver = sys.argv[7]  # Hex uint32 (e.g., "0x01000001")

# Convert BUILD_DIR to absolute path for portability
# This ensures tool_settings.json contains absolute paths
build_dir = os.path.abspath(build_dir)

# Build make args
cmd = [
    "make",
    "-f", makefile_path,
    f"SDK_DIR={sdk_dir}",
    f"SYSCONFIG_ARTIFACT={sysconfig_artifact}",
    f"BUILD_DIR={build_dir}",
    f"BUILD_ARTIFACT={build_artifact}",
    f"TOOLBOX_DIR={toolbox_dir}",
]

# Convert hex version to MAJOR.MINOR.PATCH.BUILD format if provided
# Decode it to MAJOR.MINOR.PATCH.BUILD (BUILD is hardcoded to 0)
if matter_software_ver and matter_software_ver != "":
    try:
        ver = int(matter_software_ver, 16)
        major = (ver >> 24) & 0xFF
        minor = (ver >> 16) & 0xFF
        patch = ver & 0xFFFF
        build = int(0)
        toolbox_version = f"{major}.{minor}.{patch}.{build}"
        cmd.append(f"primary_vendor_image_version={toolbox_version}")
    except ValueError:
        pass  # Use version in sysconfig generated file if conversion fails

cmd.append("all")

# Invoke the make command constructed above to do post-build steps
result = subprocess.run(cmd, check=False)
sys.exit(result.returncode)