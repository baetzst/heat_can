# PlatformIO pre-script: injects the firmware version (from version.txt) and the
# git commit as macros and names the binary logamatic_mqtt_<version>.bin
import os
import subprocess

Import("env")

project_dir = env["PROJECT_DIR"]
with open(os.path.join(project_dir, "version.txt")) as fp:
    version = fp.readline().strip()

git = ""
try:
    git = subprocess.check_output(
        ["git", "rev-parse", "--short", "HEAD"],
        cwd=project_dir, stderr=subprocess.DEVNULL).decode().strip()
except Exception:
    pass

env.Append(CPPDEFINES=[
    ("FW_VERSION", env.StringifyMacro(version)),
    ("FW_GIT", env.StringifyMacro(git)),
])
env.Replace(PROGNAME="logamatic_mqtt_%s" % version.replace(".", "_"))
