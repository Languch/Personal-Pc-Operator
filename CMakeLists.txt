cmake_minimum_required(VERSION 3.15)
project(AimInternal C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

include_directories(include)

# GLOB_RECURSE use kora holo jate src er vitore shob folder & file dhore
file(GLOB_RECURSE SOURCES "src/*.cpp" "src/*.c")

# WIN32 flag bad deya holo, karon tor main() function use kora hoy
add_executable(AimInternal ${SOURCES})

target_link_libraries(AimInternal PRIVATE 
    bcrypt crypt32 advapi32 user32 gdi32 winhttp shell32 mpr netapi32
    mfplat mf mfreadwrite mfuuid mfcore # Webcam er jonno
)

if(MSVC)
    target_compile_options(AimInternal PRIVATE /Gy /Gw /Oi /MT)
    target_link_options(AimInternal PRIVATE /Brepro /EMITPOGOPHASEINFO /DEBUG:NONE)
endif()