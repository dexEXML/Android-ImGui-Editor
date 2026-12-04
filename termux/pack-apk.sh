#!/data/data/com.termux/files/usr/bin/bash
# ============================================================
#  只打包：把已经编好的 libimgui_editor.so 打成能装的 APK
#
#  场景：NDK / clang 已经编出 .so，但手上没有能干活的 aapt2
#        （SDK 里那个 aapt2 是 linux-x86_64 的，手机上跑不了）
#
#  用法：
#    bash termux/pack-apk.sh                     # 用 build/lib/arm64-v8a/ 里现成的 so
#    SO=/path/to/libimgui_editor.so bash termux/pack-apk.sh
#    ABI=armeabi-v7a bash termux/pack-apk.sh
#    NODEX=1 bash termux/pack-apk.sh             # 不带 Java 壳（旧包没编 dex 时用）
#
#  依赖（只需要这三样能跑）：
#    pkg install aapt openjdk-17 zip apksigner zipalign
#    —— aapt 就是 aapt v1，Termux 官方仓库有 arm64 原生构建；
#       它没有 aapt2 的 compile/link 两段式，但一条 package 命令就能把
#       manifest + resources.arsc + res/ 全打进去，够用。
# ============================================================
set -e

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
cd "$ROOT"

TDIR="$ROOT/termux"
LIBS="$TDIR/libs"
DIST="$ROOT/dist"
ABI="${ABI:-arm64-v8a}"
LIBNAME=imgui_editor
API="${API:-26}"
VCODE="${VCODE:-2}"
VNAME="${VNAME:-1.2}"
PKGNAME=com.imgui.nativeeditor

say()  { printf "\033[1;36m[pack]\033[0m %s\n" "$*"; }
die()  { printf "\033[1;31m[error]\033[0m %s\n" "$*"; exit 1; }

# ---------------- 1. 找 .so ----------------
SO="${SO:-}"
if [ -z "$SO" ]; then
    for cand in "$ROOT/build/lib/$ABI/lib$LIBNAME.so" \
                "$ROOT/lib/$ABI/lib$LIBNAME.so" \
                "$PWD/lib$LIBNAME.so" \
                "$HOME/lib$LIBNAME.so"; do
        if [ -f "$cand" ]; then SO="$cand"; break; fi
    done
fi
[ -n "$SO" ] && [ -f "$SO" ] || die "没找到 lib$LIBNAME.so —— 用 SO=/路径/lib$LIBNAME.so bash termux/pack-apk.sh"
say "so: $SO ($(ls -lh "$SO" | awk '{print $5}'))"
if command -v file >/dev/null 2>&1; then
    file "$SO" | grep -qi "aarch64\|ARM" || say "提醒：这个 so 好像不是 ARM 的，检查一下 ABI"
fi

# ---------------- 2. 工具自检 ----------------
PACKER=""
if command -v aapt2 >/dev/null 2>&1; then
    PACKER=aapt2
elif command -v aapt >/dev/null 2>&1; then
    PACKER=aapt
else
    die "既没有 aapt2 也没有 aapt —— 执行： pkg install aapt"
fi
say "打包工具：$PACKER（$(command -v $PACKER)）"

command -v zip >/dev/null 2>&1 || die "缺 zip —— pkg install zip"
[ -f "$LIBS/android.jar" ] || die "缺 termux/libs/android.jar（清单属性要靠它解析）"

# ---------------- 3. dex（能编就编，编不了用旧的）----------------
DEX=""
if [ "${NODEX:-0}" != "1" ] && [ -d "$ROOT/src/java" ]; then
    OLD="$ROOT/build/java/dex/classes.dex"
    if [ -f "$OLD" ]; then
        DEX="$OLD"
        say "直接用编好的 classes.dex（$(ls -lh "$OLD" | awk '{print $5}')）"
    elif command -v java >/dev/null 2>&1; then
        say "编 Java 输入代理 + 转 dex ..."
        JAVADIR="$ROOT/build/java"
        rm -rf "$JAVADIR"
        mkdir -p "$JAVADIR/classes" "$JAVADIR/dex"
        java -Xmx512m -jar "$LIBS/ecj.jar" -source 1.8 -target 1.8 -nowarn -proc:none \
            -classpath "$LIBS/android.jar" -d "$JAVADIR/classes" \
            $(find "$ROOT/src/java" -name '*.java') || die "Java 编译失败"
        ( cd "$JAVADIR/classes" && zip -qr ../classes.jar . ) || die "打 class 包失败"
        java -Xmx512m -cp "$LIBS/r8.jar" com.android.tools.r8.D8 --min-api "$API" --release \
            --output "$JAVADIR/dex" "$JAVADIR/classes.jar" || die "dex 转换失败"
        DEX="$JAVADIR/dex/classes.dex"
    else
        say "没有 java：跳过 dex（APK 里不含 Java 壳，系统输入法那条功能会退化成内置键盘）"
    fi
fi

# ---------------- 4. 清单 ----------------
APKDIR="$ROOT/build/apk"
rm -rf "$APKDIR"
mkdir -p "$APKDIR/lib/$ABI"
PKGMAN="$ROOT/build/AndroidManifest.packaged.xml"
mkdir -p "$ROOT/build"
sed "s|<manifest |<manifest package=\"$PKGNAME\" android:versionCode=\"$VCODE\" android:versionName=\"$VNAME\" |" \
    "$ROOT/AndroidManifest.xml" > "$PKGMAN"
grep -q "package=\"$PKGNAME\"" "$PKGMAN" || die "清单里没插进 package（检查 AndroidManifest.xml 的 <manifest 写法）"

