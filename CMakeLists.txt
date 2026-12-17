cmake_minimum_required(VERSION 3.20)

# Needed so MSVC_RUNTIME_LIBRARY is honoured (static CRT).
if (POLICY CMP0091)
    cmake_policy(SET CMP0091 NEW)
endif()

project(BTAR VERSION 1.1.1 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if (NOT WIN32)
    message(FATAL_ERROR "This project only builds on Windows (uses WinRT + Win32 APIs).")
endif()

# One standalone EXE. No installer, no runtime DLLs beyond what Windows ships.
add_executable(BTAR WIN32
    src/main.cpp
    src/MainWindow.cpp
    src/MixerHud.cpp
    src/CornerToast.cpp
    src/Fonts.cpp
    src/DeviceManager.cpp
    src/AudioConnection.cpp
    src/TrayIcon.cpp
    resources/app.rc
)

target_include_directories(BTAR PRIVATE src)

target_link_libraries(BTAR PRIVATE
    windowsapp.lib   # WinRT projection (Bluetooth audio, DeviceWatcher, SMTC)
    runtimeobject.lib
    shell32.lib      # tray icon
    user32.lib
    gdi32.lib
    gdiplus.lib      # custom window painting
    dwmapi.lib       # dark title bar / rounded corners
    ole32.lib        # COM (Core Audio volume control)
    mmdevapi.lib     # Core Audio endpoint volume/meter
    advapi32.lib     # RegGetValueW (system theme detection)
)

if (MSVC)
    target_compile_options(BTAR PRIVATE /EHsc /W4 /utf-8 /permissive-)
    target_compile_definitions(BTAR PRIVATE
        UNICODE
        _UNICODE
        NOMINMAX
        WIN32_LEAN_AND_MEAN
        _WIN32_WINNT=0x0A00
    )
    # Static CRT so the EXE runs standalone with no VC++ runtime install.
    set_property(TARGET BTAR PROPERTY MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")
    # Manifest is embedded via resources/app.rc; disable the linker's auto-manifest to avoid CVT1100 duplicate.
    target_link_options(BTAR PRIVATE /MANIFEST:NO)
    set_property(DIRECTORY PROPERTY VS_STARTUP_PROJECT BTAR)
endif()
