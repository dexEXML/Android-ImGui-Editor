# 在 Termux 里编这个 APK（手机本地构建）

不需要 Android SDK、不需要 Gradle、不需要电脑。手机上装 Termux，一条命令出 APK。

## 一、先装依赖（一次性）

```bash
pkg update
pkg install aapt zipalign zip unzip
pkg install clang            # 编译 C++（如果已经能编出 .so 就跳过）
```

**打包这一步只需要 `aapt`**——Termux 官方仓库里有 arm64 原生版，`pkg install aapt` 就有。
`aapt2` 在 Termux 里**不一定有**（你之前装的那个是 Android SDK 里的 linux-x86_64 版本，
手机上必然报 `cannot execute binary file`）。脚本会自动探测：有 `aapt2` 用 `aapt2`，
没有就自动用 `aapt`，两个都不用你自己操心。

想把 Java 输入代理（系统输入法那个功能）一起打进去，再装：

```bash
pkg install openjdk-17
```

不装也能出 APK，只是输入框会退回内置虚拟键盘。

可选：

```bash
pkg install ndk-sysroot      # 有了它编译更快
pkg install apksigner        # 有了它签名更稳（没有就用 uber-apk-signer.jar）
```

## 二、工具对照表

| 工具 | 从哪来 | 说明 |
|---|---|---|
| `aapt` | `pkg install aapt` | **arm64 原生**，一条命令把清单 + 资源 + `resources.arsc` 打进 APK。Termux 一定有 |
| `aapt2` | 看你源里有没有 | 有就优先用（两段式 `compile` + `link`）；SDK 里那个 x86 版本**手机上一定跑不了** |
| `ecj.jar` | `termux/libs/ecj.jar` | Java 编译器，替代 `javac` |
| `r8.jar` | `termux/libs/r8.jar` | 里面就是 `d8`，class → dex（需要 Java 11+） |
| `android.jar` | `termux/libs/android.jar` | API 16 桩包，ecj 编译用、aapt 的 `-I` 也用 |
| `uber-apk-signer.jar` | `termux/libs/uber-apk-signer.jar` | 没装 `apksigner` 时的备选 |
| `clang / clang++` | `pkg install clang` | 编 so 用，指向 `aarch64-linux-android26` |
| NDK sysroot | `termux/sysroot-aarch64.tar.gz`（3MB，已内嵌） | arm64 头文件 + stub 库 + `libc++.a`，解压即用 |
| `native_app_glue` | 工程内 `third_party/native_app_glue/` | 已随工程带，不依赖 NDK 的 `sources/` |

sysroot 里有 `libc++.a`，脚本会**静态链**进去，所以 APK 里只带一个 `libimgui_editor.so`。
万一没找到 `libc++.a`，会自动退回动态链，并把 `libc++_shared.so` 一起打进包。

## 三、两条路，按你现在的情况选

### 路线 A：只打包（你已经编出 .so 了 → 用这个）

```bash
cd ImGuiNativeEditor
bash termux/pack-apk.sh
```

它会自动找 `build/lib/arm64-v8a/libimgui_editor.so`（找不到再找 `libs/arm64-v8a/`、`dist/` 下的），
然后依次：清单补 `package` → `aapt`/`aapt2` 打资源 → `zip` 追加 `lib/` 和 `classes.dex`
→ `zipalign` → `apksigner`（没有就 `uber-apk-signer.jar`）→ `dist/ImGuiEditor.apk`。

常用参数：

```bash
bash termux/pack-apk.sh path/to/libimgui_editor.so   # 指定 so 路径（不在默认位置时）
ABI=arm64-v8a bash termux/pack-apk.sh                # 指定 ABI（默认 arm64-v8a）
NODEX=1 bash termux/pack-apk.sh                      # 不放 Java 壳，纯 native（输入法退化成内置键盘）
```

### 路线 B：从源码全流程（想连 C++ 一起编）

```bash
cd ImGuiNativeEditor
bash termux/build-termux.sh
```

输出大致是：

```
[termux] 打包工具：aapt
[termux] 编译 native_app_glue ...
[termux] 编译并链接 libimgui_editor.so（手机上 1~3 分钟）...
[termux] 编译 Java 输入代理（ecj）...
[termux] class → dex（r8 的 D8）...
[termux] aapt 打包资源 + 清单（一条命令搞定）...
[termux] 打包 .so 与 dex ...
[termux] zipalign 4 字节对齐 ...
[termux] apksigner 签名 ...
[termux] 完成：dist/ImGuiEditor.apk
```

