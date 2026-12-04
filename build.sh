#!/usr/bin/env bash
# ============================================================
#  ImGui 原生编辑器 · 一键构建 APK（只依赖 NDK + JDK，不需要 Android SDK）
#
#  用法：
#    ./build.sh                      # 自动找 NDK，编 arm64-v8a
#    ./build.sh /path/to/ndk         # 指定 NDK 目录
#    ABI=armeabi-v7a ./build.sh      # 编 32 位（老设备）
#    ABI=all ./build.sh              # 两种 ABI 都编，一个 APK 通吃
#
#  依赖：bash、curl、unzip、zip、java(JDK 8+)、NDK r21+
# ============================================================
set -e

ROOT="$(cd "$(dirname "$0")" && pwd)"
cd "$ROOT"

API=26
LIBNAME=imgui_editor
ABI="${ABI:-arm64-v8a}"
TOOLS="$ROOT/tools"

say() { printf "\033[1;36m[build]\033[0m %s\n" "$*"; }
die() { printf "\033[1;31m[error]\033[0m %s\n" "$*"; exit 1; }

# ---------------- 1. 找 NDK ----------------
find_ndk() {
    local arg="$1" p v
    if [ -n "$arg" ] && [ -d "$arg" ]; then echo "$arg"; return; fi
    for v in ANDROID_NDK_HOME ANDROID_NDK_ROOT ANDROID_NDK NDK_HOME NDK; do
        eval "p=\${$v:-}"
        if [ -n "$p" ] && [ -d "$p" ]; then echo "$p"; return; fi
    done
    for p in "$HOME/Android/Sdk/ndk"/* "$HOME/Library/Android/sdk/ndk"/* \
             "$HOME/android-ndk-r"* "/opt/android-ndk"* \
             "/data/data/com.termux/files/usr/opt/android-ndk"* \
             "$ROOT/ndk"*; do
        if [ -d "$p" ]; then echo "$p"; return; fi
    done
}

NDK="$(find_ndk "$1")"
[ -n "$NDK" ] || die "没找到 NDK。请执行： ./build.sh /你的/ndk/路径"
say "NDK: $NDK"

HOST_TAG="linux-x86_64"
case "$(uname -s)" in
    Darwin) HOST_TAG="darwin-x86_64" ;;
esac
CLANG_DIR="$NDK/toolchains/llvm/prebuilt/$HOST_TAG/bin"
[ -d "$CLANG_DIR" ] || die "NDK 里没有 $HOST_TAG 工具链，请换一个 NDK 包"

command -v java >/dev/null 2>&1 || die "需要 JDK 来签名（装个 JDK 8 或以上）"

# ---------------- 2. 准备打包工具（首次自动下载）----------------
mkdir -p "$TOOLS"

AAPT2="$TOOLS/aapt2"
if [ ! -x "$AAPT2" ]; then
    say "下载 aapt2 ..."
    AAPT2_VER="8.12.3-13700139"
    curl -fsSL "https://dl.google.com/android/maven2/com/android/tools/build/aapt2/$AAPT2_VER/aapt2-$AAPT2_VER-linux.jar" \
        -o "$TOOLS/aapt2.jar" || die "aapt2 下载失败，请检查网络"
    rm -rf "$TOOLS/aapt2tmp"
    unzip -oq "$TOOLS/aapt2.jar" -d "$TOOLS/aapt2tmp"
    mv "$TOOLS/aapt2tmp/aapt2" "$AAPT2"
    chmod +x "$AAPT2"
fi

ECJ_JAR="$TOOLS/ecj.jar"
if [ ! -f "$ECJ_JAR" ]; then
    say "下载 ecj（Java 编译器，替代 javac）..."
    curl -fsSL "https://repo1.maven.org/maven2/org/eclipse/jdt/ecj/3.33.0/ecj-3.33.0.jar" -o "$ECJ_JAR" || die "ecj 下载失败，请检查网络"
fi

R8_JAR="$TOOLS/r8.jar"
if [ ! -f "$R8_JAR" ]; then
    say "下载 d8（class 转 dex）..."
    curl -fsSL "https://dl.google.com/android/maven2/com/android/tools/r8/9.5.34/r8-9.5.34.jar" -o "$R8_JAR" || die "r8 下载失败，请检查网络"
fi

ANDROID_JAR="$TOOLS/android.jar"
if [ ! -f "$ANDROID_JAR" ]; then
    say "下载 android.jar（用于解析清单属性）..."
    curl -fsSL "https://repo1.maven.org/maven2/com/google/android/android/4.1.1.4/android-4.1.1.4.jar" \
        -o "$ANDROID_JAR" || die "android.jar 下载失败"
fi

SIGNER="$TOOLS/uber-apk-signer.jar"
if [ ! -f "$SIGNER" ]; then
    say "下载签名工具 ..."
    curl -fsSL "https://github.com/patrickfav/uber-apk-signer/releases/download/v1.3.0/uber-apk-signer-1.3.0.jar" \
        -o "$SIGNER" || die "签名工具下载失败"
fi

# ---------------- 3. 编译 ----------------
build_abi() {
    local abi="$1" triple cxx cc outdir
    if [ "$abi" = "arm64-v8a" ]; then
        triple="aarch64-linux-android"
    else
        triple="armv7a-linux-androideabi"
    fi
    cxx="$CLANG_DIR/${triple}${API}-clang++"
    cc="$CLANG_DIR/${triple}${API}-clang"
    [ -x "$cxx" ] || die "找不到编译器：$cxx"

    outdir="$ROOT/build/obj/$abi"
    rm -rf "$outdir"
    mkdir -p "$outdir" "$ROOT/build/lib/$abi"

    # native_app_glue 优先用工程内自带副本（Termux 等没有 NDK sources 的环境也能编）
    local glue=""
    if [ -f "$ROOT/third_party/native_app_glue/android_native_app_glue.c" ]; then
        glue="$ROOT/third_party/native_app_glue"
    else
        glue="$NDK/sources/android/native_app_glue"
    fi
    say "编译 native_app_glue ($abi)..."
    "$cc" -c -O2 -I"$glue" \
        "$glue/android_native_app_glue.c" \
        -o "$outdir/glue.o"

    say "链接 lib$LIBNAME.so ($abi)..."
    "$cxx" -shared -O2 -std=c++17 -fPIC \
        -DIMGUI_IMPL_OPENGL_ES3 \
        -I"$ROOT/src" -I"$ROOT/third_party/imgui" -I"$ROOT/third_party/imgui/backends" \
        -I"$glue" \
        -u ANativeActivity_onCreate -static-libstdc++ -DNDEBUG \
        -Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384 \
        "$ROOT/src/main.cpp" \
        "$ROOT/src/diag.cpp" \
        "$ROOT/src/editor.cpp" \
        "$ROOT/src/editor_ui.cpp" \
        "$ROOT/src/codegen.cpp" \
        "$ROOT/src/stb_impl.cpp" \
        "$ROOT/src/i18n.cpp" \
        "$ROOT/third_party/imgui/imgui.cpp" \
        "$ROOT/third_party/imgui/imgui_draw.cpp" \
        "$ROOT/third_party/imgui/imgui_tables.cpp" \
        "$ROOT/third_party/imgui/imgui_widgets.cpp" \
        "$ROOT/third_party/imgui/backends/imgui_impl_android.cpp" \
        "$ROOT/third_party/imgui/backends/imgui_impl_opengl3.cpp" \
        "$outdir/glue.o" \
        -landroid -lEGL -lGLESv3 -llog \
        -o "$ROOT/build/lib/$abi/lib$LIBNAME.so"

    ls -lh "$ROOT/build/lib/$abi/lib$LIBNAME.so" | awk '{print "  产物: " $9 " (" $5 ")"}'
}

if [ "$ABI" = "all" ]; then
    build_abi "arm64-v8a"
    build_abi "armeabi-v7a"
else
    build_abi "$ABI"
fi

# ---------------- 3.5 Java 壳：系统输入法的输入代理 ----------------
DEX=""
if [ -d "$ROOT/src/java" ]; then
    say "编译 Java 输入代理 ..."
    JAVADIR="$ROOT/build/java"
    rm -rf "$JAVADIR"
    mkdir -p "$JAVADIR/classes" "$JAVADIR/dex"
    SRCS="$(find "$ROOT/src/java" -name '*.java')"
    java -jar "$ECJ_JAR" -source 1.8 -target 1.8 -nowarn -proc:none \
        -classpath "$ANDROID_JAR" -d "$JAVADIR/classes" $SRCS || die "Java 编译失败"
    ( cd "$JAVADIR/classes" && zip -qr ../classes.jar . ) || die "打包 class 失败"
    java -cp "$R8_JAR" com.android.tools.r8.D8 --min-api 26 --release \
        --output "$JAVADIR/dex" "$JAVADIR/classes.jar" || die "dex 转换失败"
    DEX="$JAVADIR/dex/classes.dex"
    [ -f "$DEX" ] || die "没有产出 classes.dex"
    say "classes.dex: $(ls -lh "$DEX" | awk '{print $5}')"
fi

# ---------------- 4. 打 APK 包 ----------------
say "生成 APK 清单 ..."
APKDIR="$ROOT/build/apk"
rm -rf "$APKDIR"
mkdir -p "$APKDIR/lib"

# manifest 里不写 package（AGP 8 不允许），aapt2 这边用 sed 补一份临时的
PKGMAN="$ROOT/build/AndroidManifest.packaged.xml"
sed 's|<manifest |<manifest package="com.imgui.nativeeditor" |' \
    "$ROOT/AndroidManifest.xml" > "$PKGMAN"
# 资源（应用图标）：有 res 目录就先 compile 成 flat 包，再一起 link
RESZIP="$ROOT/build/res.zip"
rm -f "$RESZIP"
if [ -d "$ROOT/res" ]; then
    say "编译资源 ..."
    "$AAPT2" compile --dir "$ROOT/res" -o "$RESZIP" || die "资源编译失败"
fi

if [ -f "$RESZIP" ]; then
    "$AAPT2" link -o "$APKDIR/base.apk" \
        --manifest "$PKGMAN" \
        --version-code 25 --version-name 1.6 \
        -I "$ANDROID_JAR" \
        "$RESZIP" || die "链接 APK 失败"
else
    "$AAPT2" link -o "$APKDIR/base.apk" \
        --manifest "$PKGMAN" \
        --version-code 25 --version-name 1.6 \
        -I "$ANDROID_JAR" || die "链接 APK 失败"
fi

cp -R "$ROOT/build/lib/." "$APKDIR/lib/"

say "打包 .so 与 dex ..."
PACKITEMS="lib"
if [ -n "$DEX" ]; then
    cp "$DEX" "$APKDIR/classes.dex"
    PACKITEMS="lib classes.dex"
fi
# .so 必须用 stored（不压缩）入包：16KB 页的设备直接 mmap APK 里的 ELF，
# 压缩过的 so 会被拒（或退回解压到临时目录，对齐信息丢失）
( cd "$APKDIR" && zip -0 -qr base.apk lib ) || die "zip 打包 lib 失败"
if [ -n "$DEX" ]; then
    ( cd "$APKDIR" && zip -qr base.apk classes.dex ) || die "zip 打包 dex 失败"
fi

# 16KB 页对齐没有 zipalign 也能做：直接给 .so 的本地头补对齐扩展字段。
# 签名器会小幅改动前面的条目（实测约 -126 字节），所以对齐 → 签名 → 量偏移，
# 不对就带上补偿量重来一次。
say "16KB 页对齐 ..."
BIAS=0
ALIGN_OK=0
for TRY in 1 2 3; do
    python3 "$ROOT/tools/align16k.py" "$APKDIR/base.apk" "$APKDIR/base.aligned.apk" --bias "$BIAS" \
        || die "16KB 对齐失败"
    # ---------------- 5. 对齐后签名 ----------------
    say "签名（第 $TRY 次）..."
    rm -rf "$ROOT/dist"
    java -jar "$SIGNER" -a "$APKDIR/base.aligned.apk" -o "$ROOT/dist" --skipZipAlign >/dev/null
    SIGNED="$(ls "$ROOT/dist"/*Signed.apk 2>/dev/null | head -1 || true)"
    [ -n "$SIGNED" ] || die "签名失败，没有产出 APK"
    REM="$(python3 - "$SIGNED" <<'PYEOF'
import sys, zipfile
z = zipfile.ZipFile(sys.argv[1])
for i in z.infolist():
    if i.filename.endswith(".so"):
        print((i.header_offset + 30 + len(i.filename) + len(i.extra)) % 16384)
        break
else:
    print(0)
PYEOF
)"
    if [ "$REM" = "0" ]; then
        ALIGN_OK=1
        break
    fi
    BIAS=$(( (BIAS + 16384 - REM) % 16384 ))
done
[ "$ALIGN_OK" = "1" ] || die "16KB 对齐失败（签名后 so 偏移仍不整除 16384）"

mkdir -p "$ROOT/dist"
cp "$SIGNED" "$ROOT/dist/ImGuiEditor.apk"

say "完成：$ROOT/dist/ImGuiEditor.apk"
ls -lh "$ROOT/dist/ImGuiEditor.apk" | awk '{print "  大小: " $5}'
cat <<'TIP'

安装方法（任选其一）：
  1) 手机连电脑：adb install -r dist/ImGuiEditor.apk
  2) 把 dist/ImGuiEditor.apk 发到手机（微信/QQ/网盘），点开安装

首次打开若提示「未知来源」，在系统设置里允许安装即可。
TIP
