# ImGui 原生可视化编辑器（Android · 纯 C++ / NativeActivity）

这是一个**在手机上把 ImGui 菜单搭出来、所见即所得、一键导出 C++ 代码**的 App。

和之前的 Java 版最大的区别：**预览区不是画出来的假图，而是真的 Dear ImGui 在渲染**。

- 预览和导出的代码跑在 PC 上，是同一套 ImGui、同一套样式、同一套布局算法 → 不会出现「手机上好看、到电脑变样」。
- 编辑器本身也用 ImGui 写，所以整个 App 只有一份 C++ 代码，不依赖 Android SDK 编译（没 dex、没资源）。

---

## 一、已经编译好的 APK

`dist/ImGuiEditor.apk`（825 KB，arm64-v8a，Android 8.0+）

安装：手机连电脑 `adb install -r dist/ImGuiEditor.apk`，或者把文件发到手机点开安装。

---

## 二、界面与操作

```
┌─────────────────────────────────────────────────────────┐
│ 新建 保存 加载 导出C++ │ 试玩 │ 尺寸 640x400 │ 未保存   │
├────────────┬───────────────────────────┬────────────────┤
│  组件库     │      真实 ImGui 预览       │    属性面板     │
│  文本       │                           │  标签 / 变量名  │
│  按钮       │   点一下就选中             │  尺寸 / 颜色    │
│  复选框     │   框线高亮 + 类型徽标       │  窗口 flag      │
│  滑动条     │                           │  上移下移复制删除│
│  下拉框     │                           │                │
│  窗口       │                           │                │
└────────────┴───────────────────────────┴────────────────┘
│ 状态栏：工作目录 / 控件数 / 试玩标记                        │
└─────────────────────────────────────────────────────────┘
```

### 两种模式（右上角「试玩 / 编辑中」按钮切换）

| 模式 | 预览区行为 |
|---|---|
| **编辑** | 点哪个控件就选中哪个，右侧属性面板立刻出它的参数。控件不响应点击（不会被误触发） |
| **试玩** | 完全真实交互：能点按钮、能拖窗口、能缩放窗口、能开折叠头、能拖滑动条 |

拖动窗口/改变窗口大小后，**新尺寸和位置会回写到节点**，导出代码里就是那个尺寸（双向同步）。

### 常用操作

- 左栏点积木 → 加到画布。**如果当前选中的是窗口 / 折叠头 / 缩进块，新控件会加到容器内部**；否则插在选中控件后面。
- 右侧属性里改标签、尺寸、颜色、flag，预览立刻变。
- 「添加常用中文标签」：一键填 开火 / 自瞄 / 透视 / 速度 / 跳跃 / 距离 / 启用 / 关闭 / 状态 / 设置。
- 「导出 C++」：4 种格式（片段 / 完整示例 / 模块化 .h / 模块化 .cpp），先自检再导出，写到工作目录。

### 导出的文件在哪

```
/storage/emulated/0/Android/data/com.imgui.nativeeditor/files/ImGuiEditor/
├── project.imguiproj          项目文件
└── exports/
    ├── menu_snippet.cpp       贴进现有工程的片段
    ├── menu_demo.cpp         GLFW 单文件示例（能直接编译跑）
    ├── imgui_menu.h          模块化头文件
    └── imgui_menu.cpp        模块化实现
```

---

## 三、撤销 / 重做、图标与输入法

- **撤销 / 重做**：工具栏两个按钮，最多记 60 步。覆盖新增、删除、复制、排序、改标签 / 变量名 / 下拉选项。属性面板里拖数值那种连续微调不进栈，避免拖一下滑块塞几十条记录。
- **启动图标**：`res/` 下五档 mipmap（48/72/96/144/192），深色圆角底 + 蓝青色 ImGui 浮窗，aapt2 编译后打进 APK。
- **输入法**：默认走**手机自带输入法**，中文拼音、手写、语音都能用。工具栏右边有个按钮可在「输入法: 系统 / 内置」之间切。

### 系统输入法是怎么接进来的（这个值得说一下）

