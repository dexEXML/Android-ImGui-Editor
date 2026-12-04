// editor.h —— ImGui 原生可视化编辑器 · 数据模型与编辑器主体
#pragma once

#include "imgui.h"
#include <cmath>
#include <map>
#include <string>
#include <vector>

// ----------------------------- 节点类型 -----------------------------
enum NodeType {
    NODE_WINDOW = 0,
    NODE_TEXT,
    NODE_TEXT_COLORED,
    NODE_BULLET,
    NODE_BUTTON,
    NODE_CHECKBOX,
    NODE_SLIDER,
    NODE_INPUTTEXT,
    NODE_COMBO,
    NODE_COLOREDIT3,
    NODE_SEPARATOR,
    NODE_SPACING,
    NODE_SAME_LINE,
    NODE_HEADER,
    NODE_INDENT,
    NODE_DRAGFLOAT,   // DragFloat
    NODE_INPUTINT,    // InputInt
    NODE_RADIO,       // 一组 RadioButton
    NODE_TABLE,       // 容器：表格，按列铺子控件
    NODE_TREE,        // 容器：TreeNode
    NODE_TABBAR,      // 容器：每个子节点是一个标签页
    NODE_PROGRESSBAR, // ProgressBar
    NODE_TEXTWRAP,    // TextWrapped：自动换行的段落
    NODE_INPUTFLOAT,  // InputFloat
    NODE_SLIDERINT,   // SliderInt
    NODE_DRAGINT,     // DragInt
    NODE_SELECTABLE,  // Selectable：可高亮的行
    NODE_LISTBOX,     // BeginListBox / EndListBox
    NODE_PLOTLINES,   // PlotLines：折线图
    NODE_CHILD,       // 容器：BeginChild / EndChild（带边框）
    NODE_GROUP,       // 容器：BeginGroup / EndGroup（无边框）

    // ---- 第二轮扩充（追加在末尾，旧工程文件的 type 编号不受影响）----
    NODE_TEXT_DISABLED,   // TextDisabled
    NODE_LABEL_TEXT,      // LabelText（左标签 + 右值）
    NODE_IMAGE,           // Image
    NODE_IMAGE_BUTTON,    // ImageButton
    NODE_ARROW_BUTTON,    // ArrowButton（方向由 aux 决定）
    NODE_INVISIBLE_BTN,   // InvisibleButton
    NODE_COLOR_BUTTON,    // ColorButton
    NODE_CHECKBOX_FLAGS,  // CheckboxFlags（第 aux 位）
    NODE_MENU_BAR,        // 容器：BeginMenuBar / EndMenuBar
    NODE_MENU,            // 容器：BeginMenu / EndMenu
    NODE_MENU_ITEM,       // MenuItem
    NODE_INPUTTEXT_ML,    // InputTextMultiline
    NODE_INPUTTEXT_HINT,  // InputTextWithHint
    NODE_NUM2,            // 2 分量数值：Drag/Slider/InputFloat2（aux 选形态）
    NODE_NUM3,            // 3 分量数值
    NODE_NUM4,            // 4 分量数值
    NODE_SLIDER_ANGLE,    // SliderAngle
    NODE_CODE,            // 代码行：原样输出的任意 ImGui 调用
    NODE_DUMMY,           // Dummy（占位块）
    NODE_NEWLINE,         // NewLine
    NODE_ALIGN_TEXT,      // AlignTextToFramePadding
    NODE_COMPOSITE,       // 组合控件：把若干节点打包，导出成独立函数
    NODE_TYPE_COUNT
};

struct NodeTypeInfo {
    const char* name;      // 面板显示名
    const char* api;       // 对应的 ImGui API
    bool container;        // 能否放入子控件
    bool stateful;         // 是否需要状态变量
};

extern const NodeTypeInfo kNodeTypes[NODE_TYPE_COUNT];

// ----------------------------- 变量 -----------------------------
// 用户显式声明的状态变量。控件通过 bindVarName 绑到它，
// 导出时用的就是这个变量的名字和初值（而不是从 label 反推的名字）。
enum VarKindDecl {
    VARD_BOOL = 0,
    VARD_INT,
    VARD_FLOAT,
    VARD_TEXT,
    VARD_VEC2,
    VARD_VEC3,
    VARD_VEC4,
};

