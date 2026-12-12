# PlatformIO extra script: compiles LVGL's hot drawing files with LV_FAST_IRAM,
# which include/lv_attr.h turns into IRAM_ATTR on LVGL's LV_ATTRIBUTE_FAST_MEM
# functions.
#
# Why: the core's instruction cache is 16 KB, and a full-screen redraw keeps
# missing it while running LVGL's pixel loops from flash. Running them from
# IRAM took the Home screen from 42.9 to 37.9 ms a frame.
#
# Why not all of LVGL's FAST_MEM code: that is 115 KB of IRAM, taken from the
# same internal RAM as the heap (free internal RAM fell from about 150 KB to
# 30 KB). Most of it blends into colour formats this display never renders to.
# The display renders RGB565_SWAPPED, so of the lv_draw_sw_blend_to_*.c files
# only that one gets IRAM; every other FAST_MEM function in LVGL does.
Import("env")

BLEND_TO = "/draw/sw/blend/lv_draw_sw_blend_to_"
KEEP_BLEND = ("lv_draw_sw_blend_to_rgb565_swapped.c",)


def fast_iram(env, node):
    path = node.srcnode().get_path().replace("\\", "/")
    if BLEND_TO in path and not path.endswith(KEEP_BLEND):
        return node
    # One node, not the list env.Object returns: torrent_fast's ESP-IDF build
    # passes it on to a middleware of its own that takes a single node.
    return env.Object(node, CCFLAGS=env["CCFLAGS"] + ["-DLV_FAST_IRAM"])[0]


env.AddBuildMiddleware(fast_iram, "*/lvgl/src/*.c")
