cmake_minimum_required(VERSION 3.24)
project(TouchWriteLite VERSION 1.0.1 LANGUAGES CXX RC)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

if(NOT WINSDK_CPPWINRT)
    file(GLOB SDK_ROOTS "C:/Program Files (x86)/Windows Kits/10/Include/*")
    list(SORT SDK_ROOTS)
    list(GET SDK_ROOTS -1 SDK_ROOT)
    set(WINSDK_CPPWINRT "${SDK_ROOT}/cppwinrt")
endif()

set(TOUCHWRITE_SOURCES
    src/main.cpp
    src/app.cpp
    src/overlay.cpp
    src/recognizer.cpp
    src/touchpad.cpp
    src/input_lock.cpp
    src/touchpad_gesture_guard.cpp
    src/settings.cpp
    src/settings_dialog.cpp
    res/app.rc
)

function(configure_touchwrite_target target output_name)
    target_include_directories(${target} PRIVATE
        src
        res
        "${WINSDK_CPPWINRT}"
    )
    target_compile_definitions(${target} PRIVATE
        UNICODE
        _UNICODE
        _WIN32_WINNT=0x0A00
    )
    target_compile_options(${target} PRIVATE
        /utf-8
        /W4
        /permissive-
        /EHsc
        /Zc:__cplusplus
    )
    target_link_libraries(${target} PRIVATE
        user32
        shell32
        gdi32
        gdiplus
        advapi32
        comctl32
        hid
        dwmapi
        uxtheme
        psapi
        ole32
        oleaut32
        runtimeobject
        windowsapp
        shcore
    )
    set_target_properties(${target} PROPERTIES
        OUTPUT_NAME "${output_name}"
        VS_DEBUGGER_WORKING_DIRECTORY "${CMAKE_SOURCE_DIR}"
    )
    set_property(TARGET ${target} PROPERTY
        MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>"
    )
    target_link_options(${target} PRIVATE /MANIFEST:NO)
endfunction()

add_executable(TouchWriteLite WIN32 ${TOUCHWRITE_SOURCES})
configure_touchwrite_target(TouchWriteLite TouchWriteLite)

add_executable(TouchWriteLiteTest WIN32 ${TOUCHWRITE_SOURCES})
configure_touchwrite_target(TouchWriteLiteTest TouchWriteLiteTest)
target_compile_definitions(TouchWriteLiteTest PRIVATE TOUCHWRITE_TEST_HOOKS)

add_executable(TouchWriteLiteSetup WIN32 EXCLUDE_FROM_ALL
    installer/setup.cpp
    installer/setup.rc
)
configure_touchwrite_target(TouchWriteLiteSetup TouchWriteLiteSetup)
target_include_directories(TouchWriteLiteSetup PRIVATE installer)
set_target_properties(TouchWriteLiteSetup PROPERTIES OUTPUT_NAME "TouchWriteLiteSetup")
