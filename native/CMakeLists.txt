cmake_minimum_required(VERSION 3.16)
project(sicily4_dxgi LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

add_library(dxgi SHARED
    src/dllmain.cpp
    src/log.cpp
    src/pattern.cpp
    src/dxgi_proxy.cpp
    src/udp_bridge.cpp
    src/remote_player.cpp
    src/engine.cpp
    dxgi.def
)

target_include_directories(dxgi PRIVATE src)
target_compile_definitions(dxgi PRIVATE
    WIN32_LEAN_AND_MEAN
    NOMINMAX
    _CRT_SECURE_NO_WARNINGS
)

set_target_properties(dxgi PROPERTIES
    PREFIX ""
    OUTPUT_NAME "dxgi"
    SUFFIX ".dll"
)

if(MSVC)
    target_compile_options(dxgi PRIVATE /O2 /W3 /MT /Gy)
    target_link_options(dxgi PRIVATE /OPT:REF /OPT:ICF)
else()
    target_compile_options(dxgi PRIVATE -O2 -Wall -Wextra -fno-exceptions -fno-rtti)
    target_link_options(dxgi PRIVATE
        -static
        -static-libgcc
        -static-libstdc++
        -Wl,--enable-stdcall-fixup
        -s
    )
endif()

target_link_libraries(dxgi PRIVATE ws2_32 kernel32 user32)
