cmake_minimum_required(VERSION 3.22.1)
project(heading_reader)

add_library(
        heading-reader
        SHARED
        heading_reader.cpp
)

find_library(log-lib log)

target_link_libraries(
        heading-reader
        ${log-lib}
)
