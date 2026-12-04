# Android ImGui Visual Editor

<p align="center">
  <img src="docs/icon.png" width="120" alt="icon"/>
</p>

<p align="center">
  <b>在手机上拖拽搭建 Dear ImGui 界面，一键导出 C++ 代码。</b><br/>
  <b>Build Dear ImGui UIs by drag &amp; drop on your phone. Export runnable C++ in one click.</b>
</p>

<p align="center">
  <img alt="Platform" src="https://img.shields.io/badge/platform-Android%208.0%2B-3DDC84?logo=android&logoColor=white"/>
  <img alt="NDK" src="https://img.shields.io/badge/NDK-r27c-blue"/>
  <img alt="ImGui" src="https://img.shields.io/badge/Dear%20ImGui-1.91.5-orange"/>
  <img alt="License" src="https://img.shields.io/badge/license-MIT-green"/>
</p>

一个运行在安卓设备上的 Dear ImGui 可视化拖拽编辑器，基于 **NDK + OpenGL ES 3** 原生渲染。
A drag-and-drop visual editor for Dear ImGui running on Android, built with **NDK + OpenGL ES 3** native rendering.

> 无需桌面端，手机上直接拖拽搭建 ImGui UI，一键导出 C++ 代码。
> No desktop required — design ImGui UI right on your phone and export C++ code with one click.
>
> 💬 QQ Group（交流群）: **749827214**

---

## v3.4 修搜索 / 删代码面板 / 全英文
- 层级树搜索按钮点了没反应：`OpenInput` 的参数守卫把 target 9（树搜索）当成「必须带节点」挡掉了，已放行。
- 删除「实时 C++ 代码」面板与它的整条输入通路（native 面板、输入条、Java 的多行代理桥）。「导入 C++ 代码」保留。
- 全英文：属性面板、各个弹窗、状态栏、默认标签、下拉项全部走 `T()`，词表从 ~110 条扩到 ~380 条；组合框选项改用 `JoinT` 按当前语言拼接。

## v3.3 逻辑绑定 / 控件样式 / 锚点 / 参考线 / 树操作 / 历史 / CMake / 字形
- 交互绑定：属性面板「交互 · 点了干什么」支持 切场景 / 变量+1 / 变量-1 / 切换窗口可见 / 弹提示，预览里按钮、复选框会真跑动作，导出时生成对应语句。
- 每控件样式覆盖：文字色 / 内边距 / 圆角（PushStyleColor / PushStyleVar），导出同样成对压栈弹栈。
- 锚点：跟随流式 / 九宫格锚定（左上…右下），用 posX/posY 当偏移，预览与导出都按父窗口尺寸现算。
- 智能参考线：拖动窗口时吸附兄弟窗口的边与中线（阈值 7px），画出粉色参考线。
- 层级树：搜索框过滤（命中分支才展开）+ 选中节点上移/下移。
- 历史：撤销栈落盘 `undo.stack`（最近 12 步随工程保存），新增「历史记录」面板可跳回任意一步。
- 导出：多一个「配套 CMake」按钮，生成 CMakeLists.txt + README_BUILD.md。
- 字形：字体图集自动收集 i18n 词表与全部节点名，新词条不用再手工补白名单。

## v3.2 代码输入内容改由 native 自绘
- 放弃放大代理（Java 视图会被 ImGui 每帧重绘盖住，放大了也看不见，还会吃触摸），代理固定 2×2 透明，只负责接输入法。
- 顶部代码输入条升高到 34% 屏，直接绘制实时文本（只读、横向滚动、自动跟到最后一行、末尾闪烁竖线），配「完成 / 取消」。

## v3.1 代码输入框可见（代理变形）
- 同一个透明代理按模式换外形：改组件名时仍是 2×2 透明；进代码输入时变成屏幕顶部一条可见的深色等宽文本框（高 24% 屏），文字、光标、换行都看得见。
- 键盘遮住下半屏，代码框固定在顶部；native 的「完成 / 取消」按钮条贴在它下沿，不再和它叠在一起。