struct VarDecl {
    std::string name = "var1";
    int kind = VARD_FLOAT;
    bool b = false;
    int i = 0;
    float f = 0.0f;
    std::string s;
    float v[4] = {0.0f, 0.0f, 0.0f, 0.0f};
};

const char* VarKindName(int kind);          // "bool" / "int" / ...
int VarKindFromNodeType(int nodeType);      // 控件需要什么类型的变量（-1 = 不需要）
bool VarKindCompatible(int declKind, int nodeKind);

// ----------------------------- 节点 -----------------------------
struct Node {
    int id = 0;                         // 稳定 id，生成 ##id 后缀避免重名冲突
    int type = NODE_TEXT;

    std::string label = "文本";          // 显示文本
    std::string varName;                // 状态变量名（可空）

    // 各类控件的运行时状态：预览、导出共用同一份，天然一致
    bool boolValue = false;
    float sliderMin = 0.0f;
    float sliderMax = 10.0f;
    float sliderValue = 5.0f;
    int comboIndex = 0;
    std::string comboItems = "选项1,选项2,选项3";

    // DragFloat 步长 / InputInt 步进、InputInt 的整数值、Table 列数
    float step = 1.0f;
    int intValue = 0;
    int cols = 2;
    char textBuf[192] = "";

    // 外观
    float width = 260.0f;
    float height = 60.0f;
    float posX = 40.0f;
    float posY = 40.0f;
    ImU32 color = IM_COL32(76, 139, 245, 255);

    // 窗口 flag
    bool noTitleBar = false;
    bool noResize = false;
    bool noCollapse = false;

    // ---- 效果类属性 ----
    bool closable = false;       // 窗口右上角带关闭按钮（预览里点了会自动恢复，导出带状态变量）
    bool noMove = false;         // 锁定位置
    bool noScrollbar = false;    // 不显示滚动条
    bool autoResize = false;     // 自动按内容收缩
    bool disabled = false;       // 整体置灰（BeginDisabled 包裹），导出一致
    float alpha = 1.0f;          // 背景不透明度 0..1（窗口 / 子区域）
    int aux = 0;                 // 形态变体：0=默认，含义随控件类型而定
    float vec[4] = {0.0f, 0.0f, 0.0f, 0.0f};   // 多分量数值
    std::string tip;             // 悬停提示（导出 SetItemTooltip）
    std::string extra;           // 第二文本：LabelText 的值 / InputText 的提示 / 代码行正文
    std::string bindVarName;     // 绑定的变量名（空 = 不绑定，导出时按 label 自动生成）

    // 容器内子项的排列方式：0=垂直（ImGui 默认） 1=水平 2=网格（每行 cols 个）
    int layout = 0;

    // ---- 交互绑定（点这个控件干什么）----
    // 0=无 1=切到场景 2=变量 +1 3=变量 -1 4=切换目标窗口可见 5=弹提示
    int actType = 0;
    std::string actArg;          // 场景名 / 变量名 / 窗口名 / 提示文本

    // ---- 每控件样式覆盖（位掩码，0=全走全局样式）----
    // bit0 文字颜色 bit1 字号 bit2 内边距 bit3 圆角
    int styleFlags = 0;
    ImU32 styleTextColor = IM_COL32(232, 232, 235, 255);
    float styleFontSize = 0.0f;          // 0 = 不缩放
    float stylePadX = 6.0f;
    float stylePadY = 4.0f;
    float styleRounding = 4.0f;

    // ---- 锚点（只在有边界的父容器里生效）：0=跟流式
    // 1=左上 2=上中 3=右上 4=左中 5=居中 6=右中 7=左下 8=下中 9=右下
    int anchor = 0;

    // 内部标记
    bool applySizeOnce = true;           // 属性面板改过尺寸 → 预览里强制套用一次
    bool collapsed = false;              // 折叠头在预览里的展开状态

    std::vector<Node> children;
};