`hasCode=false` 的纯 NativeActivity 没有 View，系统输入法提交的文本到不了 native——这是之前只能自绘键盘的根本原因。现在加了一个**极小的 Java 壳** `EditorActivity extends NativeActivity`：

1. 在 `onCreate` 里往 decorView 挂一个 **2×2 像素、全透明**的 `EditText` 当输入代理，放在**右上角**（候选词条贴着它出现，左侧留给 ImGui 的按钮条）。
2. 点 ImGui 里的标签/变量名/选项 → native 线程通过 JNI 调 `bridgeOpen(当前文本, 是否标识符)` → Java 侧 `runOnUiThread` 请求焦点、弹输入法。
3. **输入类型按字段区分**：标签/下拉选项用 `TYPE_CLASS_TEXT + AUTO_CORRECT`，联想词、自动纠错、输入法自带的剪贴板全开；变量名用 `NO_SUGGESTIONS`，免得输入法把 `speed_max` 纠正成别的词。
4. `TextWatcher` 把每次改动写进一个 `volatile String`，native 每帧读它写回节点 → **预览实时跟着变**。
5. 点顶部「完成」或按输入法的完成键 → 提交并落盘；「取消」→ 撤销一步回到原文。

### 剪贴板怎么用

输入代理只有 2×2 像素，**长按是点不中的**，所以别指望系统那个"长按粘贴"气泡。两条路子：

- 顶部条的「粘贴 / 复制」按钮：直接读写系统剪贴板，粘贴后自动把光标移到末尾；变量名字段粘进来会自动滤掉非法字符。
- 输入法键盘自带的剪贴板面板（Gboard、搜狗、讯飞都有），点开就能选历史剪贴内容。

这个壳全靠 **ECJ + d8** 编成 `classes.dex`（两个 jar 由 build.sh 自动下载），依然不需要 Android SDK / Gradle。要是哪天输入法挂不上，`InitJavaBridge` 会打日志，编辑器自动回落内置键盘，不会崩。

## 四、为什么预览能和真实效果一模一样

关键做法是**开两个 ImGui 上下文**：

1. **主上下文** = 编辑器界面（三栏、按钮、属性面板），样式是自定义暗色主题。
2. **预览上下文** = 默认 `StyleColorsDark`，**只负责把你搭的节点树渲染出来**，渲染到一张离屏 FBO 纹理。
3. 编辑器再把这纹理当成一张图片贴到中间预览区。

所以预览里：
- 窗口就是真的 ImGui 窗口（标题栏、折叠、缩放全是真的）；
- 控件间距、圆角、行高、内边距，全部由 ImGui 自己算，不用我抄参数；
- 想加新控件，只要在渲染里加一个 `ImGui::XXX(...)` 就行，不用手绘。

**预览区按「1:1 逻辑像素」渲染**：640×400 的 FBO 就是 PC 上 640×400 的窗口，字体 13px 也就是 PC 上 13px。手机上看到的是把这块画面等比缩放后塞进预览区——所以比例关系和 PC 完全一致，只是整体大小被缩放了。

---

## 五、构建（不需要 Android SDK）

### 为什么不需要 SDK

常规 Android App 要 SDK，是因为要 `aapt2` 编资源、`d8` 编 dex、`apksigner` 签名。这个 App：

- **没有 Java/Kotlin 代码** → `android:hasCode="false"`，不需要 dex，也就不需要 `d8`；
- **没有 res 资源** → 只需要 aapt2 处理一份清单；
- aapt2、apksigner 都是**独立工具包**，可以从 Google Maven / GitHub 直接下载，不必装 SDK。

脚本已经自动处理这些，你只要有 **NDK + JDK**。

### 命令

Windows：

```bat
build.bat
build.bat D:\android-ndk-r27c
```

Linux / macOS：

```bash
chmod +x build.sh
./build.sh
./build.sh /你的/ndk路径
```

产物：`dist/ImGuiEditor.apk`

第一次运行会自动下载并缓存到 `tools/`（已随包附带 aapt2、android.jar、uber-apk-signer，**离线也能构建**）。

想同时打 32 位老设备：

```bash
ABI=all ./build.sh
```

### 需要什么版本