## v3.0 代码输入换成普通文本键盘
- 去掉 VISIBLE_PASSWORD（会被输入法当成「安全输入」，没有联想词、没有符号页），改为 TYPE_TEXT_VARIATION_NORMAL + MULTI_LINE + AUTO_CORRECT，和改组件名称用的是同一个键盘。

## v2.9 代码输入改成「和改组件名同一条通路」
- 去掉整屏 EditText 覆盖层（部分 ROM 上输入法会自己收掉）：代码输入复用那颗透明代理，只把 inputType 切成多行、回车=换行。
- 文本显示在顶部代码输入条里（多行、只读、自动跟到最后一行），带「完成 / 取消」，取消回到编辑前的版本。
- 点「编辑（系统输入法）」时面板暂时让位，收工后再显示。

## v2.8 中英切换移到右上角 + 实时 C++ 代码面板
- 中英切换从「视图」菜单挪到工具栏第一行最右侧的独立按钮（中文/EN），菜单里不再重复。
- 新增「C++ 代码（实时）」面板（视图 → C++ 代码）：默认跟随界面，改任何控件代码即时重生成；可「编辑（系统输入法）」用整屏等宽 EditText 改代码、可复制。
- 「应用到画布」把改过的代码反向解析成节点树；「应用并试玩」解析后直接进试玩模式。
- 说明：设备上不跑 C++ 编译器，试玩是靠解析回节点树再走预览渲染，认得的是本编辑器自己导出的写法。

## v2.7 界面收敛
- 顶部工具栏由一排按钮改为两行菜单式：文件（新建/保存/加载/导出）、撤销、重做、编辑中/试玩中状态、画布尺寸、保存状态；第二行 插入（四套模板）/ 资源 N（变量/场景/素材/字体/样式/导入）/ 视图（检查器/监视/统计/动画/输入法/语言/复制日志）/ 编辑（多选/复制/删除/封装）。
- 预览头只留缩放 － / ％ / ＋ 与「复位」，其余开关全部收进「视图」菜单。

## 功能特性 / Features

**中文**
<p align="center">
  <img src="APP screenshot.jpg" width="300" alt="APP screenshot"/>
