"""Writes lib/aria2/library.json: the BitTorrent-only libaria2 source list
from upstream's src/Makefile.am, plus the port/ shims. Rerun after changing
the conditionals below or the pinned aria2 revision."""
import json, os, subprocess, sys

here = os.path.dirname(os.path.abspath(__file__))
lib = os.path.join(here, "..", "lib", "aria2")
on = ",".join([
    "ENABLE_BITTORRENT", "USE_INTERNAL_BIGNUM", "USE_INTERNAL_ARC4", "USE_INTERNAL_MD",
    "ENABLE_LIBARIA2", "HAVE_ASCTIME_R", "HAVE_BASENAME", "HAVE_GETADDRINFO",
    "HAVE_GAI_STRERROR", "HAVE_GETTIMEOFDAY", "HAVE_LOCALTIME_R",
    "HAVE_DAEMON",  # daemon() comes from port/ as a stub instead of daemon.cc
])
out = subprocess.check_output([sys.executable, "-I", os.path.join(here, "aria2_srcs.py"),
                               os.path.join(lib, "upstream", "src", "Makefile.am"), on], text=True)
skip = {"main.cc"}  # aria2c's own main()
srcs = [s for s in out.split() if s not in skip]
manifest = {
    "name": "aria2",
    "version": "1.37.0",
    "description": "aria2 (GPL-2.0-or-later), BitTorrent-only libaria2 build for ESP32-S3",
    "license": "GPL-2.0-or-later",
    "build": {
        "srcDir": ".",
        "includeDir": "upstream/src/includes",
        "srcFilter": ["-<*>", "+<port/*.cc>", "+<port/*.c>"] + ["+<upstream/src/%s>" % s for s in srcs],
        "flags": [
            "-DHAVE_CONFIG_H",
            "-include esp_port.h",
            "-Iport", "-Iupstream/src", "-Iupstream/src/includes", "-Iupstream/lib",
            "-Wno-unused-variable", "-Wno-unused-but-set-variable", "-Wno-deprecated-declarations",
        ],
        "libArchive": True,
    },
}
with open(os.path.join(lib, "library.json"), "w") as f:
    json.dump(manifest, f, indent=2)
    f.write("\n")
print("library.json: %d aria2 sources" % len(srcs))
