cmake_minimum_required(VERSION 3.22.1)
project("ryanmorph_engine")

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(ryanmorph_engine SHARED
    native-lib.cpp
)

target_compile_options(ryanmorph_engine PRIVATE
    -O3
    -flto
    -DNDEBUG
    -fomit-frame-pointer
    -ffunction-sections
    -fdata-sections
)

find_library(log-lib log)

target_link_libraries(ryanmorph_engine
    ${log-lib}
)