</p>
- 原生 Dear ImGui 真实渲染预览，和最终运行效果一致（不是贴图模拟）
- ImGui 原生组件支持：文本、按钮、滑块、拖拽数值、表格、树形、Tab、菜单、弹窗、颜色选择、图片组件等 50+ 种
- 组件搜索面板，方便快速查找控件
- 样式编辑器：实时调整 ImGuiStyle（圆角、间距、配色），一并导出
- 支持导入 C++ 反向解析，把已有 ImGui 代码转为节点树
- 试玩模式：画布锁定，用来交互测试 UI
- 安卓沉浸横屏模式，适配游戏式全屏
- 字体加载：支持本地字体文件，解决方块 / 问号乱码
- 打包方案：支持 Termux 本地编译打包、AIDE 工程
- **适配 Android 16 的 16KB 内存页对齐**，规避新版系统 `dlopen` 闪退问题
- 撤销 / 重做、控件复制、上下排序、删除
- **变量表**：声明 bool/int/float/text/vec 变量，控件可绑定变量；导出时用变量名与变量初值，多个控件共用同一变量只声明一次
- **层级树**：与画布双向联动的场景树，容器节点可展开，树里直接点选
- 检查器叠加：预览上叠出每个控件的名字与尺寸；变量监视器：试玩时实时查看绑定变量的值
- **多选**：批量复制、批量删除、批量绑定同一个变量，画布与层级树同步高亮
- **多场景**：一个工程多页界面（主菜单 / 设置页 …），可新建、改名、删除，切换进撤销栈
- 主题预设：深色 / 浅色 / 经典 / 圆润 / 高对比，加三个自定义样式槽
- 预览脏标记：静态画面不重画，编辑态 4fps 心跳、试玩态 30fps
- **素材管理**：`assets/` 目录浏览、系统选择器导入图片（自动拷入工程）、读文件头显示尺寸、一键「指给选中的图片控件」，导出时素材随代码一起拷到 `exports/assets/`
- **图片控件画真图**：内置 stb_image（仅 PNG/JPEG/BMP）解码 + GL 纹理缓存，预览里看到的就是最终那张图
- **导出带主题函数**：生成独立的 `ApplyTheme()`（片段/模块化两种形式都有），外部工程改主题只改这一处
- **素材清单**：导出时在 `exports/assets/README.md` 写一张表——文件、尺寸、体积、被哪些控件引用
- **容器子项批量**：容器节点属性里可「选中全部子项 / 只选同类子项」，接着批量改
- **对齐与布局**：等宽 / 等高 / 同尺寸 / 水平居中 / 垂直居中 / 等距分布，附网格对齐（松手即吸附，格距可调）
- **中英界面**：工具栏一键切 CN / EN，语言记在工程目录 `ui.lang`；节点库 52 个控件名双语，搜索中英都能命中
- **沉浸式守卫**：键盘起落后自动收回系统栏（部分 ROM 关键盘不恢复导航栏的问题已修）
- **界面模板**：登录框 / 设置页 / 工具栏 / 消息弹窗一键插入，插完当普通节点改
- **性能统计**：预览右上角浮层显示控件数、容器数、实时帧率、最大嵌套深度，嵌套过深会标黄提示
- **导出自动声明变量**：需要保存状态的控件一律进结构体，已绑定变量直接复用，未绑定的按类型命名（`chk_7` / `sld_17` / `hint_3`），导出弹窗里直接报个数
- **组合控件**：选中一批控件点「封装」，打包成一个节点，导出时切成独立的 `DrawXxx()` 函数，别处只留一行调用；可解散还原，组合里能再套组合
- **容器自动排列**：窗口 / 子区域 / 分组 / 折叠头 / 树节点的子项可选垂直、水平（自动 SameLine）、网格（每行 N 个），预览和导出代码完全一致
- **动画演示**：淡入淡出、滑动展开/收起、CollapsingHeader 过渡三种效果现场看，附一段可复制的插值示范代码（ImGui 本身没有动画系统，导出的界面要动得自己补时间插值）

**English**

