# The real labels.cpp on the PC (IDF target "linux") against a mock Home Assistant (fake_ha.py).
cmake_minimum_required(VERSION 3.22)
set(EXTRA_COMPONENT_DIRS ../../firmware/components/core ../../firmware/managed_components/bblanchon__arduinojson)
set(COMPONENTS main)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(labels_test)
