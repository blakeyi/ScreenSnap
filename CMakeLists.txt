cmake_minimum_required(VERSION 3.16)
project(ScreenSnap LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

file(GLOB_RECURSE APP_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/src/*.cpp")
add_executable(ScreenSnap WIN32 ${APP_SOURCES} res/resources.rc)

target_include_directories(ScreenSnap PRIVATE "${CMAKE_CURRENT_SOURCE_DIR}" "${CMAKE_CURRENT_SOURCE_DIR}/src")
target_compile_definitions(ScreenSnap PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0A00 NTDDI_VERSION=0x0A000000)
if(MSVC)
    target_compile_options(ScreenSnap PRIVATE "$<$<COMPILE_LANGUAGE:CXX>:/utf-8;/W3>")
    target_link_options(ScreenSnap PRIVATE /MANIFEST:NO)
else()
    target_link_options(ScreenSnap PRIVATE -municode -static -static-libgcc -static-libstdc++)
endif()

target_link_libraries(ScreenSnap PRIVATE
    gdiplus dwmapi comctl32 shell32 ole32 oleaut32 comdlg32 advapi32 uuid msimg32 shlwapi gdi32 user32
    windowscodecs mfuuid d3d11 dxgi wtsapi32)