- Real native Dear ImGui rendering preview — identical to the final runtime result, not a mock-up
- 50+ native ImGui widgets: text, button, slider, drag value, table, tree, tab, menu, popup, color picker, image, …
- Widget search panel for quickly finding controls
- Style editor: tweak `ImGuiStyle` (rounding, spacing, colors) live and export it together with the UI
- Import & reverse-parse existing ImGui C++ code into a node tree
- Play mode: canvas locked for interactive UI testing
- Immersive landscape mode, game-style fullscreen
- Custom font loading to fix tofu boxes / "?" garbled glyphs
- On-device build: Termux scripts and an AIDE project
- **Android 16 ready — 16 KB page alignment**, avoids the `dlopen` crash on new devices
- Undo / redo, duplicate, move up / down, delete
- **Variable table**: declare bool/int/float/text/vec variables, bind widgets to them; export uses the variable name and its initial value, and a variable shared by several widgets is declared only once
- **Hierarchy tree**: scene tree synced both ways with the canvas; containers expand, click a row to select
- Inspector overlay: draw each widget's name and size on the preview; variable monitor: watch bound variable values while playing
- **Multi-select**: batch duplicate, batch delete, batch-bind one variable; canvas and hierarchy tree highlight together
- **Multi-scene**: several screens per project (main menu / settings …), create, rename, delete, undoable
- Theme presets: dark / light / classic / soft / high-contrast, plus three custom slots
- Preview dirty-flag: static frames are not redrawn (4 fps heartbeat in edit mode, 30 fps in play mode)
- **Asset manager**: browse `assets/`, import images through the system picker (auto-copied into the project), read header for dimensions, one-tap "assign to selected image widget", assets copied to `exports/assets/` on export
- **Real textures in preview**: bundled stb_image (PNG/JPEG/BMP only) plus a GL texture cache — what you see in the preview is the actual image
- **Exported theme function**: a standalone `ApplyTheme()` in both snippet and modular output — restyling downstream is a one-place edit
- **Asset manifest**: `exports/assets/README.md` lists file, dimensions, size and which widgets reference it
- **Container batch**: select all children or same-type children of a container, then batch-edit
- **Align & layout**: same width / height / size, center H / V, distribute vertically, plus grid snap on release with adjustable step
- **CN / EN UI**: one-tap language switch in the toolbar, remembered in `ui.lang`; all 52 widget names are bilingual and searchable in either language
- **Immersive guard**: system bars are re-hidden after the keyboard closes (fixes ROMs that leave the nav bar on screen after typing)
- **UI templates**: login form / settings page / toolbar / message dialog, inserted with one tap and then editable like any other nodes
- **Performance overlay**: widget count, container count, live FPS and max nesting depth in the preview corner, with a warning when nesting gets deep
- **Auto-declared state**: every stateful widget lands in the generated struct — bound variables are reused, unbound ones are named by type (`chk_7`, `sld_17`, `hint_3`), and the export dialog shows the count
- **Composite widgets**: select a batch and hit "Wrap" — it becomes one node that exports as a standalone `DrawXxx()` function, with a single call line elsewhere; unwrappable, and composites can nest
- **Container layout**: children of windows / child regions / groups / collapsing headers / tree nodes can flow vertically, horizontally (auto `SameLine`) or in a grid (N per row) — preview and exported code match exactly
- **Animation demo**: fade, slide open/close and the CollapsingHeader transition played live, plus copyable interpolation sample code (ImGui has no animation system — exported UI needs its own time-based lerp)

---

## 编译与打包 / Build & Packaging

两种手机端构建方式，都不需要 Android SDK / Gradle。
Two on-device build paths — no Android SDK, no Gradle required.

### 1. Termux

```bash
pkg install git clang aapt openjdk-17 zip unzip zipalign apksigner
cd ImGuiNativeEditor

bash termux/build-termux.sh     # 全流程：编 so + 编 dex + 打包 + 签名
# 或，已经有 .so 时只打包：
bash termux/pack-apk.sh
```

- 依赖：git、clang、aapt、ecj、r8、zipalign、apksigner（`termux/libs/` 里已带 jar）
- 编译 `.so` 时必须带 **16KB 页对齐**链接参数：`-Wl,-z,max-page-size=16384`
- 打包时 `.so` 必须 **不压缩（stored）** 存入 APK，并 `zipalign -p`
- 详细说明见 [`termux/TERMUX.md`](termux/TERMUX.md)

### 2. AIDE

- 用 AIDE 打开 `aide/` 工程（`jni/Android.mk` 已配好）
- `ndk-build` 编原生库，AIDE 一键运行安装
- 说明见 [`aide/README-AIDE.md`](aide/README-AIDE.md)

### 3. 桌面 / CI（可选）

```bash
bash build.sh /path/to/android-ndk-r27c
# 产物：dist/ImGuiEditor.apk
```

---

## 安装 / Install

从 [Releases](../../releases) 下载最新 `ImGuiEditor.apk`，传到手机点开安装即可。
Download the latest `ImGuiEditor.apk` from [Releases](../../releases) and install it.

- 最低版本 / Minimum: **Android 8.0 (API 26)**
- ABI: **arm64-v8a**
- 首次安装需允许「未知来源」/ Allow "install from unknown sources"

---

## 排查闪退 / Troubleshooting Crashes

**中文**

App 会记录自己的启动过程，崩溃时连调用栈一起存下来：

