#!/data/data/com.termux/files/usr/bin/bash
# ============================================================
#  ImGui 原生编辑器 · 在 Termux（手机上的安卓终端）里构建 APK
#
#  用法：
#    bash termux/build-termux.sh              # 编 arm64-v8a
#    bash termux/build-termux.sh -v           # 顺带打印每个文件的耗时
#
#  依赖（一次性装好）：
#    pkg update && pkg install clang aapt2 openjdk-17 zip unzip apksigner zipalign
#
#  不装 Android SDK、不装 Gradle，全部工具都在 termux/ 里或从 pkg 来。
# ============================================================
set -e

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

PREFIX="${PREFIX:-/usr}"
API="${API:-26}"
LIBNAME=imgui_editor
TRIPLE=aarch64-linux-android
ABIDIR=arm64-v8a
TDIR="$ROOT/termux"
LIBS="$TDIR/libs"
DIST="$ROOT/dist"

say()  { printf "\033[1;36m[termux]\033[0m %s\n" "$*"; }
die()  { printf "\033[1;31m[error]\033[0m %s\n" "$*"; exit 1; }

# ---------------- 0. 依赖自检 ----------------
for c in clang clang++ zip unzip; do
    command -v "$c" >/dev/null 2>&1 || die "缺 $c —— 执行： pkg install clang zip unzip"
done
# aapt2 和 aapt 有一个就行：Termux 源里 aapt 一定有（arm64 原生），aapt2 有就优先用
if command -v aapt2 >/dev/null 2>&1; then
    PACKER=aapt2
elif command -v aapt >/dev/null 2>&1; then
    PACKER=aapt
else
    die "没有打包工具 —— 执行： pkg install aapt（aapt2 也装上也行）"
fi
say "打包工具：$PACKER"
if ! command -v java >/dev/null 2>&1; then
    say "没有 java，Java 输入代理和签名会跳过 —— pkg install openjdk-17 apksigner"
fi
java -version 2>&1 | grep -qiE 'version "(1[1-9]|2[0-9])' || say "警告：r8 需要 Java 11+，当前 java 可能太旧"

# ---------------- 1. 选 sysroot ----------------
# Termux 装了 ndk-sysroot 包就用它；否则解压 termux/sysroot-aarch64.tar.gz
if [ -d "$PREFIX/ndk-sysroot/usr/include" ]; then
    SYSROOT="$PREFIX/ndk-sysroot/usr"
    say "sysroot：Termux ndk-sysroot"
else
    SYSROOT="$TDIR/sysroot"
    if [ ! -d "$SYSROOT/include" ]; then
        [ -f "$TDIR/sysroot-aarch64.tar.gz" ] || die "没有 sysroot：pkg install ndk-sysroot，或把 sysroot-aarch64.tar.gz 放到 termux/"
        say "解压内置 NDK r27c sysroot（arm64 头文件 + stub 库 + libc++）..."
        tar -xzf "$TDIR/sysroot-aarch64.tar.gz" -C "$TDIR"
    fi
    say "sysroot：工程内置 NDK r27c"
fi

CC="clang --target=${TRIPLE}${API} --sysroot=$SYSROOT"
CXX="clang++ --target=${TRIPLE}${API} --sysroot=$SYSROOT -stdlib=libc++ -nostdinc++ -isystem $SYSROOT/include/c++/v1"

# libc++：优先静态链进 .so（APK 里只有一个 .so，省得漏拷）
CXXLIB=""
if [ -f "$SYSROOT/lib/${TRIPLE}/${API}/libc++.a" ]; then
    CXXLIB="$SYSROOT/lib/${TRIPLE}/${API}/libc++.a"
elif [ -f "$SYSROOT/lib/${TRIPLE}/libc++.a" ]; then
    CXXLIB="$SYSROOT/lib/${TRIPLE}/libc++.a"
fi

# ---------------- 2. 编 native ----------------
OBJ="$ROOT/build/obj/$ABIDIR"
LIBOUT="$ROOT/build/lib/$ABIDIR"
rm -rf "$OBJ" "$LIBOUT"
mkdir -p "$OBJ" "$LIBOUT"

GLUE="$ROOT/third_party/native_app_glue"

say "编译 native_app_glue ..."
$CC -c -O2 -I"$GLUE" "$GLUE/android_native_app_glue.c" -o "$OBJ/glue.o"

say "编译并链接 lib${LIBNAME}.so（手机上大约 1~3 分钟）..."
$CXX -shared -O2 -std=c++17 -fPIC -DNDEBUG \
    -Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384 \
    -DIMGUI_IMPL_OPENGL_ES3 \
    -I"$ROOT/src" -I"$ROOT/third_party/imgui" -I"$ROOT/third_party/imgui/backends" \
    -I"$GLUE" \
    -u ANativeActivity_onCreate \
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
    "$OBJ/glue.o" \
    -L"$SYSROOT/lib/${TRIPLE}/${API}" -landroid -lEGL -lGLESv3 -llog \
    $CXXLIB \
    -o "$LIBOUT/lib${LIBNAME}.so"

ls -lh "$LIBOUT/lib${LIBNAME}.so" | awk '{print "  产物: " $9 " (" $5 ")"}'