- NDK r21 以上（脚本用 `aarch64-linux-android26-clang++`）
- JDK 8 以上（只用来跑签名工具）
- 系统里有 `curl`、`unzip`、`zip`（Linux/macOS 自带；Windows 版用 PowerShell 和 jar，不需要）

---

## 六、工程结构

```
ImGuiNativeEditor/
├── AndroidManifest.xml         NativeActivity 声明，hasCode=false
├── build.sh / build.bat        一键构建（NDK clang → aapt2 → 签名）
├── CMakeLists.txt              可选，给以后接 Gradle 用
├── tools/                      打包工具（已附带，离线可用）
│   ├── aapt2
│   ├── android.jar
│   └── uber-apk-signer.jar
├── src/
│   ├── main.cpp                EGL 初始化、ImGui 上下文、主循环、中文系统字体
│   ├── editor.h                节点模型 + 编辑器类声明
│   ├── editor.cpp              树操作、项目读写、预览渲染（独立上下文 + FBO）
│   ├── editor_ui.cpp           三栏界面、点选、属性面板、导出弹窗
│   └── codegen.cpp             C++ 代码生成（片段 / 完整示例 / 模块化）
└── third_party/imgui/          Dear ImGui 1.91.5 + 安卓/OpenGL3 后端
```

代码量不大：约 2000 行 C++（不含 ImGui）。

---

## 七、当前限制（说清楚，不装没事）

1. **输入法默认走系统键盘**，任意中文都能打。切到「内置」后只能用自绘键盘（英文全键盘 + 6 页 240 个常用字词），那是 Java 壳失效时的兜底。
2. **输入时代码层面键盘不缩窗口**（`adjustNothing`），键盘直接盖住下半屏。所以「完成 / 取消 / 复制 / 粘贴」固定在屏幕左上角，别去右下找。
3. 输入代理是 2×2 像素看不见的小框，在右上角；候选栏会画在屏幕右上那一片，属于正常现象。
4. **联想词和纠错取决于你装的输入法**。系统拼音、搜狗、讯飞都正常；个别精简输入法只给候选、不做英文纠错。
4. **只编了 arm64**。老 32 位设备要 `ABI=all` 自己再打一次。
5. 已强制横屏（`sensorLandscape`），竖着拿也会自动转成横屏，三栏才放得下。

### 如果启动后黑屏，这样查

连电脑看日志：

```bash
adb logcat -s ImGuiEditor
```

正常启动应该有这几行（顺序出现）：

```
GL: <厂商> | <芯片> | OpenGL ES 3.x
字体图集 1024x1024（字号 32px）
初始化完成，工作目录：...
首帧 DisplaySize = 2400 x 1080
```

- 只有 `尝试初始化（第 N 次）`、没有 `GL:` → EGL 没建起来，看紧跟的错误码 `0x%04x`
- 有 `GL:` 但停在字体那行 → 图集太大，日志里会打「图集超过 2048，缩小字号重试」
- 全都没有、进程直接退出 → `.so` 没加载成功，多半是 ABI 不匹配（这台机器不是 arm64）

---

## 八、下一步可以加的东西

优先级从高到低：

1. **更多控件**：`DragFloat`、`InputInt`、`RadioButton`、`Table`、`TreeNode`、`TabBar`。
3. **预览可缩放/可平移**：现在只有 fit 显示，加「1:1 / 2:1」和拖动平移。
4. **样式编辑器**：直接调 `ImGuiStyle`（圆角、间距、配色），导出时一起输出。
5. **导入 C++ 反向解析**：把现成菜单代码读成节点树。
6. **Java 壳 + SAF**：真正的中文输入、系统文件选择器导出、剪贴板复制。

## 九、想用 Gradle / Android Studio 构建（可选，需要完整 SDK）

平时 `build.sh` 就够了，这一节是给「想进 Android Studio 正经开发」准备的。
**前提**:JDK 17 + Android SDK(platform-34、build-tools-34、cmake 3.22.1)+ NDK 27.2.12479018。
只有 NDK 没有 SDK 的机器上请继续用 build.sh。

### 目录约定