// ----------------------------- 工具函数 -----------------------------
// 工程素材（assets 目录里的图片等）
// 素材纹理缓存（按文件名，GL 纹理 id）
struct AssetTex {
    unsigned int tex = 0;
    int w = 0;
    int h = 0;
};

struct AssetInfo {
    std::string name;
    long size = 0;
    int w = 0;
    int h = 0;
    bool image = false;
};

// 一个场景 = 一棵节点树。工程可以有多页界面（主菜单 / 设置页 …）
struct Scene {
    std::string name = "场景 1";
    std::vector<Node> roots;
};

Node* FindNode(std::vector<Node>& list, int id);
const Node* FindNode(const std::vector<Node>& list, int id);
std::vector<Node>* FindSiblings(std::vector<Node>& roots, int id);
bool BuildPath(const std::vector<Node>& roots, int id, std::vector<const Node*>* out);
void RemoveNode(std::vector<Node>& roots, int id);
bool MoveNodeWithinSiblings(std::vector<Node>& roots, int id, int dir);   // dir=-1 上移 +1 下移
Node CloneNodeWithNewIds(const Node& src, int* nextId);
void CollectStatefulNodes(std::vector<Node*>& out, std::vector<Node>& roots);

// ----------------------------- 可编辑样式 -----------------------------
// 只作用于「预览」和「导出代码」，编辑器自己的界面保持不变（否则调着调着手感就乱了）
struct EditorStyle {
    float windowRounding = 4.0f;
    float frameRounding = 4.0f;
    float childRounding = 3.0f;
    float tabRounding = 3.0f;
    float popupRounding = 4.0f;
    float itemSpacingX = 8.0f;
    float itemSpacingY = 6.0f;
    float windowPaddingX = 8.0f;
    float windowPaddingY = 8.0f;
    ImVec4 windowBg = ImVec4(0.09f, 0.09f, 0.11f, 1.0f);
    ImVec4 childBg = ImVec4(0.12f, 0.12f, 0.14f, 1.0f);
    ImVec4 text = ImVec4(0.95f, 0.95f, 0.96f, 1.0f);
    ImVec4 border = ImVec4(0.30f, 0.32f, 0.36f, 1.0f);
    ImVec4 accent = ImVec4(0.26f, 0.59f, 0.98f, 1.0f);
};

// ----------------------- 系统输入法桥（实现在 main.cpp）----------------------
// Java 壳 EditorActivity 里塞了一个透明 EditText 当输入代理，
// 系统输入法（含中文拼音）上屏的文本通过这几个函数拿回来。
// 没有 Java 壳时（旧包）全部空转，编辑器自动回落到内置键盘。
bool JavaInputAvailable();
void JavaInputOpen(const char* initial, bool isIdentifier);   // isIdentifier=true 关联想/纠错
void JavaInputClose(bool commit);
bool JavaInputTakeCommit();
std::string JavaInputLive();
std::string JavaInputPaste();                 // 读系统剪贴板
void JavaInputCopy(const char* text);         // 写系统剪贴板
void JavaInputSetText(const char* text);      // 粘贴后把合并结果写回输入框
// 代码输入：复用同一个透明代理，只切成多行（和改组件名走同一条通路）
void JavaCodeOpen(const char* text);           // 打开并把文本灌进代理
void JavaCodeEnd();                            // 收工，代理切回单行

// ----------------------------- 字体 -----------------------------
// 加载中文字体（自选字体优先，其次系统候选链，最后内置字体）
void LoadEditorFont(ImGuiIO& io, int fontPx);

// 字形覆盖（只烘项目里真实出现的字，缺字自动重建图集）
std::string FontStatusLine();                                          // 给 UI 看的一行摘要
int FontMissingCount(const std::string& text);                         // 这段文本里有多少字没被覆盖
std::string FontMissingSample(const std::string& text, int maxCount);  // 挑几个缺字出来展示
void RequestFontRebuild();                                             // 手动重建
void OpenFontPicker();                                                 // 弹系统文件选择器
std::string CurrentCustomFontPath();                                   // 当前自选字体路径（空 = 内置）
void OpenImagePicker();                                                // 弹图片选择器（资源管理）
std::string TakePickedImage();                                         // 取回已拷贝进 assets 的图片路径
void ClearCustomFont();                                                // 清掉自选字体，回系统字体

