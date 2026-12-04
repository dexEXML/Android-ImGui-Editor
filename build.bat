@echo off
rem ============================================================
rem  ImGui 原生编辑器 · 一键构建 APK（Windows，只需 NDK + JDK，不需要 Android SDK）
rem
rem  用法：
rem    build.bat                       自动找 NDK，编 arm64-v8a
rem    build.bat D:\android-ndk-r27c   指定 NDK 目录
rem    set ABI=armeabi-v7a & build.bat 编 32 位
rem ============================================================
setlocal enabledelayedexpansion
chcp 65001 >nul
set ROOT=%~dp0
cd /d "%ROOT%"

set API=26
set LIBNAME=imgui_editor
if "%ABI%"=="" set ABI=arm64-v8a

rem ---------- 1. 找 NDK ----------
set NDK=%~1
if "%NDK%"=="" set NDK=%ANDROID_NDK_HOME%
if "%NDK%"=="" set NDK=%ANDROID_NDK_ROOT%
if "%NDK%"=="" (
    for /d %%D in ("%LOCALAPPDATA%\Android\Sdk\ndk\*") do set NDK=%%D
)
if "%NDK%"=="" (
    for /d %%D in ("%USERPROFILE%\android-ndk-r*") do set NDK=%%D
)
if "%NDK%"=="" (
    echo [error] 没找到 NDK，请执行： build.bat 你的NDK路径
    exit /b 1
)
echo [build] NDK: %NDK%

set CLANG_DIR=%NDK%\toolchains\llvm\prebuilt\windows-x86_64\bin
if not exist "%CLANG_DIR%" (
    echo [error] NDK 里没有 windows-x86_64 工具链
    exit /b 1
)

where java >nul 2>nul
if errorlevel 1 (
    echo [error] 需要 JDK 来签名，请先装 JDK 8 或以上并配好 PATH
    exit /b 1
)

rem ---------- 2. 工具（首次自动下载）----------
if not exist tools mkdir tools

if not exist tools\aapt2.exe (
    echo [build] 下载 aapt2 ...
    powershell -NoProfile -ExecutionPolicy Bypass -Command ^
      "Invoke-WebRequest -Uri 'https://dl.google.com/android/maven2/com/android/tools/build/aapt2/8.12.3-13700139/aapt2-8.12.3-13700139-windows.jar' -OutFile 'tools\aapt2.zip'"
    if not exist tools\aapt2.zip ( echo [error] aapt2 下载失败 & exit /b 1 )
    powershell -NoProfile -ExecutionPolicy Bypass -Command ^
      "Expand-Archive -Path 'tools\aapt2.zip' -DestinationPath 'tools\aapt2tmp' -Force"
    copy /y tools\aapt2tmp\aapt2.exe tools\aapt2.exe >nul
)

if not exist tools\android.jar (
    echo [build] 下载 android.jar ...
    powershell -NoProfile -ExecutionPolicy Bypass -Command ^
      "Invoke-WebRequest -Uri 'https://repo1.maven.org/maven2/com/google/android/android/4.1.1.4/android-4.1.1.4.jar' -OutFile 'tools\android.jar'"
)

if not exist tools\uber-apk-signer.jar (
    echo [build] 下载签名工具 ...
    powershell -NoProfile -ExecutionPolicy Bypass -Command ^
      "Invoke-WebRequest -Uri 'https://github.com/patrickfav/uber-apk-signer/releases/download/v1.3.0/uber-apk-signer-1.3.0.jar' -OutFile 'tools\uber-apk-signer.jar'"
)

rem ---------- 3. 编译 ----------
call :build_abi %ABI%

rem ---------- 4. 打 APK ----------
echo [build] 生成 APK 清单 ...
if exist build\apk rmdir /s /q build\apk
mkdir build\apk
tools\aapt2.exe link -o build\apk\base.apk --manifest AndroidManifest.xml -I tools\android.jar
if errorlevel 1 exit /b 1

xcopy /e /i /y build\lib build\apk\lib >nul

echo [build] 打包 .so ...
jar uf build\apk\base.apk -C build\apk lib
if errorlevel 1 (
    echo [error] jar 打包失败
    exit /b 1
)

rem ---------- 5. 签名 ----------
echo [build] 对齐并签名 ...
if exist dist rmdir /s /q dist
java -jar tools\uber-apk-signer.jar -a build\apk\base.apk -o dist >nul
if errorlevel 1 (
    echo [error] 签名失败
    exit /b 1
)

if not exist dist\ImGuiEditor.apk (
    for %%F in (dist\*Signed.apk) do copy /y "%%F" dist\ImGuiEditor.apk >nul
)

echo.
echo [build] 完成：%ROOT%dist\ImGuiEditor.apk
echo   安装：手机连电脑后 adb install -r dist\ImGuiEditor.apk
echo   或者把 dist\ImGuiEditor.apk 发到手机，点开安装
exit /b 0

rem ---------- 子过程：编译单个 ABI ----------
:build_abi
setlocal
set ABI_NAME=%~1
if "%ABI_NAME%"=="arm64-v8a" (
    set TRIPLE=aarch64-linux-android
) else (
    set TRIPLE=armv7a-linux-androideabi
)
set CXX=%CLANG_DIR%\%TRIPLE%%API%-clang++.cmd
set CC=%CLANG_DIR%\%TRIPLE%%API%-clang.cmd
if not exist "%CXX%" (
    echo [error] 找不到编译器 %CXX%
    endlocal & exit /b 1
)

if exist build\obj\%ABI_NAME% rmdir /s /q build\obj\%ABI_NAME%
mkdir build\obj\%ABI_NAME%
if not exist build\lib\%ABI_NAME% mkdir build\lib\%ABI_NAME%

echo [build] 编译 native_app_glue (%ABI_NAME%)...
"%CC%" -c -O2 -I"%NDK%\sources\android\native_app_glue" "%NDK%\sources\android\native_app_glue\android_native_app_glue.c" -o "build\obj\%ABI_NAME%\glue.o"
if errorlevel 1 ( endlocal & exit /b 1 )

echo [build] 链接 lib%LIBNAME%.so (%ABI_NAME%)...
"%CXX%" -shared -O2 -std=c++17 -fPIC ^
  -DIMGUI_IMPL_OPENGL_ES3 ^
  -Isrc -Ithird_party\imgui -Ithird_party\imgui\backends ^
  -I"%NDK%\sources\android\native_app_glue" ^
  -u ANativeActivity_onCreate -static-libstdc++ ^
  src\main.cpp src\editor.cpp src\editor_ui.cpp src\codegen.cpp ^
  third_party\imgui\imgui.cpp third_party\imgui\imgui_draw.cpp ^
  third_party\imgui\imgui_tables.cpp third_party\imgui\imgui_widgets.cpp ^
  third_party\imgui\backends\imgui_impl_android.cpp ^
  third_party\imgui\backends\imgui_impl_opengl3.cpp ^
  build\obj\%ABI_NAME%\glue.o ^
  -landroid -lEGL -lGLESv3 -llog ^
  -o build\lib\%ABI_NAME%\lib%LIBNAME%.so
if errorlevel 1 ( endlocal & exit /b 1 )

echo   产物: build\lib\%ABI_NAME%\lib%LIBNAME%.so
endlocal & exit /b 0
