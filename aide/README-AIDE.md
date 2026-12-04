# 用 AIDE 打包（完全绕开 aapt2）

AIDE 自带 aapt、dex、签名、NDK，**手机上点一下就能出可安装的 APK**，
不用管 aapt2 是 x86 还是 arm64 —— 这正是它比 Termux 省事的地方。

## 一、准备

1. 装 AIDE（应用商店搜「AIDE」，或 aide.io 下载）。
2. 打开 AIDE → 右上角菜单 → **设置** → 找到 **「NDK」/「Native code」**，
   让它下载 NDK（几百 MB，**这一步不能省**，否则 jni 不会编译）。
3. 把本工程目录 `ImGuiEditorAIDE/` 整个放到手机存储里，
   例如 `/sdcard/ImGuiEditorAIDE/`（解压后里面应该直接看到
   `AndroidManifest.xml`、`src/`、`res/`、`jni/`）。

## 二、打开并运行

1. AIDE 首页 → **「打开工程」** → 选到 `ImGuiEditorAIDE` 目录。
2. 首次打开会提示「转换为 AIDE 工程」，选 **是**（它只是加几个隐藏文件）。
3. 点 **▶ 运行**。AIDE 会依次：
   - `aapt` 编资源 + 清单
   - `javac` 编 `EditorActivity`
   - `dx/d8` 转 dex
   - `ndk-build` 编 `libimgui_editor.so`
   - 用调试证书签名并直接安装
4. 装好后桌面出现「ImGui 编辑器」。

## 三、目录结构

```
ImGuiEditorAIDE/
├── AndroidManifest.xml        带 package / versionCode（AIDE 要求）
├── src/com/imgui/nativeeditor/EditorActivity.java   系统输入法代理（NativeActivity 壳）
├── res/mipmap-*/ic_launcher.png                     五档图标
└── jni/
    ├── Android.mk              ndk-build 脚本（-u ANativeActivity_onCreate 必须有）
    ├── Application.mk          arm64-v8a / android-26
    ├── src/                    main.cpp editor.cpp editor_ui.cpp codegen.cpp editor.h
    ├── imgui/                  imgui 1.91.5 核心 + backends（android/opengl3）
    └── glue/                   native_app_glue（不依赖 NDK 的 sources 目录）
```

## 四、可能踩到的坑

| 现象 | 原因 | 处理 |
|---|---|---|
| `ndk-build` 不执行 / 没有 .so | AIDE 没装 NDK | 设置里下 NDK，或工程属性里勾上「Native code」 |
| `error: invalid argument '-std=c++17'` | AIDE 的 NDK 太老（gcc 4.9） | 把 `jni/Android.mk` 里 `-std=c++17` 改成 `-std=c++11` |
| `undefined reference to ANativeActivity_onCreate` | 忘了强制导出 | `LOCAL_LDFLAGS := -u ANativeActivity_onCreate`（已写好） |
| 装上去黑屏/闪退 | so 没打进 APK | 检查 APK 里有没有 `lib/arm64-v8a/libimgui_editor.so` |
| 提示 targetSdk 需要 exported | 清单漏了 | 本工程已带 `android:exported="true"` |

## 五、和 Termux 那套的关系

- AIDE：改代码 → 点运行 → 出 APK，**最快**，但改一次要等它全量编一遍。
- Termux：`bash termux/build-termux.sh`，命令行、能看编译日志，
  适合排查 C++ 报错；打包这一步见 `termux/TERMUX.md`。
- 两套用的是**同一份源码**，AIDE 里的 `jni/src/*.cpp` 和工程根的 `src/*.cpp` 是同一批文件。
  改完记得两边同步（或者干脆只在一边改）。
