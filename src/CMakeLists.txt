# torrent_fast (framework = arduino, espidf): the sources under src/, as
# platformio.ini's build_src_filter picks them for the AMOLED 1.8 (which
# doesn't apply here). The libraries still come from lib_deps.
file(GLOB_RECURSE app_sources
     "${CMAKE_CURRENT_LIST_DIR}/*.c" "${CMAKE_CURRENT_LIST_DIR}/*.cpp")
list(FILTER app_sources EXCLUDE REGEX "/hal/[^/]*_lcd349\\.cpp$")
# The web page: board_build.embed_txtfiles names it too, for the plain builds.
idf_component_register(SRCS ${app_sources} INCLUDE_DIRS "." "../include"
                       EMBED_TXTFILES "../web/index.html")