// ----------------------------- 代码生成 -----------------------------
namespace codegen {
int StateVarCount(const std::vector<Node>& roots);
std::vector<std::string> Validate(const std::vector<Node>& roots,
                                  const std::vector<VarDecl>* decls = nullptr);
std::string Snippet(const std::vector<Node>& roots, const EditorStyle* st = nullptr,
                    const std::vector<VarDecl>* decls = nullptr);
std::string FullDemo(const std::vector<Node>& roots, const EditorStyle* st = nullptr,
                     const std::vector<VarDecl>* decls = nullptr);
std::string ModuleHeader(const std::vector<Node>& roots,
                         const std::vector<VarDecl>* decls = nullptr,
                         const EditorStyle* st = nullptr);
std::string ModuleSource(const std::vector<Node>& roots,
                         const std::vector<VarDecl>* decls = nullptr,
                         const EditorStyle* st = nullptr);
std::string StyleCode(const EditorStyle& st);
}

// ----------------------------- 编辑器 -----------------------------
class Editor {
public:
    Editor();
    ~Editor();

    // 生命周期（由 main 在 GL 就绪后调用）
    void InitGL(int fontPx, float uiScale);
    void ShutdownGL();

    // 每帧：先渲染真实 ImGui 预览到 FBO，再画编辑器界面（当前上下文必须是主上下文）
    void Draw(float dt);

    // 预览逻辑分辨率（1:1 逻辑像素，就是 PC 上真实呈现的大小关系）
    void SetPreviewSize(int w, int h);

    // 项目
    // 字形覆盖：把所有「会显示出来的文字」汇总成一段字符串，交给 main 判断缺字
    void CollectTextChars(std::string& out) const;

    // 字体面板 / 状态提示
    void NotifyFontChanged(const char* msg);
    void DrawFontPopup();

    void NewProject();
    bool SaveProject(std::string* err);
    bool LoadProject(std::string* err);

    // 导出目录（externalDataPath/files）
    void SetWorkDir(const std::string& dir) { workDir_ = dir; }
    const std::string& workDir() const { return workDir_; }

private:
    // ---- 预览（独立 ImGui 上下文 + FBO，保证预览就是真实 ImGui 渲染）----
    void EnsurePreviewTarget(int w, int h);
    void RenderPreviewPass(float dt);
    void RenderNodesIntoPreview(std::vector<Node>& list);
    void RenderChildList(const Node& n);   // 按 n.layout 排子项（垂直 / 水平 / 网格）
    void RenderOneNode(Node& n);
    void RunNodeAction(Node& n);        // 执行节点绑定的交互动作（试玩/preview 内）
    const std::vector<Node>* renderParent_ = nullptr;   // 当前在渲染哪个列表（智能参考线用）

    // ---- 编辑器界面 ----
    void DrawEditorUI();
    void DrawToolbar();
    void DrawPalettePanel();
    void DrawPreviewPanel();
    void DrawPropertyPanel();
    void DrawStatusBar();
    void DrawExportPopup();
    void DrawVirtualKeyboard();
    void DrawStylePopup();
    void ApplyThemePreset(int idx);    // 0..4 内置主题
    void SaveThemes();                 // 存三个自定义槽
    void LoadThemes();
    EditorStyle themes_[3];
    bool themeSet_[3] = {false, false, false};
    void ApplyPreviewStyle();
    void DrawImportPopup();
    void DrawHistoryPanel();       // 撤销历史（可跳回任意一步）
    void RestoreSnapshot(int idx); // 跳到某一步
    bool showHistory_ = false;
    void SaveUndoStack();          // 撤销栈落盘（退出不丢）
    void LoadUndoStack();
    void DrawCodePanel();          // 实时 C++ 代码（系统输入法编辑 + 回灌画布/试玩）
    void ExportBuildFiles();       // 导出 CMakeLists.txt + 构建说明
    void OpenCodeInput();          // 进入代码输入（sysTarget_ = 7）
    void DrawCodeInputBar();       // 顶部代码输入条（多行实时预览 + 完成/取消）
    void DrawVarsPopup();          // 变量表
    void DrawTreePanel();          // 层级树（组件库同栏切换）
    void DrawVarMonitor();         // 变量监视器（预览里看实时值）
    void DrawScenePopup();         // 场景管理（多页界面）
    void DrawAssetsPopup();        // 素材管理（assets 目录）
    void DrawTemplatePopup();      // 常见界面模板（登录框 / 设置页 / 工具栏 / 弹窗）
    void DrawAnimDemo();           // 动画演示（淡入淡出 / 滑动展开 / 折叠头过渡）
    int WrapSelectionAsComposite();   // 把选中的节点打包成组合控件，返回新节点 id
    void UnwrapComposite(int id);     // 解散组合：子项放回转回普通节点
    bool showAnim_ = false;
    void AddTemplate(int which);
    void DrawStatsOverlay(ImVec2 imMin, ImVec2 imSize);   // 预览右上角性能统计
    void CountStats(const std::vector<Node>& list, int depth,
                    int* nodes, int* containers, int* maxDepth) const;
    void ScanAssets();
    void DeleteAsset(const std::string& name);
    int BindAssetToSelected(const std::string& name);
    unsigned int GetAssetTexture(const std::string& name);   // 惰性加载，失败返回 0
    void ReleaseAssetTextures();
    std::string assetsDir() const {
        return workDir_.empty() ? std::string() : workDir_ + "/assets";
    }

