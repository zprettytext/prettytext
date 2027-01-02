cmake_minimum_required(VERSION 3.20)
project(PictureCut LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_executable(screenshot WIN32
    src/main.cpp
    resource.rc
)

# Static CRT — no VCRUNTIME/MSVCP DLL dependency
set_property(TARGET screenshot PROPERTY
    MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

target_compile_options(screenshot PRIVATE
    /W4
    /WX-
    /utf-8
    /permissive-
    $<$<CONFIG:Release>:/O2 /GL>
)

target_link_options(screenshot PRIVATE
    /SUBSYSTEM:WINDOWS
    /MANIFEST:NO
    $<$<CONFIG:Release>:/LTCG /OPT:REF /OPT:ICF>
)

target_link_libraries(screenshot PRIVATE
    d2d1
    dwrite
    windowscodecs
    shcore
    user32
    gdi32
    ole32
    winhttp
    crypt32
)
