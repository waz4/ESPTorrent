# PlatformIO runs this before it builds the library: the first time, it fetches
# MicroLink (github.com/CamM2325/microlink, MIT + BSD-3-Clause for its bundled
# wireguard-lwip) at the pinned commit into upstream/, so a plain `pio run`
# works from a fresh clone. To move to another release, change COMMIT and
# delete upstream/.
import os, shutil, subprocess
Import("env")

REPO = "https://github.com/CamM2325/microlink.git"
COMMIT = "b454b160c47c33d2c59f0230964bfbda0a409945"  # v2.3.0

try:
    Import("pio_lib_builder")
    here = pio_lib_builder.path
except Exception:
    here = os.path.dirname(os.path.abspath(env.subst("$PROJECT_DIR/lib/microlink/fetch.py")))

up = os.path.join(here, "upstream")
stamp = os.path.join(up, ".commit")
have = open(stamp).read().strip() if os.path.isfile(stamp) else ""
if have != COMMIT:
    print("microlink: fetching %s (once)" % COMMIT[:12])
    shutil.rmtree(up, ignore_errors=True)
    tmp = up + ".tmp"
    shutil.rmtree(tmp, ignore_errors=True)
    subprocess.check_call(["git", "init", "-q", tmp])
    subprocess.check_call(["git", "-C", tmp, "fetch", "-q", "--depth", "1", REPO, COMMIT])
    subprocess.check_call(["git", "-C", tmp, "checkout", "-q", "FETCH_HEAD"])
    shutil.rmtree(os.path.join(tmp, ".git"))
    os.rename(tmp, up)
    with open(stamp, "w") as f:
        f.write(COMMIT + "\n")

# Include paths into the fetched tree, given here as absolute paths: in
# library.json they would be resolved before upstream/ exists on a fresh clone.
env.Append(CPPPATH=[os.path.join(up, d) for d in (
    "components/microlink/src",
    "components/microlink/components/wireguard_lwip/src",
    "components/microlink/components/wireguard_lwip/src/crypto/refc",
)])
