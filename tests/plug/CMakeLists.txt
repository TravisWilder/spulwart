# The real plug.cpp on the PC (IDF target "linux") against mock Shellys (fake_shelly.py).
cmake_minimum_required(VERSION 3.22)
set(EXTRA_COMPONENT_DIRS ../../firmware/components/core ../../firmware/managed_components/bblanchon__arduinojson)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(plug_test)
