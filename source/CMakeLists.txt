cmake_minimum_required(VERSION 3.20)
project(modmee CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(VISE_SDK "" CACHE PATH "VISE SDK include dir")

# The VISE plugin: a small loader that runs the core from a copy and reloads it when it changes.
add_library(modmee MODULE src/loader.cpp)
set_target_properties(modmee PROPERTIES PREFIX "" SUFFIX ".asi")

# The mod itself: the editor (LOOK_ONLY leaves out parts that are not in this package).
add_library(modmee_core MODULE src/plugin.cpp)
set_target_properties(modmee_core PROPERTIES PREFIX "" SUFFIX ".dll")
target_compile_definitions(modmee_core PRIVATE LOOK_ONLY MODMEE_LOCAL_BUILD=lookdirect12)

foreach(t modmee modmee_core)
  target_include_directories(${t} PRIVATE ${VISE_SDK} src)
  target_compile_options(${t} PRIVATE /W3 /EHa /utf-8 /bigobj)
  target_compile_definitions(${t} PRIVATE _CRT_SECURE_NO_WARNINGS)
  set_property(TARGET ${t} PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded")
endforeach()