# ---------------- 5. 打资源 + 清单 ----------------
cp "$SO" "$APKDIR/lib/$ABI/lib$LIBNAME.so"
# 动态链 libc++ 的 so 也一起带（静态链的话没有这个文件，无所谓）
if [ -f "$LIBS/libc++_shared.so" ] && [ "${NO_STL:-0}" != "1" ]; then
    NEEDCXX=0
    for t in readelf llvm-readelf; do
        if command -v "$t" >/dev/null 2>&1; then
            NEEDCXX=$("$t" -d "$SO" 2>/dev/null | grep -c "libc++_shared" || true)
            break
        fi
    done
    if [ "${NEEDCXX:-0}" -eq 0 ]; then
        # 没有 readelf 就直接在二进制里找字符串（命中数 >0 即可）
        if grep -aq "libc++_shared" "$SO" 2>/dev/null; then NEEDCXX=1; else NEEDCXX=0; fi
    fi
    if [ "${NEEDCXX:-0}" -gt 0 ]; then
        cp "$LIBS/libc++_shared.so" "$APKDIR/lib/$ABI/" && say "带上 libc++_shared.so"
    fi
fi

if [ "$PACKER" = "aapt2" ]; then
    RESZIP="$ROOT/build/res.zip"
    rm -f "$RESZIP"
    if [ -d "$ROOT/res" ]; then
        say "aapt2 compile 资源 ..."
        aapt2 compile --dir "$ROOT/res" -o "$RESZIP" || die "资源编译失败"
        aapt2 link -o "$APKDIR/base.apk" --manifest "$PKGMAN" \
            --version-code "$VCODE" --version-name "$VNAME" \
            -I "$LIBS/android.jar" "$RESZIP" || die "链接 APK 失败"
    else
        aapt2 link -o "$APKDIR/base.apk" --manifest "$PKGMAN" \
            --version-code "$VCODE" --version-name "$VNAME" \
            -I "$LIBS/android.jar" || die "链接 APK 失败"
    fi
else
    say "aapt 打包资源 + 清单（一条命令搞定）..."
    aapt package -f \
        -M "$PKGMAN" \
        -S "$ROOT/res" \
        -I "$LIBS/android.jar" \
        --min-sdk-version "$API" --target-sdk-version 33 \
        --version-code "$VCODE" --version-name "$VNAME" \
        -F "$APKDIR/base.apk" || die "aapt package 失败"
fi

# ---------------- 6. 塞 so 和 dex ----------------
say "打包 .so 与 dex ..."
PACKITEMS="lib"
if [ -n "$DEX" ]; then
    cp "$DEX" "$APKDIR/classes.dex"
    PACKITEMS="lib classes.dex"
fi
# .so 必须 stored（不压缩）+ 页对齐，否则 Android 16（16KB 页）加载失败直接闪退
( cd "$APKDIR" && zip -0 -qr base.apk lib ) || die "zip 打包 lib 失败"
[ -n "$DEX" ] && { ( cd "$APKDIR" && zip -qr base.apk classes.dex ) || die "zip 打包 dex 失败"; }
say "base.apk: $(ls -lh "$APKDIR/base.apk" | awk '{print $5}')"

# ---------------- 7. 对齐 + 签名 ----------------
UNSIGNED="$APKDIR/base.apk"
if command -v zipalign >/dev/null 2>&1; then
    say "zipalign 对齐（.so 按页对齐）..."
    zipalign -f -p 4 "$UNSIGNED" "$APKDIR/aligned.apk" 2>/dev/null \
        || zipalign -f 4 "$UNSIGNED" "$APKDIR/aligned.apk" || true
    UNSIGNED="$APKDIR/aligned.apk"
else
    say "没有 zipalign（建议 pkg install zipalign），跳过对齐"
fi

mkdir -p "$DIST"
rm -f "$DIST/ImGuiEditor.apk"
KS="$TDIR/debug.keystore"
if command -v apksigner >/dev/null 2>&1; then
    if [ ! -f "$KS" ]; then
        command -v keytool >/dev/null 2>&1 || die "缺 keytool（pkg install openjdk-17）"
        say "生成调试签名库（一次就够）..."
        keytool -genkeypair -keystore "$KS" -alias androiddebugkey \
            -storepass android -keypass android -keyalg RSA -keysize 2048 -validity 10000 \
            -dname "CN=Android Debug,O=Android,C=US" >/dev/null 2>&1 || die "签名库生成失败"
    fi
    say "apksigner 签名 ..."
    apksigner sign --ks "$KS" --ks-pass pass:android --key-pass pass:android \
        --v1-signing-enabled true --v2-signing-enabled true --v3-signing-enabled true \
        --out "$DIST/ImGuiEditor.apk" "$UNSIGNED" || die "签名失败"
elif command -v java >/dev/null 2>&1; then
    say "apksigner 没装，改用 uber-apk-signer.jar ..."
    java -Xmx512m -jar "$LIBS/uber-apk-signer.jar" -a "$UNSIGNED" -o "$DIST" >/dev/null \
        || die "签名失败（建议 pkg install apksigner）"
    mv -f "$DIST"/*Signed.apk "$DIST/ImGuiEditor.apk" 2>/dev/null || true
else
    die "既没有 apksigner 也没有 java —— pkg install apksigner"
fi

[ -f "$DIST/ImGuiEditor.apk" ] || die "没有产出 APK"
say "完成：$DIST/ImGuiEditor.apk ($(ls -lh "$DIST/ImGuiEditor.apk" | awk '{print $5}'))"
say "装机：adb install -r \"$DIST/ImGuiEditor.apk\"   或用文件管理器点开"
