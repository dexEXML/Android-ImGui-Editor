# 编出来的 so 放在 APK 的 lib/arm64-v8a/ 下
APP_ABI := arm64-v8a
APP_PLATFORM := android-26

APP_STL := c++_static

# 不写 APP_STL，用 NDK 默认：新 NDK 是 c++_static，老 NDK 是 gnustl_static，
# 两种都能编这套代码。若你的 NDK 报 STL 找不到，再手动加 APP_STL := c++_static
