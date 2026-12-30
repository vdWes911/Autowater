"""Builds the web files (web/ -> data/) every time PlatformIO runs."""
Import("env")
import os
import subprocess
import sys

project_dir = env.get("PROJECT_DIR")


def run(command):
    subprocess.run(command, cwd=project_dir, shell=True, check=True)


# Runs as the script loads, so it is done before anything packs data/ into an image
try:
    if not os.path.exists(os.path.join(project_dir, "node_modules")):
        run("npm install")
    run("npm run minify")
except subprocess.CalledProcessError:
    print("Building the web files failed. Is Node.js installed? https://nodejs.org/")
    sys.exit(1)
