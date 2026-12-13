# Only for torrent_fast (framework = arduino, espidf), which compiles ESP-IDF
# with idf/sdkconfig.fast's network settings. The plain environments
# (framework = arduino) do not read this file.
cmake_minimum_required(VERSION 3.16.0)
set(SDKCONFIG_DEFAULTS
    "${CMAKE_CURRENT_LIST_DIR}/idf/sdkconfig.arduino"
    "${CMAKE_CURRENT_LIST_DIR}/idf/sdkconfig.fast")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(esptorrent)

# esp-modbus (which Arduino requires; ESPTorrent does not use it) adds -Werror of
# its own, and this toolchain warns in it.
idf_component_get_property(modbus_lib espressif__esp-modbus COMPONENT_LIB)
target_compile_options(${modbus_lib} PRIVATE -Wno-error=stringop-truncation)