装到本机：

```bash
termux-open dist/ImGuiEditor.apk      # 需要 pkg install termux-api；或直接文件管理器点开
```

## 四、为什么 `aapt`（v1）就够用

这个工程的资源非常简单：只有 `res/mipmap-*/ic_launcher.png` 五张图标，没有 `values/`、
没有 `strings.xml`、没有 style。所以：

- `aapt2` 的「编译成 .flat → 链接」，`aapt` 一条 `package` 命令就能完成同样的活；
- `aapt package -f -M AndroidManifest.xml -S res -I android.jar -F base.apk`
  会同时写 `resources.arsc` + `res/mipmap-*/` + `AndroidManifest.xml`（二进制 XML）；
- 之后 `zip` 追加 `lib/arm64-v8a/libimgui_editor.so` 与 `classes.dex` 是纯 zip 操作，跟 aapt 无关；
- 最后 `zipalign` + `apksigner` 与 SDK 里那套完全一样，Termux 都有 arm64 版。

`--min-sdk-version 26 --target-sdk-version 33` 由 `aapt package` 的参数写进清单，
不依赖 android.jar 的版本（`termux/libs/android.jar` 是 API 16 的桩包，够用）。

## 五、可能踩的坑

**1. `aapt2: cannot execute binary file`**
你用的是 SDK 里那个 x86_64 版本。删掉它，`pkg install aapt`，脚本会自动改用 v1。

**2. `aapt: unknown option --target-sdk-version`**
老版本 aapt 不认这个参数，脚本传的是 `--target-sdk-version 33`；报错就删掉脚本里
那一行（清单里本身已经写了 `<uses-sdk targetSdkVersion="33">`，不影响安装）。

**3. `error: no member named 'xxx' in namespace 'std'` / libc++ 头一堆报错**
`ndk-sysroot` 和 `$PREFIX/include/c++/v1` 混用了。脚本已加 `-nostdinc++ -isystem <sysroot>/include/c++/v1`
强制只用一份，别手动改掉。

**4. `r8` 报 `Unsupported class file major version` / `requires Java 11`**
`pkg install openjdk-17`。不装 java 就用 `NODEX=1`，纯 native 也能跑。

**5. `ecj` 报找不到 `android.app.Activity`**
`-classpath` 必须指向 `termux/libs/android.jar`，不能用 `-bootclasspath`。

**6. `zipalign: command not found`**
不影响，脚本跳过对齐直接签名；老设备可能装不上未对齐的包，建议 `pkg install zipalign`。

**7. 签名报 `Failed to load keystore`**
`termux/debug.keystore` 由脚本自动生成（口令 `android`，别名 `androiddebugkey`）。

**8. 手机内存不足被系统杀**
编译时别切后台，先 `termux-wake-lock`。`-Xmx512m` 是脚本默认，别调太大。

**9. Android 15/16 上打开就闪退（最常见）**
16KB 页设备只认 `LOAD` 段 `Align=0x4000` 的 so；4KB 对齐（`0x1000`）的会被
`dlopen` 直接拒掉。脚本的链接行已带 `-Wl,-z,max-page-size=16384`，打包也是
`zip -0`（stored）+ `zipalign -p`。自己手搓命令的话这两点别漏。
检查：`readelf -l libimgui_editor.so | grep LOAD`，看最后那列是不是 `0x4000`。

**10. 装上了闪退 / 黑屏**
先确认 APK 里真有 so：`unzip -l dist/ImGuiEditor.apk | grep libimgui_editor`。
再看日志：`adb logcat -s ImGuiEditor`（或 Termux 里 `logcat -s ImGuiEditor`）。

## 六、termux/ 目录里都有什么

```
termux/
├── build-termux.sh            # 全流程：编 so + 编 java + 打包 + 签名
├── pack-apk.sh                # 只打包：已有 .so 时用这个
├── TERMUX.md                  # 本文
├── sysroot-aarch64.tar.gz     # NDK r27c 的 arm64 sysroot（3.1MB）
└── libs/
    ├── ecj.jar                # Java 编译器
    ├── r8.jar                 # d8
    ├── android.jar            # API 16 桩包
    ├── uber-apk-signer.jar    # 备选签名
    └── libc++_shared.so       # 动态 libc++ 兜底
```

## 七、另一条更省事的路：AIDE

AIDE 自带 aapt、dex、签名和 NDK，手机上点「运行」直接出可安装 APK，
完全不用管 aapt2 是哪个架构。工程在 `ImGuiEditorAIDE/`，用法见 `README-AIDE.md`。