# ---------------- 3. Java 壳 → dex ----------------
DEX=""
if [ -d "$ROOT/src/java" ]; then
    say "编译 Java 输入代理（ecj）..."
    JAVADIR="$ROOT/build/java"
    rm -rf "$JAVADIR"
    mkdir -p "$JAVADIR/classes" "$JAVADIR/dex"
    SRCS="$(find "$ROOT/src/java" -name '*.java')"
    java -Xmx512m -jar "$LIBS/ecj.jar" -source 1.8 -target 1.8 -nowarn -proc:none \
        -classpath "$LIBS/android.jar" -d "$JAVADIR/classes" $SRCS || die "Java 编译失败"
    ( cd "$JAVADIR/classes" && zip -qr ../classes.jar . ) || die "打 class 包失败"
    say "class → dex（r8 的 D8，手机上稍慢）..."
    java -Xmx512m -cp "$LIBS/r8.jar" com.android.tools.r8.D8 --min-api "$API" --release \
        --output "$JAVADIR/dex" "$JAVADIR/classes.jar" || die "dex 转换失败"
    DEX="$JAVADIR/dex/classes.dex"
    [ -f "$DEX" ] || die "没有产出 classes.dex"
    say "classes.dex: $(ls -lh "$DEX" | awk '{print $5}')"
fi

# ---------------- 4. 资源 + 清单（aapt2）----------------
APKDIR="$ROOT/build/apk"
rm -rf "$APKDIR"
mkdir -p "$APKDIR/lib/$ABIDIR"

PKGMAN="$ROOT/build/AndroidManifest.packaged.xml"
sed 's|<manifest |<manifest package="com.imgui.nativeeditor" |' \
    "$ROOT/AndroidManifest.xml" > "$PKGMAN"

if [ "$PACKER" = "aapt2" ]; then
    RESZIP="$ROOT/build/res.zip"
    rm -f "$RESZIP"
    if [ -d "$ROOT/res" ]; then
        say "aapt2 compile 资源 ..."
        aapt2 compile --dir "$ROOT/res" -o "$RESZIP" || die "资源编译失败"
        say "aapt2 link ..."
        aapt2 link -o "$APKDIR/base.apk" --manifest "$PKGMAN" \
            --version-code 2 --version-name 1.2 -I "$LIBS/android.jar" "$RESZIP" \
            || die "链接 APK 失败"
    else
        aapt2 link -o "$APKDIR/base.apk" --manifest "$PKGMAN" \
            --version-code 2 --version-name 1.2 -I "$LIBS/android.jar" \
            || die "链接 APK 失败"
    fi
else
    say "aapt 打包资源 + 清单（一条命令搞定）..."
    aapt package -f \
        -M "$PKGMAN" -S "$ROOT/res" -I "$LIBS/android.jar" \
        --min-sdk-version "$API" --target-sdk-version 33 \
        --version-code 2 --version-name 1.2 \
        -F "$APKDIR/base.apk" || die "aapt package 失败"
fi

cp "$LIBOUT/lib${LIBNAME}.so" "$APKDIR/lib/$ABIDIR/"
# libc++ 没静态链进去时，把 libc++_shared.so 一起带上
if [ -z "$CXXLIB" ]; then
    [ -f "$LIBS/libc++_shared.so" ] || die "既没有 libc++.a 也没有 libc++_shared.so"
    cp "$LIBS/libc++_shared.so" "$APKDIR/lib/$ABIDIR/"
    say "libc++ 走动态，已带上 libc++_shared.so"
fi

say "打包 .so 与 dex ..."
PACKITEMS="lib"
[ -n "$DEX" ] && cp "$DEX" "$APKDIR/classes.dex" && PACKITEMS="lib classes.dex"
# .so 必须 stored（不压缩）：16KB 页设备直接 mmap APK 内的 ELF，压缩过会被拒
( cd "$APKDIR" && zip -0 -qr base.apk lib ) || die "zip 打包 lib 失败"
[ -n "$DEX" ] && { ( cd "$APKDIR" && zip -qr base.apk classes.dex ) || die "zip 打包 dex 失败"; }

# ---------------- 5. 对齐 + 签名 ----------------
UNSIGNED="$APKDIR/base.apk"
ALIGNED="$APKDIR/aligned.apk"
if command -v zipalign >/dev/null 2>&1; then
    say "zipalign 对齐（.so 按页对齐）..."
    # -p：把未压缩的 .so 对齐到页边界（16KB 设备加载必需）
    zipalign -f -p 4 "$UNSIGNED" "$ALIGNED" 2>/dev/null \
        || zipalign -f 4 "$UNSIGNED" "$ALIGNED" || true
    UNSIGNED="$ALIGNED"
fi

mkdir -p "$DIST"
KS="$TDIR/debug.keystore"
if [ ! -f "$KS" ]; then
    say "生成调试签名库（一次就够）..."
    keytool -genkeypair -keystore "$KS" -alias androiddebugkey \
        -storepass android -keypass android -keyalg RSA -keysize 2048 -validity 10000 \
        -dname "CN=Android Debug,O=Android,C=US" >/dev/null 2>&1 || die "keytool 生成签名库失败"
fi

if command -v apksigner >/dev/null 2>&1; then
    say "apksigner 签名 ..."
    apksigner sign --ks "$KS" --ks-pass pass:android --key-pass pass:android \
        --v1-signing-enabled true --v2-signing-enabled true --v3-signing-enabled true \
        --out "$DIST/ImGuiEditor.apk" "$UNSIGNED" || die "签名失败"
else
    say "apksigner 没装，改用 uber-apk-signer.jar ..."
    java -Xmx512m -jar "$LIBS/uber-apk-signer.jar" -a "$UNSIGNED" -o "$DIST" >/dev/null \
        || die "签名失败（建议 pkg install apksigner）"
    mv -f "$DIST"/base-aligned-debugSigned.apk "$DIST/ImGuiEditor.apk" 2>/dev/null || true
fi

[ -f "$DIST/ImGuiEditor.apk" ] || die "没有产出 APK"
say "完成：$DIST/ImGuiEditor.apk ($(ls -lh "$DIST/ImGuiEditor.apk" | awk '{print $5}'))"
say "装机：adb install -r dist/ImGuiEditor.apk   或直接在文件管理器里点开"
