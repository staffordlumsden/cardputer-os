"""
PlatformIO post-script to export named build artifacts with SHA-256 checksums
into dist/<env_name>/ without mutating source control.
"""
Import("env")
import hashlib
import os
import shutil

def export_firmware(source, target, env):
    pioenv = env["PIOENV"]
    build_dir = env.subst("$BUILD_DIR")
    project_dir = env.subst("$PROJECT_DIR")
    out_dir = os.path.join(project_dir, "dist", pioenv)
    os.makedirs(out_dir, exist_ok=True)

    artifacts = ["firmware.bin", "partitions.bin", "bootloader.bin"]
    for name in artifacts:
        src_path = os.path.join(build_dir, name)
        if os.path.isfile(src_path):
            dst_name = f"{pioenv}-{name}" if name == "firmware.bin" else name
            dst_path = os.path.join(out_dir, dst_name)
            shutil.copy2(src_path, dst_path)
            with open(dst_path, "rb") as f:
                digest = hashlib.sha256(f.read()).hexdigest()
            with open(dst_path + ".sha256", "w", encoding="utf-8") as sf:
                sf.write(f"{digest}  {dst_name}\n")

env.AddPostAction("$BUILD_DIR/${PROGNAME}.bin", export_firmware)
