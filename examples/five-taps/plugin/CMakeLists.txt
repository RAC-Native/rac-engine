cmake_minimum_required(VERSION 3.16)
project(five_taps C)
include(${RAC1_SDK}/rac1_mod.cmake)
rac1_mod_plugin(five_taps five_taps.c)
