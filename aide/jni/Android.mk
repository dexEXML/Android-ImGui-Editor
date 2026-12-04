# AIDE / ndk-build 用的构建脚本
# 和工程根的 build.sh、termux/build-termux.sh 编的是同一套源码，只是换了构建系统
LOCAL_PATH := $(call my-dir)

include $(CLEAR_VARS)

LOCAL_MODULE    := imgui_editor
LOCAL_MODULE_FILENAME := libimgui_editor

LOCAL_SRC_FILES := \
    src/main.cpp \
    src/diag.cpp \
    src/editor.cpp \
    src/editor_ui.cpp \
    src/codegen.cpp \
    src/stb_impl.cpp \
    src/i18n.cpp \
    imgui/imgui.cpp \
    imgui/imgui_draw.cpp \
    imgui/imgui_tables.cpp \
    imgui/imgui_widgets.cpp \
    imgui/backends/imgui_impl_android.cpp \
    imgui/backends/imgui_impl_opengl3.cpp \
    glue/android_native_app_glue.c

LOCAL_C_INCLUDES := \
    $(LOCAL_PATH)/src \
    $(LOCAL_PATH)/imgui \
    $(LOCAL_PATH)/imgui/backends \
    $(LOCAL_PATH)/glue

# IMGUI_IMPL_OPENGL_ES3：走 GLES3 后端（手机上必须有这个宏）
LOCAL_CPPFLAGS := -std=c++17 -DNDEBUG -fexceptions -frtti -DIMGUI_IMPL_OPENGL_ES3 -O2

LOCAL_LDLIBS := -landroid -lEGL -lGLESv3 -llog

# NativeActivity 的入口是 ANativeActivity_onCreate，必须强制导出，否则
# 链接器会因为「没人引用」把它丢掉，装上去就闪退
# -Wl,-z,max-page-size=16384：ELF 段按 16KB 对齐。Android 15/16 的 16KB 页设备
# 只认 0x4000 对齐的 so，4KB 对齐的会 dlopen 失败、启动即闪退
LOCAL_LDFLAGS := -u ANativeActivity_onCreate -Wl,-z,max-page-size=16384

include $(BUILD_SHARED_LIBRARY)
