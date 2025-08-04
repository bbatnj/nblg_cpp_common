cmake_minimum_required(VERSION 3.10)
project(EngineDemo)

get_filename_component(ROOT_DIR ${CMAKE_SOURCE_DIR} DIRECTORY)

set(EXTERNAL_ROOT /mnt/sda/NAS/Release/external)
set(boost ${EXTERNAL_ROOT}/legacy/boost_1_64_0)
set(spdlog_internal ${ROOT_DIR}/include)
set(arrow ${ROOT_DIR}/include/arrow)

# Collect all source files
file(GLOB MYLIB_SOURCES "*.cpp")

add_library(nblg SHARED ${MYLIB_SOURCES})

target_compile_options(nblg PRIVATE -msse4 -Wreturn-type)

target_include_directories(nblg PRIVATE
  ${boost}
  ${arrow}/include
  ${spdlog_internal}
  ${CMAKE_SOURCE_DIR}
  ${ROOT_DIR}
)