1. 工具栏第二行点 **「日志」** → 内容直接进剪贴板，粘贴发出来就行
2. 或者用文件管理器打开 `Android/data/com.imgui.nativeeditor/files/`
   - `java.log` —— Java 层有没有进来、系统版本、机型、内存页大小
   - `boot.log` —— native 启动痕迹（EGL / ImGui / 字形图集 / 首帧）与崩溃回溯

判断方法：
- 两个文件都没有 → 卡在安装或 `.so` 加载（查 16 KB 页对齐、ABI）
- 只有 `java.log` → 死在 native 入口，`dlopen` 或 `ANativeActivity_onCreate`
- `boot.log` 停在哪一行 → 问题就在那一步之后

**English**

The app logs its own boot sequence and dumps a backtrace on crash:

1. Tap **「日志」** on the toolbar — the dump goes straight to the clipboard
2. Or browse `Android/data/com.imgui.nativeeditor/files/`
   - `java.log` — did the Java layer start; SDK, model, page size
   - `boot.log` — native boot trace (EGL / ImGui / font atlas / first frame) + crash backtrace

How to read it:
- Neither file exists → stuck before native load (check 16 KB alignment / ABI)
- Only `java.log` → died at the native entry point
- `boot.log` stops at line N → the fault is right after that step

## 已知事项 / Known Issues

**中文**

- 系统输入法依赖 Java 壳 Activity，纯 NativeActivity 无法直接唤起系统联想输入法
- 图片组件预览只认 PNG / JPEG / BMP（stb_image），其余格式在导出后由你自己的加载器接手
- 最低建议 Android 版本：API 26（安卓 8.0）
- 预览区字体为内置烘焙图集，极生僻字 / emoji 可能显示为方块

**English**

- Predictive IME relies on a thin Java wrapper Activity; a pure `NativeActivity` cannot summon the system keyboard with word suggestions
- The image widget preview decodes PNG / JPEG / BMP only (stb_image); other formats are left to your own loader after export
- Minimum recommended Android version: API 26 (Android 8.0)
- Preview font is a baked atlas, so very rare glyphs / emoji may render as tofu

---

## 项目结构 / Project Layout

```
ImGuiNativeEditor/
├── src/                    C++ 主程序（main / editor / editor_ui / codegen）
│   └── java/               Java 输入法代理 Activity
├── third_party/
│   ├── imgui/              Dear ImGui 1.91.5 + backends（android / opengl3）
│   └── native_app_glue/    自带 glue，不依赖 NDK sources
├── res/                    应用图标
├── termux/                 手机端打包脚本 + 内置工具 jar
├── aide/                   AIDE / ndk-build 工程（jni/Android.mk）
├── tools/                  构建用 jar 与 aapt2（桌面端）
├── docs/DEVELOPMENT.md     开发笔记与实现细节
└── build.sh                桌面端一键构建
```

---

## 许可证 / License

本项目采用 **MIT License**，详见 [LICENSE](LICENSE)。
This project is licensed under the **MIT License** — see [LICENSE](LICENSE).

依赖 Dear ImGui，遵循其原 MIT 许可。
Depends on [Dear ImGui](https://github.com/ocornut/imgui), also MIT licensed.

---

## 贡献 / Contributing

欢迎提交 Issue、PR，新增组件、修复 bug、优化界面。
Issues and pull requests are welcome — new widgets, bug fixes and UI polish are all appreciated.

提 PR 前请尽量：
- 保持「只需 NDK + JDK，不引入 Gradle / SDK」的构建方式
- 新增控件时同步更新 `kNodeTypes`、存盘键与代码导出（`codegen.cpp`）

---

## 致谢 / Acknowledgements

- [Dear ImGui](https://github.com/ocornut/imgui) — immediate-mode GUI 库
- [android_native_app_glue](https://developer.android.com/ndk) — NDK 原生 Activity 胶水层
- 以及所有提交反馈的朋友
