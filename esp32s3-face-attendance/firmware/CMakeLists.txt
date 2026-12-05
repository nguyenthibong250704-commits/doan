# ESP32-S3 face attendance: ESP-DL (face detect + MobileFaceNet) + own matching
cmake_minimum_required(VERSION 3.5)

add_compile_options(-fdiagnostics-color=always)
include($ENV{IDF_PATH}/tools/cmake/project.cmake)
project(face_attendance)
