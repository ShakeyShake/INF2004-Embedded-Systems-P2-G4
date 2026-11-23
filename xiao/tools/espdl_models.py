# PlatformIO post-script: builds the esp-dl model blobs.
#
# esp-dl model components (pedestrian_detect) embed their packed model
# with esp-dl's own target_add_aligned_binary_data(). PlatformIO only
# generates the assembler file for IDF's target_add_binary_data(), so
# without this script the build stops with
#   Source `pedestrian_detect.espdl.S' not found
# CMake has already written the right rules (pack the model, then turn it
# into a 16-byte aligned .S) into build.ninja; this runs just those rules.
# Ninja skips them when the outputs are up to date.
import os
import subprocess

Import("env")  # noqa: F821  (provided by PlatformIO)

MODEL_SOURCES = ["pedestrian_detect.espdl.S", "human_face_detect.espdl.S", "human_face_feat.espdl.S"]

build_dir = env.subst("$BUILD_DIR")  # noqa: F821
ninja_dir = env.PioPlatform().get_package_dir("tool-ninja")  # noqa: F821
ninja = os.path.join(ninja_dir, "ninja")

if os.path.isfile(os.path.join(build_dir, "build.ninja")):
    print("esp-dl: packing models " + ", ".join(MODEL_SOURCES))
    subprocess.check_call([ninja, "-C", build_dir] + MODEL_SOURCES)
