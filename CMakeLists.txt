cmake_minimum_required(VERSION 3.16)
# Settings that the apps in tests/ do not share are in main/
set(SDKCONFIG_DEFAULTS
    "${CMAKE_CURRENT_LIST_DIR}/sdkconfig.defaults;${CMAKE_CURRENT_LIST_DIR}/main/sdkconfig.defaults")
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(turnip)
