cmake_minimum_required(VERSION 3.20)

project(MicroView VERSION 0.1.0 LANGUAGES C)

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)

# En Windows, CRT estático para que el .exe no dependa del redistribuible de VC++.
if(MSVC)
    set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
endif()

option(MICROVIEW_SYSTEM_SDL3 "Usar SDL3 del sistema si está disponible" ON)
option(MICROVIEW_STATIC "Enlazar SDL3 estáticamente" ON)

if(MICROVIEW_SYSTEM_SDL3)
    find_package(SDL3 3.2 CONFIG QUIET)
endif()

if(NOT SDL3_FOUND)
    include(FetchContent)
    set(SDL_SHARED OFF CACHE BOOL "" FORCE)
    set(SDL_STATIC ON CACHE BOOL "" FORCE)
    set(SDL_TEST_LIBRARY OFF CACHE BOOL "" FORCE)
    set(SDL_TESTS OFF CACHE BOOL "" FORCE)
    set(SDL_EXAMPLES OFF CACHE BOOL "" FORCE)
    set(SDL_INSTALL OFF CACHE BOOL "" FORCE)
    FetchContent_Declare(
        SDL3
        GIT_REPOSITORY https://github.com/libsdl-org/SDL.git
        GIT_TAG release-3.4.22
        GIT_SHALLOW TRUE
    )
    FetchContent_MakeAvailable(SDL3)
endif()

if(WIN32)
    add_executable(microview WIN32 src/main.c)
else()
    add_executable(microview src/main.c)
endif()

target_link_libraries(microview PRIVATE SDL3::SDL3)

if(MSVC)
    target_compile_options(microview PRIVATE /W4)
    set_property(TARGET microview PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
else()
    target_compile_options(microview PRIVATE -Wall -Wextra -Wpedantic)
endif()

if(APPLE)
    set_target_properties(microview PROPERTIES MACOSX_BUNDLE FALSE)
endif()

include(GNUInstallDirs)
install(TARGETS microview RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES packaging/MicroView.desktop
        DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES packaging/microview.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
