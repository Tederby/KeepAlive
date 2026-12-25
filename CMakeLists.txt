cmake_minimum_required(VERSION 3.20)
project(KeepAlive VERSION 0.3.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

# OS-agnostic core library (zero <windows.h> includes allowed)
add_library(keepalive_core STATIC
    src/core/config.cpp
    src/core/state_machine.cpp
    src/core/workload.cpp
)

target_include_directories(keepalive_core PUBLIC
    ${CMAKE_CURRENT_SOURCE_DIR}/src
)

if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(keepalive_core PRIVATE -Wall -Wextra -Wpedantic)
    # Prevent AVX/AVX2/FMA auto-vectorization in the scalar integer keepalive loop on x86/x86_64
    if (CMAKE_SYSTEM_PROCESSOR MATCHES "x86_64|AMD64|i[3-6]86|x86")
        set_source_files_properties(src/core/workload.cpp PROPERTIES
            COMPILE_OPTIONS "-mno-avx;-mno-avx2;-mno-fma"
        )
    endif()
endif()

# Core unit test runner
add_executable(keepalive_core_tests
    tests/test_core.cpp
)

target_link_libraries(keepalive_core_tests PRIVATE keepalive_core)

if (MINGW)
    target_link_options(keepalive_core_tests PRIVATE
        -static
        -static-libgcc
        -static-libstdc++
    )
endif()

# Windows GUI Tray & Minimalist Settings executable
if (WIN32)
    enable_language(RC)

    add_executable(keepalive WIN32
        src/main_win32.cpp
        src/platform/win32/worker_pool.cpp
        src/platform/win32/power_monitor.cpp
        src/platform/win32/process_monitor.cpp
        src/platform/win32/startup_shortcut.cpp
        src/platform/win32/system_info.cpp
        src/platform/win32/tray_icon.cpp
        src/platform/win32/main_window.cpp
        resources/app.rc
    )

    target_include_directories(keepalive PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    )

    target_compile_definitions(keepalive PRIVATE
        UNICODE
        _UNICODE
        WIN32_LEAN_AND_MEAN
        NOMINMAX
        WINVER=0x0A00
        _WIN32_WINNT=0x0A00
        KEEPALIVE_VERSION_STRING="${PROJECT_VERSION}"
    )

    target_link_libraries(keepalive PRIVATE
        keepalive_core
        user32
        gdi32
        shell32
        comctl32
        comdlg32
        dwmapi
        advapi32
        ole32
        uuid
    )

    if (MINGW)
        target_compile_options(keepalive PRIVATE -Wall -Wextra -Wpedantic)
        target_link_options(keepalive PRIVATE
            -municode
            -static
            -static-libgcc
            -static-libstdc++
            $<$<CONFIG:Release>:-s>
        )
    endif()
elseif (UNIX AND NOT APPLE)
    option(KEEPALIVE_LINUX_STATIC_STDLIB "Statically link libgcc and libstdc++ on Linux for portable releases" OFF)
    find_package(Threads REQUIRED)

    add_executable(keepalive
        src/main_linux.cpp
        src/platform/linux/daemon.cpp
        src/platform/linux/worker_pool.cpp
        src/platform/linux/power_monitor.cpp
        src/platform/linux/process_monitor.cpp
    )

    target_include_directories(keepalive PRIVATE
        ${CMAKE_CURRENT_SOURCE_DIR}/src
    )

    target_compile_definitions(keepalive PRIVATE
        KEEPALIVE_VERSION_STRING="${PROJECT_VERSION}"
    )

    target_link_libraries(keepalive PRIVATE
        keepalive_core
        Threads::Threads
    )

    if (CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
        target_compile_options(keepalive PRIVATE -Wall -Wextra -Wpedantic)
        target_link_options(keepalive PRIVATE
            $<$<CONFIG:Release>:-s>
        )
        if (KEEPALIVE_LINUX_STATIC_STDLIB)
            target_link_options(keepalive PRIVATE
                -static-libgcc
                -static-libstdc++
            )
            target_link_options(keepalive_core_tests PRIVATE
                -static-libgcc
                -static-libstdc++
            )
        endif()
    endif()
endif()
