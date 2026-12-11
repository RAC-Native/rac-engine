cmake_minimum_required(VERSION 3.16)
project(sdk_probe C)
include(${RAC1_SDK}/rac1_mod.cmake)
rac1_mod_plugin(sdk_probe sdk_probe.c)
