cmake_minimum_required(VERSION 3.16)
# Settings that the apps in tests/ do not share are in main/
set(SDKCONFIG_DEFAULTS
    "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/main/sdkconfig.defaults")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)

# The robot and pc/server.py recognize each other by this key. It stays on this PC.
set(link_key "${CMAKE_CURRENT_LIST_DIR}/main/link.key")
if(NOT EXISTS "${link_key}")
    idf_build_get_property(python PYTHON)
    execute_process(
        COMMAND ${python} -c
            "import secrets, sys; open(sys.argv[1], 'xb').write(secrets.token_bytes(32))"
            "${link_key}"
        COMMAND_ERROR_IS_FATAL ANY)
endif()

project(turnip)