- **根目录本身就是 app 模块**，没有 `app/` 子目录。`build.gradle` + `settings.gradle` 都在根上。
- 这样 `CMakeLists.txt`、`src/`、`res/` 的相对路径一个字都不用改，build.sh 和 gradle 共用同一套源码。
- `sourceSets` 里已经把 `manifest / java / res` 重定向到现有位置。

### 三条命令

```bash
# 首次（本机已有 gradle 时）生成 wrapper
gradle wrapper --gradle-version 8.9

./gradlew assembleDebug     # 产物：build-gradle/outputs/apk/debug/
./gradlew installDebug      # 直接装到连着的设备
```

Android Studio 里直接 Open 根目录，Sync 完就能跑。

### 三个必须知道的坑（都已在配置里处理）

1. **`buildDir` 改成了 `build-gradle`**。build.sh 用的是 `build/`，gradle 默认也叫 `build/`，不改名两条链路会互相删中间产物。
2. **`AndroidManifest.xml` 里没有 `package` 了**。AGP 8 起 manifest 带 package 会直接报错，包名改由 `namespace` 提供给 gradle；`build.sh` 那一侧用 `sed` 现生成一份临时清单再交给 aapt2。
3. **`ndkVersion '27.2.12479018'`** 要改成你本机 `sdk/ndk/` 下的目录名，否则报 NDK not found。

### 两条链路的产物对比

| | build.sh | gradle |
|---|---|---|
| 签名 | uber-apk-signer（v1+v2+v3） | debug keystore |
| 压缩 | so 解压安装 | 同上（`useLegacyPackaging=true`） |
| 体积 | ~937 KB | 相近，可能略大（带 debug 信息） |
| 编译 | NDK clang 直接调 | CMake + AGP |

## 十、控件从 21 种扩到 31 种 + 界面增强

### 新增的 6 个控件

| 控件 | 导出的 API | 说明 |
|---|---|---|
| 拖拽数值 | `DragFloat` | 带步长，拖一下按步长走 |
| 整数输入 | `InputInt` | 带步进，另有 ◀▶ 按钮 |
| 单选组 | `RadioButton` | 选项写在「下拉选项」里，逗号分隔，自动 SameLine |
| 表格 | `BeginTable/EndTable` | 列数可调，子控件按顺序铺进单元格 |
| 树节点 | `TreeNode/TreePop` | 折叠状态会跟着预览走 |
| 标签页 | `BeginTabBar/TabItem` | 每个子节点的名字就是标签页名，新建时自带两页 |

容器都能继续往里塞东西：选中表格/树/标签页再加控件就进去了。标签页头本身也能点选，空页不会变成死区。

### 10 个新控件（21 → 31）

| 控件 | 导出的 API | 说明 |
|---|---|---|
| 进度条 | `ProgressBar` | 0..1 的 `sliderValue`，宽度可调 |
| 段落文本 | `PushTextWrapPos + TextUnformatted` | 长文本自动折行 |
| 浮点输入 | `InputFloat` | 步长可调 |
| 整数滑块 | `SliderInt` | 更顺手，不用输小数 |
| 整数拖拽 | `DragInt` | 拖一下按 1 走 |
| 可选行 | `Selectable` | 列表里的裸条目 |
| 列表框 | `BeginListBox / EndListBox` | 选项逗号分隔，高宽可调 |
| 折线图 | `PlotLines` | 数据点数 6..64，内置正弦曲线 |
| 子区域 | `BeginChild / EndChild` | 带背景的滚动区，可继续往里加控件 |
| 分组 | `BeginGroup / EndGroup` | 逻辑打包，导出的代码会自动算宽度 |

十种新控件的默认值、类型表、属性面板、代码生成（`Snippet` / `ModuleSource` / `KindOf` / struct 初值 / `kItems` 数组）全部对齐，和旧控件一个待遇。

### 界面增强

