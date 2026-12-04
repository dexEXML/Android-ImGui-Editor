cmake_minimum_required(VERSION 3.10)
project(imgui_editor C CXX)

# 这个 CMakeLists 只是给「以后想接 Gradle / Android Studio」时用的。
# 现在的 build.sh / build.bat 直接调 NDK clang，不需要 CMake 也不需要 SDK。

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

add_library(imgui_editor SHARED
        src/main.cpp
        src/diag.cpp
        src/editor.cpp
        src/editor_ui.cpp
        src/codegen.cpp
        src/stb_impl.cpp
        src/i18n.cpp
        third_party/imgui/imgui.cpp
        third_party/imgui/imgui_draw.cpp
        third_party/imgui/imgui_tables.cpp
        third_party/imgui/imgui_widgets.cpp
        third_party/imgui/backends/imgui_impl_android.cpp
        third_party/imgui/backends/imgui_impl_opengl3.cpp
        ${ANDROID_NDK}/sources/android/native_app_glue/android_native_app_glue.c
)

target_compile_definitions(imgui_editor PRIVATE IMGUI_IMPL_OPENGL_ES3 NDEBUG)

target_include_directories(imgui_editor PRIVATE
        src
        third_party/imgui
        third_party/imgui/backends
        ${ANDROID_NDK}/sources/android/native_app_glue
)

set(CMAKE_SHARED_LINKER_FLAGS "${CMAKE_SHARED_LINKER_FLAGS} -u ANativeActivity_onCreate -static-libstdc++")

target_link_libraries(imgui_editor PRIVATE android EGL GLESv3 log)

# Android 15 起要求 16KB 页对齐的 so，r27 默认还是 4KB，显式打开
target_link_options(imgui_editor PRIVATE "-Wl,-z,max-page-size=16384")
