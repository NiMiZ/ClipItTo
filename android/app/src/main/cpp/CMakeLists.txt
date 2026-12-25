cmake_minimum_required(VERSION 3.22)
project(clipitto_link C CXX)
set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(repo ${CMAKE_CURRENT_SOURCE_DIR}/../../../../..)
include(${repo}/cmake/Monocypher.cmake)

add_library(clipitto_link SHARED jni.cpp ${repo}/src/phonelink/PhoneLink.cpp)
target_include_directories(clipitto_link PRIVATE ${repo}/src/phonelink)
target_link_libraries(clipitto_link PRIVATE clipitto_monocypher)
target_compile_options(clipitto_link PRIVATE -Wall -Wextra -fvisibility=hidden)
target_link_options(clipitto_link PRIVATE -Wl,-z,max-page-size=16384)