- **组件库搜索**：顶部一个筛选框，按中文名或 API 名（比如打 `drag` 能搜到拖拽数值）过滤，分组会跟着收起来。搜索同样走系统输入法，因为 ImGui 的 InputText 在手机上打不进字。
- **组件库分四组**：`1 · 文本与显示`（9）/ `2 · 数值与输入`（11）/ `3 · 布局与容器`（8）/ `4 · 装饰与排版`（3），宽屏自动两列网格，31 种也不用滚动找。
- **预览可缩放平移**：工具栏 `－ / ＋ / 复位`，双指不折腾，直接拖动预览就是平移。轻点仍然选中控件，拖动超过 8px 判定为平移，不会误改选择。放大到 400% 也只是放大显示，FBO 仍是 1:1 逻辑像素，所以 1:1 那档才是真实观感。
- **光标**：正在输入的框里有真竖线光标（点击可直接定位插入点），顶部条上也有一根，能看出"现在在打字"。
- **样式面板**：工具栏「样式」打开的独立窗口，能调 5 个圆角、4 个间距、5 个配色。全部**只作用于预览和导出**，编辑器自己的界面不动 —— 不然调着调着连自己都不好点。导出 C++ 时会带一段 `if (!styled) { styled = true; ... }` 的样式初始化。

### 导入 C++ 代码

工具栏「导入」→ 从剪贴板读代码 → 解析成节点树，替换当前画布（可撤销）。

认得的标准写法：`Begin/End`、`Text/TextUnformatted/TextWrapped/TextColored`、`BulletText`、`Button/SmallButton`、`Checkbox`、`Selectable`、`SliderFloat/SliderInt`、`DragFloat/DragInt`、`InputInt/InputFloat`、`InputText`、`Combo`、`BeginListBox/EndListBox`（里面的 `Selectable` 会自动收成选项）、`RadioButton`（同变量的连续几条会自动合并成一组）、`ProgressBar`、`PlotLines/PlotHistogram`、`ColorEdit3/4`、`Separator`、`Spacing`、`SameLine`、`CollapsingHeader`、`TreeNode`、`BeginTable/EndTable`、`BeginTabBar/BeginTabItem`、`BeginChild/EndChild`、`BeginGroup/EndGroup`。

认不出的行直接跳过，不会瞎猜；一行都认不出时会提示"没解析出控件"而不是清空你的画布。

### 十一点五、沉浸模式 / 试玩锁画布 / 真光标

**沉浸模式**：`EditorActivity` 在 `onCreate` / `onResume` / `onWindowFocusChanged` 三个时机调 `goImmersive()`，把状态栏和导航栏一起藏掉。API 30 以上额外用反射调 `setDecorFitsSystemWindows(false)` 和 `WindowInsetsController`（编译用的 android.jar 是 API 16，没有这些类，所以只能反射；`IMMERSIVE_STICKY` 这些常量同样写成了字面量）。从后台切回来、或者键盘收起后系统栏会冒出来，`onWindowFocusChanged` 会再按回去。

**试玩锁画布**：试玩模式下预览不再响应平移，所有触摸都给到 ImGui 里的控件。想拖 ImGui 窗口，直接在预览里按住拖就行——那已经不是平移，而是窗口自己在动。编辑模式才是「拖动＝平移」。

**真光标**：顶部输入条现在显示当前文本本体，插入点处有一根 2px 闪烁竖线。

- 点文本框任意位置，光标跳到最近的字缝（不会停在半个汉字中间）。
- `◀ ▶` 逐字移动，`⌫` 在光标处删一个字，`全选` 把光标推到末尾。
- 「粘贴」是**插在光标处**，不是往后接。
- 输入法上屏、纠错、删字之后，用「公共前缀 + 公共后缀」反推插入点，光标不会乱跳。

## 十二、字体与字形（「?」和黑方块的根治）

根因只有一条：`GetGlyphRangesChineseSimplifiedCommon()` 只烘 2500 个常用字，其余全是方块。ImGui 1.91 又是静态图集，不能运行时补字形。

现在改成三层：