    // ---- 多场景 ----
    void SyncScene();              // 把 roots_ 写回当前场景槽
    void SwitchScene(int idx);
    void NewScene();
    void DeleteScene(int idx);

    // ---- 变量 ----
    VarDecl* FindVar(const std::string& name);
    int NewVar(int kind);          // 建一个变量，返回索引
    void EnsureBoundVars();        // 绑定名失效时自动清理

    // ---- 文本输入（系统输入法优先，内置键盘兜底）----
    void OpenInput(int target, Node* n);   // 0=标签 1=变量名 2=下拉选项
    void SyncSystemInput();                // 每帧把系统键盘里的文本同步进节点
    void DrawSystemInputBar();             // 屏幕顶部的「正在编辑」提示条

    // ---- 交互 ----
    void AddNode(int type);
    void SelectNode(int id);
    void ToggleSelect(int id);         // 多选：加入 / 移出选中集
    bool HasMulti() const { return multiSel_ && selIds_.size() >= 2; }
    void DeleteSelectedBatch();
    void DuplicateSelectedBatch();
    int BindSelectedToVar(const std::string& varName);   // 返回成功绑定的个数

    // ---- 对齐 / 布局 ----
    void AlignSameWidth();
    void AlignSameHeight();
    void AlignSameSize();
    void AlignCenterH();
    void AlignCenterV();
    void DistributeV();
    float SnapValue(float v) const {
        return gridSnap_ ? (roundf(v / gridSize_) * gridSize_) : v;
    }
    void MoveSelected(int delta);
    void DuplicateSelected();
    void DeleteSelected();
    void ExportToFile(int kind);

    // ---- 撤销 / 重做 ----
    struct Snapshot {
        std::vector<Node> roots;
        std::vector<VarDecl> vars;
        std::vector<Scene> scenes;
        int activeScene = 0;
        int selectedId;
        int nextId;
    };
    void PushUndo();
    void DoUndo();
    void DoRedo();

    Node* Selected();
    void TouchProject() { dirty_ = true; previewDirty_ = true; }

    // ---- 状态 ----
    std::vector<Node> roots_;
    std::vector<Scene> scenes_;      // 多场景：scenes_[activeScene_].roots 是 roots_ 的镜像
    int activeScene_ = 0;
    bool showScenes_ = false;
    bool showAssets_ = false;
    bool showTemplates_ = false;
    bool showStats_ = false;
    std::vector<AssetInfo> assets_;
    std::map<std::string, AssetTex> texCache_;
    int nameEditWhat_ = 0;           // 名字编辑对象：0 = 变量，1 = 场景名
    std::vector<VarDecl> vars_;
    int paletteTab_ = 0;             // 0 = 组件库 1 = 层级树
    bool showVars_ = false;
    std::vector<int> selIds_;        // 多选集合（多选模式才有内容）
    bool multiSel_ = false;          // 多选模式开关
    bool gridSnap_ = false;          // 网格对齐
    float gridSize_ = 8.0f;
    int snapApplyId_ = -1;           // 松手后需要强制套一次对齐位置的窗口
    bool uiEnglish_ = false;         // 界面语言：false = 中文，true = English
    bool showInspector_ = false;     // 预览上叠控件名与尺寸
    bool showVarMonitor_ = false;    // 预览时看变量实时值
    int varEditIdx_ = -1;            // 变量表里正在改名的行
    int selectedId_ = -1;
    int nextId_ = 1;
    bool playMode_ = false;          // 试玩模式：预览里可以真的点按钮、拖窗口
    bool dirty_ = false;

