cmake_minimum_required(VERSION 3.16.0)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
# See the matching check in src/web_server.c. Our own JSON is 4 levels deep.
idf_build_set_property(COMPILE_DEFINITIONS "CJSON_NESTING_LIMIT=10" APPEND)
project(Autowater)

spiffs_create_partition_image(storage data FLASH_IN_PROJECT)