1. **常用字打底** + `ImFontGlyphRangesBuilder::AddText()` 把项目里实际出现的字（控件标签、变量名、选项、文本内容）、内置键盘候选字、界面固定文案全部显式烘进去。
2. **缺字自动重建**：每帧比对项目文字和覆盖位图，发现缺字就攒 0.6 秒（连续敲 10 个生僻字只重建 1 次），然后重建图集并重新上传纹理。重建在 `NewFrame()` 之前做，不会留下悬空字体指针。
3. **自选字体**：工具栏「字体」→「选择本地字体…」走系统文件选择器（`ACTION_GET_CONTENT`），把 `content://` 拷进私有目录再交给 ImGui。路径记在 `工程目录/fontpath.txt`，下次启动自动加载。

另外加了**真字体校验**：图集里请求了字形不等于字体文件里真有这个字形。重建后用 `ImFont::FindGlyph()` 逐个核对，缺的列进「字体文件里缺 N 个字形」；同时用「中文测试标签按钮」这组哨兵字判断自选字体含不含中文——不含就自动换回系统字体并提示，避免选了个英文字体导致满屏方块。

字体面板里能看到：当前字体路径、字号、图集尺寸、已烘字符数、重建次数、缺字列表。

## 十二、组件扩到 52 种 + 效果属性

### 新增 21 种

| 分组 | 新增 |
|---|---|
| 文本与显示 | 灰字说明 `TextDisabled`、标签文本 `LabelText`、图片 `Image` |
| 按钮与交互 | 图片按钮 `ImageButton`、箭头按钮 `ArrowButton`、隐形按钮 `InvisibleButton`、颜色块 `ColorButton`、标志复选 `CheckboxFlags`、菜单项 `MenuItem` |
| 数值与输入 | 二维 / 三维 / 四维数值（`DragFloat2/3/4`、`SliderFloat2/3/4`、`InputFloat2/3/4` 三形态合一）、角度滑块 `SliderAngle`、多行输入 `InputTextMultiline`、提示输入 `InputTextWithHint` |
| 布局与容器 | 菜单栏 `BeginMenuBar`、菜单 `BeginMenu` |
| 装饰与排版 | 代码行（任意 ImGui 调用）、占位块 `Dummy`、换行 `NewLine`、对齐文本 `AlignTextToFramePadding` |

- **颜色控件合成一个**：`ColorEdit3 / ColorEdit4 / ColorPicker3 / ColorPicker4` 用「形态」下拉切换，不再占四个按钮。
- **折线图可切换直方图**：同一个节点，形态里选 `PlotLines` 或 `PlotHistogram`。
- **代码行**：状态查询（`IsItemHovered`）、拖放（`BeginDragDropSource`）、弹窗（`BeginPopupModal`）、`SetNextItemWidth` 这类没法做成静态节点的 API，直接写一行 C++，导出原样带缩进输出——不用为每个 API 单独造控件。
- **图片**：预览画的是网格占位块（手机上没有纹理可选），导出时自动在函数开头声明 `ImTextureID tex`，你换成自己的纹理即可编译。

### 效果属性（每个控件都有）

- **置灰禁用**：`BeginDisabled()` 包住，导出一致。
- **悬停提示**：导出 `SetItemTooltip("...")`，走系统输入法打字。
- **窗口**：可关闭（导出带 `bool winOpen_x`）、背景不透明度（`SetNextWindowBgAlpha`）、锁定位置、隐藏滚动条、按内容自动收缩。
- **子区域**：背景不透明度（`PushStyleColor(ImGuiCol_ChildBg, ...)`）。

### 界面

- 组件库分五组：`1 · 文本与显示`(9)、`2 · 按钮与交互`(9)、`3 · 数值与输入`(17)、`4 · 布局与容器`(10)、`5 · 装饰与排版`(7)，宽屏两列网格 + 搜索框。
- 组件库和属性面板的**滚动条加宽到约一个行高**（原来太细，手指点不中）。
- 去掉状态栏里「没选文件，字体不变」这条噪音提示（取消选字体时不再弹任何东西）。
- 加了菜单栏会自动把它挪到窗口第一位——不然 `BeginMenuBar()` 画不出来。

导出的三段代码（片段 / 完整示例 / 模块化 h+cpp）都用 `g++ -fsyntax-only -DIMGUI_DISABLE_OBSOLETE_FUNCTIONS` 对着 imgui 1.91.5 头文件校验过。