    std::string workDir_;
    std::string status_;
    float statusTime_ = 0.0f;

    // 导出弹窗
    bool showExport_ = false;
    int exportKind_ = 0;
    std::string exportText_;
    std::string exportPath_;

    // 预览目标
    ImGuiContext* previewCtx_ = nullptr;
    // 脏标记 + 降频：静态场景不重画预览，省电也不烫手
    bool previewDirty_ = true;
    double previewLastMs_ = 0.0;
    unsigned int previewFbo_ = 0;
    unsigned int previewTex_ = 0;
    int previewW_ = 0;
    int previewH_ = 0;
    int wantPreviewW_ = 0;
    int wantPreviewH_ = 0;

    // 预览里的鼠标（由编辑器的预览区转发）
    ImVec2 previewMouse_ = ImVec2(-1000000.0f, -1000000.0f);
    bool previewMouseDown_ = false;

    // 预览点选矩形（每次预览渲染时收集）
    struct PickRect {
        int id;
        ImVec2 min;
        ImVec2 max;
    };
    std::vector<PickRect> pickRects_;

    float fontPx_ = 28.0f;
    float uiScale_ = 1.0f;

    // 撤销 / 重做栈
    std::vector<Snapshot> undoStack_;
    std::vector<Snapshot> redoStack_;

    // 预览缩放 / 平移
    float previewZoom_ = 1.0f;
    float previewPanX_ = 0.0f;
    float previewPanY_ = 0.0f;

    // 组件库搜索词（也走系统输入法，target = 3）
    std::string paletteFilter_;

    // 样式编辑器
    EditorStyle style_;
    bool showStyle_ = false;

    // 字体面板
    bool showFont_ = false;

    // 导入 C++ 代码（反向解析）
    bool showImport_ = false;
    std::string importText_;

    // 实时 C++ 代码面板
    bool showCode_ = false;
    std::string treeFilter_;    // 层级树搜索词（sysTarget_ = 9）
    int actEditNode_ = -1;      // 正在编辑哪个节点的「动作目标」文本（sysTarget_=7 时用）
    std::string codeText_;      // 当前显示的源码
    bool codeFollow_ = true;    // 跟随界面自动重新生成（用户手改后自动关掉）
    bool codeTouched_ = false;  // 手动编辑过，不再自动覆盖

    // 输入方式：0 = 系统输入法（走 Java 壳，任意中文都能打） 1 = 内置自绘键盘（兜底）
    int kbMode_ = 0;
    int sysTarget_ = -1;        // >=0 表示系统键盘正在编辑某个字段
    int sysNodeId_ = -1;
    std::string sysBackup_;     // 编辑前的原文，取消时回滚
    int sysCaret_ = 0;          // 输入条里插入点的位置（UTF-8 字节偏移，永远停在字符边界）
    std::string sysLastLive_;   // 上一帧的输入框内容，用「公共前缀/后缀」反推插入点

    // 内置自绘键盘（Java 壳不可用时的兜底）
    bool kbOpen_ = false;
    int kbTarget_ = 0;          // 0=标签 1=变量名 2=下拉选项
    int kbNodeId_ = -1;
    std::string kbText_;
    bool kbShift_ = false;
    bool kbHanTab_ = false;     // false=英文/符号 true=汉字
    int kbPage_ = 0;

    // 属性面板输入缓冲（切换选中节点时重新填充）
    int bufOwner_ = -1;
};
