// editor_ui.cpp —— 编辑器界面、交互、导出
#include "editor.h"
#include "diag.h"
#include "i18n.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <functional>
#include <sstream>
#include <string>
#include <sys/stat.h>
#include <sys/types.h>
#include <vector>

static void EnsureDirLocal(const std::string& path) {
    std::string cur;
    for (size_t i = 0; i < path.size(); ++i) {
        cur += path[i];
        if (path[i] == '/' && cur.size() > 1) mkdir(cur.c_str(), 0770);
    }
    mkdir(path.c_str(), 0770);
}

// ============================ 主入口 ============================
void Editor::Draw(float dt) {
    if (statusTime_ > 0.0f) {
        statusTime_ -= dt;
        if (statusTime_ < 0.0f) statusTime_ = 0.0f;
    }

    // 先把系统键盘里正在输入的文本同步进节点（预览能实时跟着变），再渲染
    SyncSystemInput();

    // 先渲染真实 ImGui 预览（独立上下文 → FBO），再画编辑器界面
    RenderPreviewPass(dt);

    DrawEditorUI();
}

// ============================ 界面骨架 ============================
void Editor::DrawEditorUI() {
    static bool langLoaded = false;
    if (!langLoaded) {
        langLoaded = true;
        if (!workDir_.empty()) {
            std::ifstream lf((workDir_ + "/ui.lang").c_str());
            std::string v;
            if (lf >> v) {
                uiEnglish_ = (v == "en");
                SetUiEnglish(uiEnglish_);
            }
        }
    }

    ImGuiIO& io = ImGui::GetIO();
    ImGuiStyle& st = ImGui::GetStyle();

    ImGui::SetNextWindowPos(ImVec2(0, 0));
    ImGui::SetNextWindowSize(io.DisplaySize);
    ImGuiWindowFlags rootFlags =
        ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
        ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoBringToFrontOnFocus |
        ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoSavedSettings |
        ImGuiWindowFlags_NoScrollWithMouse;

    ImGui::Begin("##EditorRoot", nullptr, rootFlags);

    DrawToolbar();

    float statusH = ImGui::GetTextLineHeight() + st.ItemSpacing.y * 1.5f;
    float bodyH = ImGui::GetContentRegionAvail().y - statusH;
    if (bodyH < 80.0f) bodyH = 80.0f;

    float leftW = io.DisplaySize.x * 0.235f;
    float rightW = io.DisplaySize.x * 0.28f;
    if (leftW < 190.0f) leftW = 190.0f;
    if (rightW < 190.0f) rightW = 190.0f;

    // 左：组件库（滚动条加宽，手指点得中）
    float barW = ImGui::GetFrameHeight() * 0.92f;
    if (barW < 24.0f) barW = 24.0f;
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, barW);
    ImGui::BeginChild("##palette", ImVec2(leftW, bodyH), ImGuiChildFlags_Border);
    DrawPalettePanel();
    ImGui::EndChild();
    ImGui::PopStyleVar();

    ImGui::SameLine();

    // 中：预览
    float centerW = ImGui::GetContentRegionAvail().x - rightW - st.ItemSpacing.x;
    if (centerW < 120.0f) centerW = 120.0f;
    ImGui::BeginChild("##preview", ImVec2(centerW, bodyH), ImGuiChildFlags_Border);
    DrawPreviewPanel();
    ImGui::EndChild();

    ImGui::SameLine();

    // 右：属性
    ImGui::PushStyleVar(ImGuiStyleVar_ScrollbarSize, barW);
    ImGui::BeginChild("##props", ImVec2(rightW, bodyH), ImGuiChildFlags_Border);
    DrawPropertyPanel();
    ImGui::EndChild();
    ImGui::PopStyleVar();

    DrawStatusBar();
    DrawExportPopup();
    DrawCodePanel();
    DrawHistoryPanel();

    ImGui::End();

    // 虚拟键盘 / 系统输入提示条 / 样式面板都是独立窗口，必须放在 root 窗口之外
    DrawVirtualKeyboard();
    DrawSystemInputBar();
    DrawStylePopup();
    DrawImportPopup();
    DrawFontPopup();
    DrawVarsPopup();
    DrawVarMonitor();
    DrawScenePopup();
    DrawAssetsPopup();
    DrawTemplatePopup();
    DrawAnimDemo();
}

// ============================ 导出弹窗 ============================
void Editor::DrawExportPopup() {
    ImGuiIO& io = ImGui::GetIO();
    if (exportText_.empty()) exportText_ = codegen::Snippet(roots_, &style_, &vars_);

    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x * 0.82f, io.DisplaySize.y * 0.80f),
                             ImGuiCond_Appearing);
    if (!ImGui::BeginPopupModal("导出 C++ 代码", nullptr, ImGuiWindowFlags_NoSavedSettings))
        return;

    // 格式选择
    struct Kind {
        const char* name;
        const char* desc;
    };
    Kind kinds[4] = {
        {"代码片段", "MenuState + DrawMenu()，贴进现有工程最快"},
        {"完整示例", "含 GLFW/OpenGL3 初始化，单文件可直接编译"},
        {"模块化 .h", "imgui_menu.h：namespace + State + 声明"},
        {"模块化 .cpp", "imgui_menu.cpp：实现，状态走 s.xxx"},
    };
    for (int i = 0; i < 4; ++i) {
        if (i) ImGui::SameLine();
        if (ImGui::RadioButton(kinds[i].name, exportKind_ == i)) {
            exportKind_ = i;
            exportText_.clear();
            if (i == 0) exportText_ = codegen::Snippet(roots_, &style_, &vars_);
            else if (i == 1) exportText_ = codegen::FullDemo(roots_, &style_, &vars_);
            else if (i == 2) exportText_ = codegen::ModuleHeader(roots_, &vars_, &style_);
            else exportText_ = codegen::ModuleSource(roots_, &vars_, &style_);
        }
    }
    ImGui::TextDisabled("%s", kinds[exportKind_].desc);
    ImGui::TextColored(ImVec4(0.45f, 0.78f, 0.62f, 1.0f),
                       "自动声明：%d 个控件需要状态变量（已绑定变量的直接复用，未绑定的按类型自动命名）",
                       codegen::StateVarCount(roots_));

    // 自检
    std::vector<std::string> issues = codegen::Validate(roots_, &vars_);
    if (!issues.empty()) {
        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.90f, 0.28f, 0.30f, 1.0f), "发现 %d 个问题：",
                           (int)issues.size());
        for (size_t i = 0; i < issues.size(); ++i) {
            ImGui::BulletText("%s", issues[i].c_str());
        }
    }

    ImGui::Separator();

    // 代码显示
    float btnH = ImGui::GetFrameHeightWithSpacing();
    ImGui::BeginChild("##codeview", ImVec2(0, -btnH - 4.0f), ImGuiChildFlags_Border);
    ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.85f, 0.88f, 0.92f, 1.0f));
    ImGui::TextUnformatted(exportText_.c_str());
    ImGui::PopStyleColor();
    ImGui::EndChild();

    if (ImGui::Button("保存到文件", ImVec2(160, 0))) {
        ExportToFile(exportKind_);
    }
    ImGui::SameLine();
    if (ImGui::Button("配套 CMake", ImVec2(120, 0))) ExportBuildFiles();
    ImGui::SameLine();
    if (ImGui::Button(T("刷新"), ImVec2(100, 0))) {
        exportText_.clear();
        if (exportKind_ == 0) exportText_ = codegen::Snippet(roots_, &style_, &vars_);
        else if (exportKind_ == 1) exportText_ = codegen::FullDemo(roots_, &style_, &vars_);
        else if (exportKind_ == 2) exportText_ = codegen::ModuleHeader(roots_, &vars_, &style_);
        else exportText_ = codegen::ModuleSource(roots_, &vars_, &style_);
    }
    ImGui::SameLine();
    if (ImGui::Button("关闭", ImVec2(100, 0))) ImGui::CloseCurrentPopup();

    if (!exportPath_.empty()) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(0.20f, 0.66f, 0.33f, 1.0f), "已写入 %s", exportPath_.c_str());
    }

    ImGui::EndPopup();
}

// ============================ 工具栏 ============================
void Editor::DrawToolbar() {
    ImGuiStyle& st = ImGui::GetStyle();
    // 横屏靠手点，按钮统一加高一点
    ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(st.FramePadding.x, st.FramePadding.y + 4.0f));

    const float bw = 78.0f;      // 菜单按钮统一宽度
    const float gap = 10.0f;

    // 菜单里改完状态再统一处理，避免在弹窗里直接开新的弹窗
    static bool openExportPopup = false;

    // ================= 第一行：文件 / 历史 / 模式 / 画布尺寸 =================
    if (ImGui::Button(T("文件"), ImVec2(bw, 0))) ImGui::OpenPopup("##menu_file");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("新建 / 保存 / 加载 / 导出代码");
    if (ImGui::BeginPopup("##menu_file")) {
        if (ImGui::MenuItem(T("新建"))) NewProject();
        if (ImGui::MenuItem(T("保存"))) {
            std::string err;
            if (!SaveProject(&err)) {
                status_ = "保存失败：" + err;
                statusTime_ = 3.0f;
            }
        }
        if (ImGui::MenuItem(T("加载"))) {
            std::string err;
            if (!LoadProject(&err)) {
                status_ = "加载失败：" + err;
                statusTime_ = 3.0f;
            }
        }
        ImGui::Separator();
        if (ImGui::MenuItem(T("导出 C++"))) {
            exportKind_ = 0;
            exportText_ = codegen::Snippet(roots_, &style_, &vars_);
            exportPath_.clear();
            openExportPopup = true;
        }
        ImGui::EndPopup();
    }

    ImGui::SameLine(0, gap);
    ImGui::BeginDisabled(undoStack_.empty());
    if (ImGui::Button(T("撤销"), ImVec2(bw, 0))) DoUndo();
    ImGui::EndDisabled();
    ImGui::SameLine(0, 4.0f);
    ImGui::BeginDisabled(redoStack_.empty());
    if (ImGui::Button(T("重做"), ImVec2(bw, 0))) DoRedo();
    ImGui::EndDisabled();

    // 试玩开关：按钮颜色本身就是状态
    ImGui::SameLine(0, 16.0f);
    {
        ImVec4 cOn = ImVec4(0.76f, 0.45f, 0.10f, 1.0f);
        ImVec4 cOff = ImVec4(0.16f, 0.38f, 0.30f, 1.0f);
        ImVec4 c = playMode_ ? cOn : cOff;
        ImGui::PushStyleColor(ImGuiCol_Button, c);
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered,
                              ImVec4(c.x * 1.20f, c.y * 1.20f, c.z * 1.20f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive,
                              ImVec4(c.x * 0.82f, c.y * 0.82f, c.z * 0.82f, 1.0f));
        if (ImGui::Button(playMode_ ? T("• 试玩中") : T("• 编辑中"), ImVec2(124, 0))) {
            playMode_ = !playMode_;
            status_ = playMode_ ? "试玩：画布锁定，触摸直接给控件" : "编辑：可拖动、可点选";
            statusTime_ = 1.6f;
        }
        ImGui::PopStyleColor(3);
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(playMode_ ? "点一下回到编辑模式"
                                    : "点一下进入试玩：触摸直接操作预览里的控件");

    ImGui::SameLine(0, 16.0f);
    ImGui::SetNextItemWidth(120);
    static int sizeSel = 0;
    if (ImGui::Combo("##previewsize", &sizeSel, "640×400\0" "800×480\0" "960×540\0")) {
        if (sizeSel == 0) SetPreviewSize(640, 400);
        else if (sizeSel == 1) SetPreviewSize(800, 480);
        else SetPreviewSize(960, 540);
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("画布逻辑尺寸（和最终运行一致）");

    ImGui::SameLine(0, 16.0f);
    if (!dirty_) {
        ImGui::TextDisabled("%s", T("已保存"));
    } else {
        ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.30f, 1.0f), "%s", T("未保存改动"));
    }

    // 右上角：中英切换独立一颗，固定贴行尾
    {
        const float bwLang = 56.0f;
        float x = ImGui::GetWindowContentRegionMax().x - bwLang;
        if (x < 0) x = 0;
        ImGui::SameLine(x);
        if (ImGui::Button(uiEnglish_ ? "中文" : "EN", ImVec2(bwLang, 0))) {
            uiEnglish_ = !uiEnglish_;
            SetUiEnglish(uiEnglish_);
            if (!workDir_.empty()) {
                std::ofstream lf((workDir_ + "/ui.lang").c_str(), std::ios::trunc);
                if (lf) lf << (uiEnglish_ ? "en" : "zh");
            }
            status_ = uiEnglish_ ? "Switched to English" : "已切回中文";
            statusTime_ = 1.8f;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("中文 / English");
    }

    // ================= 第二行：插入 / 资源 / 视图 / 编辑 =================
    if (ImGui::Button(T("插入"), ImVec2(bw, 0))) ImGui::OpenPopup("##menu_insert");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("界面模板：登录框 / 设置页 / 工具栏 / 弹窗");
    if (ImGui::BeginPopup("##menu_insert")) {
        ImGui::TextDisabled("%s", T("界面模板"));
        if (ImGui::MenuItem("登录框")) AddTemplate(0);
        if (ImGui::MenuItem("设置页")) AddTemplate(1);
        if (ImGui::MenuItem("工具栏")) AddTemplate(2);
        if (ImGui::MenuItem("消息弹窗")) AddTemplate(3);
        ImGui::EndPopup();
    }

    ImGui::SameLine(0, gap);
    {
        char res[48];
        std::snprintf(res, sizeof(res), "%s %d", T("资源"), (int)vars_.size());
        if (ImGui::Button(res, ImVec2(bw + 16.0f, 0))) ImGui::OpenPopup("##menu_res");
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("变量 / 场景 / 素材 / 字体 / 样式 / 导入");
    if (ImGui::BeginPopup("##menu_res")) {
        char vb[48];
        std::snprintf(vb, sizeof(vb), "%s  (%d)", T("变量表"), (int)vars_.size());
        if (ImGui::MenuItem(vb)) showVars_ = true;
        char sb2[64];
        std::snprintf(sb2, sizeof(sb2), "%s  %d/%d", T("场景"),
                      activeScene_ + 1, (int)(scenes_.empty() ? 1 : scenes_.size()));
        if (ImGui::MenuItem(sb2)) showScenes_ = true;
        if (ImGui::MenuItem(T("素材"))) {
            showAssets_ = true;
            ScanAssets();
        }
        ImGui::Separator();
        if (ImGui::MenuItem(T("字体"))) showFont_ = true;
        if (ImGui::MenuItem(T("样式"))) showStyle_ = true;
        if (ImGui::MenuItem(T("导入"))) showImport_ = true;
        ImGui::EndPopup();
    }

    ImGui::SameLine(0, gap);
    if (ImGui::Button(T("视图"), ImVec2(bw, 0))) ImGui::OpenPopup("##menu_view");
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("检查器 / 监视 / 统计 / 动画 / 输入法 / 语言 / 日志");
    if (ImGui::BeginPopup("##menu_view")) {
        ImGui::MenuItem(T("检查器"), nullptr, &showInspector_);
        ImGui::MenuItem(T("变量监视"), nullptr, &showVarMonitor_);
        ImGui::MenuItem(T("性能统计"), nullptr, &showStats_);
        ImGui::MenuItem(T("动画演示"), nullptr, &showAnim_);
        ImGui::MenuItem(T("C++ 代码"), nullptr, &showCode_);
        ImGui::MenuItem("历史记录", nullptr, &showHistory_);
        ImGui::Separator();
        if (ImGui::MenuItem(kbMode_ == 0 ? T("输入法 · 系统") : T("输入法 · 内置"))) {
            kbMode_ = (kbMode_ == 0) ? 1 : 0;
            status_ = kbMode_ == 0 ? "输入法：系统键盘" : "输入法：内置键盘";
            statusTime_ = 1.6f;
        }
        ImGui::Separator();
        if (ImGui::MenuItem(T("复制日志"))) {
            std::string dump;
            std::ifstream bin(DiagLogPath());
            if (bin) { std::stringstream ss; ss << bin.rdbuf(); dump = ss.str(); }
            std::string jp = std::string(DiagLogPath());
            size_t slash = jp.rfind('/');
            if (slash != std::string::npos) {
                std::ifstream jin(jp.substr(0, slash) + "/java.log");
                if (jin) {
                    std::stringstream ss2; ss2 << jin.rdbuf();
                    dump = "[device] " + ss2.str() + "\n" + dump;
                }
            }
            if (dump.empty()) dump = "没有日志文件（native 可能根本没启动）";
            JavaInputCopy(dump.c_str());
            status_ = "启动日志已复制到剪贴板，直接粘贴发出去";
            statusTime_ = 3.0f;
        }
        ImGui::EndPopup();
    }

    ImGui::SameLine(0, gap);
    {
        if (multiSel_) {
            char mb[40];
            std::snprintf(mb, sizeof(mb), "%s %d", T("多选"), (int)selIds_.size());
            ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.20f, 0.42f, 0.66f, 1.0f));
            if (ImGui::Button(mb, ImVec2(bw + 20.0f, 0))) ImGui::OpenPopup("##menu_edit");
            ImGui::PopStyleColor();
        } else {
            if (ImGui::Button(T("编辑"), ImVec2(bw, 0))) ImGui::OpenPopup("##menu_edit");
        }
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("多选 / 复制 / 删除 / 解散组合");
    if (ImGui::BeginPopup("##menu_edit")) {
        bool ms = multiSel_;
        if (ImGui::MenuItem(T("多选模式"), "M", &ms)) {
            multiSel_ = ms;
            if (!multiSel_) {
                int keep = selectedId_;
                selIds_.clear();
                if (keep >= 0) selIds_.push_back(keep);
            }
            status_ = multiSel_ ? "多选：轻点控件加选 / 再点取消" : "已退出多选";
            statusTime_ = 1.8f;
        }
        ImGui::Separator();
        if (ImGui::MenuItem(T("复制"))) DuplicateSelected();
        if (ImGui::MenuItem(T("删除"))) DeleteSelected();
        if (ImGui::MenuItem(T("封装为组合控件"))) WrapSelectionAsComposite();
        ImGui::EndPopup();
    }

    ImGui::SameLine(0, 18.0f);
    ImGui::TextDisabled("选中容器 → 新控件进容器");

    ImGui::PopStyleVar();

    // 菜单里点了导出：等这一帧的弹窗都关掉再开，避免嵌套
    if (openExportPopup) {
        openExportPopup = false;
        ImGui::OpenPopup("导出 C++ 代码");
    }
}


// ============================ 左：组件库 ============================
static bool ContainsNoCase(const std::string& hay, const std::string& needle) {
    if (needle.empty()) return true;
    if (hay.size() < needle.size()) return false;
    for (size_t i = 0; i + needle.size() <= hay.size(); ++i) {
        bool ok = true;
        for (size_t k = 0; k < needle.size(); ++k) {
            char a = hay[i + k], b = needle[k];
            if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
            if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
            if (a != b) { ok = false; break; }
        }
        if (ok) return true;
    }
    return false;
}

void Editor::DrawPalettePanel() {
    // 顶部两个标签：组件库 / 层级树。窄屏放不下三栏，就让它俩共用左栏
    {
        float halfW = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        if (ImGui::Button(T("组件"), ImVec2(halfW, 0))) paletteTab_ = 0;
        ImGui::SameLine();
        if (ImGui::Button(T("层级"), ImVec2(halfW, 0))) paletteTab_ = 1;
    }
    ImGui::Separator();

    if (paletteTab_ == 1) {
        DrawTreePanel();
        return;
    }

    // 搜索框：ImGui 的 InputText 在手机上打不进字，这里做成按钮 → 唤起系统键盘
    std::string sb = paletteFilter_.empty() ? T("搜索组件…") : ("筛选：" + paletteFilter_);
    sb += "##psearch";
    if (ImGui::Button(sb.c_str(), ImVec2(-1, 0))) OpenInput(3, nullptr);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip(paletteFilter_.empty() ? "按名字或 API 名筛选" : "点一下改筛选词");
    if (!paletteFilter_.empty()) {
        if (ImGui::SmallButton(T("清除筛选"))) paletteFilter_.clear();
        ImGui::SameLine();
        ImGui::TextDisabled("匹配中");
    }
    ImGui::Separator();

    // 文本与显示
    static const int g0[] = {NODE_TEXT, NODE_TEXTWRAP, NODE_TEXT_DISABLED, NODE_TEXT_COLORED,
                             NODE_LABEL_TEXT, NODE_BULLET, NODE_PROGRESSBAR,
                             NODE_PLOTLINES, NODE_IMAGE};
    // 按钮与交互
    static const int g1[] = {NODE_BUTTON, NODE_IMAGE_BUTTON, NODE_ARROW_BUTTON, NODE_INVISIBLE_BTN,
                             NODE_COLOR_BUTTON, NODE_CHECKBOX, NODE_CHECKBOX_FLAGS,
                             NODE_SELECTABLE, NODE_MENU_ITEM};
    // 数值与输入
    static const int g2[] = {NODE_SLIDER, NODE_SLIDERINT, NODE_SLIDER_ANGLE,
                             NODE_DRAGFLOAT, NODE_DRAGINT,
                             NODE_NUM2, NODE_NUM3, NODE_NUM4,
                             NODE_INPUTINT, NODE_INPUTFLOAT, NODE_INPUTTEXT,
                             NODE_INPUTTEXT_ML, NODE_INPUTTEXT_HINT,
                             NODE_COMBO, NODE_LISTBOX, NODE_RADIO, NODE_COLOREDIT3};
    // 布局与容器
    static const int g3[] = {NODE_WINDOW, NODE_CHILD, NODE_GROUP, NODE_HEADER, NODE_TREE,
                             NODE_TABLE, NODE_TABBAR, NODE_INDENT, NODE_MENU_BAR, NODE_MENU};
    // 装饰与排版
    static const int g4[] = {NODE_SEPARATOR, NODE_SPACING, NODE_SAME_LINE,
                             NODE_NEWLINE, NODE_DUMMY, NODE_ALIGN_TEXT, NODE_CODE};

    struct Group { const char* title; const int* types; int count; };
    static const Group groups[5] = {
        {"1 · 文本与显示", g0, 9},
        {"2 · 按钮与交互", g1, 9},
        {"3 · 数值与输入", g2, 17},
        {"4 · 布局与容器", g3, 10},
        {"5 · 装饰与排版", g4, 7},
    };

    bool filtering = !paletteFilter_.empty();
    int hits = 0;

    // 两列网格：31 个组件排单列要滑很久，两列基本一屏能看完
    float fullW = ImGui::GetContentRegionAvail().x;
    float sp = ImGui::GetStyle().ItemSpacing.x;
    bool twoCol = fullW > 300.0f;
    float btnW = twoCol ? (fullW - sp) * 0.5f : fullW;
    int col = 0;

    for (int g = 0; g < 5; ++g) {
        bool headerDrawn = false;
        for (int i = 0; i < groups[g].count; ++i) {
            int type = groups[g].types[i];
            if (filtering) {
                // 中英两种名字都能搜到，切了语言也不会搜不着
                if (!ContainsNoCase(NodeName(type), paletteFilter_) &&
                    !ContainsNoCase(kNodeTypes[type].name, paletteFilter_) &&
                    !ContainsNoCase(kNodeTypes[type].api, paletteFilter_))
                    continue;
            } else if (!headerDrawn) {
                ImGui::Spacing();
                ImGui::TextColored(ImVec4(0.52f, 0.62f, 0.78f, 1.0f), "%s", groups[g].title);
                ImGui::Separator();
                headerDrawn = true;
                col = 0;
            }
            hits++;
            if (twoCol && col == 1) ImGui::SameLine(0.0f, sp);
            ImGui::PushID(type);
            if (ImGui::Button(NodeName(type), ImVec2(btnW, 0))) AddNode(type);
            if (ImGui::IsItemHovered()) ImGui::SetTooltip("%s", kNodeTypes[type].api);
            ImGui::PopID();
            if (twoCol) col = (col + 1) & 1;
        }
    }
    if (filtering && hits == 0) {
        ImGui::TextColored(ImVec4(0.90f, 0.55f, 0.30f, 1.0f), "%s", T("没有匹配的组件"));
        ImGui::TextDisabled("试试：文本 / 按钮 / 表格");
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextDisabled("%s", T("点一下加到画布"));
    ImGui::TextDisabled("%s", T("选中容器 → 加进容器里"));
}

void Editor::DrawPreviewPanel() {
    ImGuiIO& io = ImGui::GetIO();

    ImGui::TextDisabled("%s", T("真实 ImGui 渲染"));
    ImGui::SameLine(0, 12);
    if (playMode_) {
        ImGui::TextColored(ImVec4(1.0f, 0.72f, 0.30f, 1.0f), "%s", T("试玩"));
    } else {
        ImGui::TextColored(ImVec4(0.45f, 0.80f, 0.60f, 1.0f), "%s", T("编辑"));
    }
    ImGui::SameLine(0, 12);
    ImGui::TextDisabled("%d×%d", previewW_, previewH_);

    // —— 缩放 / 平移 ——
    ImGui::SameLine();
    ImGui::TextDisabled("|");
    ImGui::SameLine();
    if (ImGui::SmallButton("－")) {
        previewZoom_ *= 0.8f;
        if (previewZoom_ < 0.4f) previewZoom_ = 0.4f;
    }
    ImGui::SameLine();
    ImGui::Text("%.0f%%", previewZoom_ * 100.0f);
    ImGui::SameLine();
    if (ImGui::SmallButton("＋")) {
        previewZoom_ *= 1.25f;
        if (previewZoom_ > 4.0f) previewZoom_ = 4.0f;
    }
    ImGui::SameLine();
    if (ImGui::SmallButton(T("复位"))) {
        previewZoom_ = 1.0f;
        previewPanX_ = 0.0f;
        previewPanY_ = 0.0f;
    }
    if (ImGui::IsItemHovered()) ImGui::SetTooltip("缩放与平移复位");
    // 检查器 / 监视 / 统计 / 动画 都收进工具栏的「视图」菜单，预览头只留缩放

    ImVec2 avail = ImGui::GetContentRegionAvail();
    if (avail.x < 40.0f || avail.y < 40.0f) return;
    if (previewW_ <= 0 || previewH_ <= 0) {
        ImGui::TextDisabled("预览画布尚未创建");
        return;
    }

    float baseScale = std::min(avail.x / (float)previewW_, avail.y / (float)previewH_);
    if (baseScale <= 0.01f) return;
    float scale = baseScale * previewZoom_;
    if (scale <= 0.01f) return;

    ImVec2 imgSize(previewW_ * scale, previewH_ * scale);
    float offX = (avail.x - imgSize.x) * 0.5f + previewPanX_;
    float offY = (avail.y - imgSize.y) * 0.5f + previewPanY_;
    // 不要把图拖到完全看不见
    float limX = imgSize.x * 0.8f + 40.0f;
    float limY = imgSize.y * 0.8f + 40.0f;
    if (offX > limX) offX = limX;
    if (offX < -limX) offX = -limX;
    if (offY > limY) offY = limY;
    if (offY < -limY) offY = -limY;

    ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + offX, ImGui::GetCursorPosY() + offY));

    if (!previewTex_) {
        ImGui::Dummy(imgSize);
        ImGui::TextDisabled("预览初始化中…");
        return;
    }

    ImGui::Image((ImTextureID)(unsigned long long)previewTex_, imgSize, ImVec2(0, 1),
                 ImVec2(1, 0), ImVec4(1, 1, 1, 1),
                 ImVec4(1.0f, 0.78f, 0.25f, playMode_ ? 1.0f : 0.0f));

    ImVec2 imMin = ImGui::GetItemRectMin();
    ImVec2 afterImage = ImGui::GetCursorScreenPos();
    if (showStats_) DrawStatsOverlay(imMin, imgSize);

    // 交互层：盖一层隐形的 InvisibleButton，用来区分「拖动＝平移」和「轻点＝选中」
    ImGui::SetCursorScreenPos(imMin);
    ImGui::InvisibleButton("##previewhit", imgSize, ImGuiButtonFlags_MouseButtonLeft);
    bool active = ImGui::IsItemActive();
    bool hovered = ImGui::IsItemHovered();
    ImGui::SetCursorScreenPos(afterImage);   // 交互层不占布局高度

    static bool s_panning = false;
    if (playMode_) s_panning = false;   // 试玩时画布锁死，触摸全给预览里的 ImGui
    if (!playMode_ && active && ImGui::IsMouseDragging(ImGuiMouseButton_Left, 8.0f)) {
        previewPanX_ += io.MouseDelta.x;
        previewPanY_ += io.MouseDelta.y;
        s_panning = true;
    }
    if (ImGui::IsItemDeactivated()) {
        bool wasPan = s_panning;
        s_panning = false;
        // 拖动过就不算点击，避免拖一下顺手改掉选择
        if (!wasPan && !playMode_ && hovered && io.MouseDragMaxDistanceSqr[0] < 100.0f) {
            float mx = (io.MousePos.x - imMin.x) / scale;
            float my = (io.MousePos.y - imMin.y) / scale;
            int hit = -1;
            float bestArea = 1e30f;
            for (size_t i = 0; i < pickRects_.size(); ++i) {
                const PickRect& r = pickRects_[i];
                if (mx >= r.min.x && mx <= r.max.x && my >= r.min.y && my <= r.max.y) {
                    float area = (r.max.x - r.min.x) * (r.max.y - r.min.y);
                    if (area < bestArea) {
                        bestArea = area;
                        hit = r.id;
                    }
                }
            }
            if (multiSel_ && hit >= 0) {
                ToggleSelect(hit);
                status_ = "多选：已选 " + std::to_string(selIds_.size()) + " 个";
                statusTime_ = 1.6f;
            } else {
                SelectNode(hit);
            }
            if (hit < 0) {
                status_ = "已取消选择";
                statusTime_ = 1.5f;
            }
        }
    }

    // 预览里鼠标位置（换算回预览坐标系）
    if (hovered) {
        ImVec2 mp = ImVec2((io.MousePos.x - imMin.x) / scale, (io.MousePos.y - imMin.y) / scale);
        if (mp.x != previewMouse_.x || mp.y != previewMouse_.y) {
            previewMouse_ = mp;
            previewDirty_ = true;     // 悬停高亮要跟着手指走
        }
    } else if (previewMouse_.x > -1000000.0f) {
        previewMouse_ = ImVec2(-1000000.0f, -1000000.0f);
        previewDirty_ = true;
    }
    previewMouseDown_ = active && ImGui::IsMouseDown(0) && !s_panning;

    // 底部提示
    ImGui::SetCursorPos(ImVec2(ImGui::GetCursorPosX() + offX, ImGui::GetCursorPosY() + 6.0f));
    if (playMode_) {
        ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.25f, 1.0f),
                           "试玩模式：画布已锁定，触摸直接交给控件（拖窗口请在预览里按住拖）");
    } else {
        ImGui::TextDisabled("编辑模式：轻点控件即选中，拖动＝平移画布");
    }
}

// ============================ 右：属性 ============================
void Editor::DrawPropertyPanel() {
    // 多选：批量视图优先，这里只做能批量做的事
    if (HasMulti()) {
        ImGui::TextColored(ImVec4(0.30f, 0.55f, 0.96f, 1.0f), "已选 %d 个控件", (int)selIds_.size());
        ImGui::TextDisabled("多选模式 · 只给批量操作");
        ImGui::Separator();

        float q = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        if (ImGui::Button(T("批量复制"), ImVec2(q, 0))) DuplicateSelectedBatch();
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.46f, 0.15f, 0.17f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.58f, 0.19f, 0.22f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.38f, 0.11f, 0.13f, 1.0f));
        if (ImGui::Button(T("批量删除"), ImVec2(q, 0))) DeleteSelectedBatch();
        ImGui::PopStyleColor(3);

        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.55f, 0.72f, 0.95f, 1.0f), "%s", T("对齐与布局"));
        float t3 = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2.0f) / 3.0f;
        if (ImGui::Button(T("等宽"), ImVec2(t3, 0))) AlignSameWidth();
        ImGui::SameLine();
        if (ImGui::Button(T("等高"), ImVec2(t3, 0))) AlignSameHeight();
        ImGui::SameLine();
        if (ImGui::Button(T("同尺寸"), ImVec2(t3, 0))) AlignSameSize();
        if (ImGui::Button(T("水平居中"), ImVec2(t3, 0))) AlignCenterH();
        ImGui::SameLine();
        if (ImGui::Button(T("垂直居中"), ImVec2(t3, 0))) AlignCenterV();
        ImGui::SameLine();
        if (ImGui::Button(T("等距分布"), ImVec2(t3, 0))) DistributeV();
        ImGui::Checkbox(T("网格对齐"), &gridSnap_);
        ImGui::SameLine();
        ImGui::SetNextItemWidth(90.0f);
        ImGui::DragFloat("##gridsz", &gridSize_, 0.5f, 2.0f, 64.0f, "格 %.0f");
        ImGui::TextDisabled("居中/等距只动窗口，其余控件是流式布局");

        ImGui::Separator();
        ImGui::TextDisabled("%s", T("批量绑定变量（只绑类型相符的）"));
        std::string cur = T("选一个变量…");
        ImGui::SetNextItemWidth(-1);
        if (ImGui::BeginCombo("##batchbind", cur.c_str())) {
            for (size_t i = 0; i < vars_.size(); ++i) {
                std::string item = vars_[i].name + "  ·  " + VarKindName(vars_[i].kind);
                if (ImGui::Selectable(item.c_str())) {
                    PushUndo();
                    int hit = BindSelectedToVar(vars_[i].name);
                    status_ = "已绑定 " + std::to_string(hit) + " 个控件到 " + vars_[i].name;
                    statusTime_ = 2.0f;
                }
            }
            if (vars_.empty()) ImGui::TextDisabled("变量表还是空的");
            ImGui::EndCombo();
        }

        ImGui::Separator();
        // 逐条列出来，点谁就取消谁
        for (size_t i = 0; i < selIds_.size(); ++i) {
            Node* sn = FindNode(roots_, selIds_[i]);
            if (!sn) continue;
            ImGui::PushID(sn->id);
            std::string lbl = sn->label.empty() ? NodeName(sn->type) : sn->label;
            if (ImGui::SmallButton(("× " + lbl).c_str())) {
                ToggleSelect(sn->id);
                ImGui::PopID();
                break;
            }
            ImGui::PopID();
        }

        ImGui::Separator();
        if (ImGui::Button(T("封装为组合控件"), ImVec2(-1, 0))) {
            WrapSelectionAsComposite();
            return;      // 节点已经被搬进新组合里，这一帧不能再碰旧指针
        }
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("把这一批打包成一个控件，导出成独立的 DrawXxx() 函数");

        if (ImGui::Button(T("退出多选"), ImVec2(-1, 0))) {
            multiSel_ = false;
            int keep = selectedId_;
            selIds_.clear();
            if (keep >= 0) selIds_.push_back(keep);
        }
        return;
    }

    Node* n = Selected();
    if (!n) {
        ImGui::TextDisabled("%s", T("未选中控件"));
        ImGui::Separator();
        ImGui::TextWrapped("在中间预览里点一个控件，这里就能改它的属性。");
        return;
    }

    // 面包屑
    std::vector<const Node*> chain;
    BuildPath(roots_, n->id, &chain);
    std::string path;
    for (size_t i = 0; i < chain.size(); ++i) {
        if (i) path += " › ";
        path += chain[i]->label.empty() ? NodeName(chain[i]->type) : chain[i]->label;
    }
    ImGui::TextWrapped("%s", path.c_str());
    ImGui::TextColored(ImVec4(0.30f, 0.55f, 0.96f, 1.0f), "%s",
                       NodeName(n->type));
    ImGui::SameLine();
    ImGui::TextDisabled("%s", kNodeTypes[n->type].api);
    ImGui::Separator();

    // 常用操作固定在最上面：手机上一路滑到底去点「删除」太难受
    int siblingCount = 1;
    int index = -1;
    {
        std::vector<Node>* sib = FindSiblings(roots_, n->id);
        if (sib) {
            siblingCount = (int)sib->size();
            for (size_t i = 0; i < sib->size(); ++i) {
                if (sib->at(i).id == n->id) {
                    index = (int)i;
                    break;
                }
            }
        }
    }
    {
        float q = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 4.0f) * 0.20f;
        if (q < 30.0f) q = 30.0f;
        if (ImGui::Button(T("上移"), ImVec2(q, 0))) MoveSelected(-1);
        ImGui::SameLine();
        if (ImGui::Button(T("下移"), ImVec2(q, 0))) MoveSelected(1);
        ImGui::SameLine();
        if (ImGui::Button(T("复制"), ImVec2(q, 0))) DuplicateSelected();
        ImGui::SameLine();
        bool wrapNow = false;
        ImGui::BeginDisabled(n->type == NODE_COMPOSITE);
        if (ImGui::Button(T("封装"), ImVec2(q, 0))) wrapNow = true;
        ImGui::EndDisabled();
        if (ImGui::IsItemHovered())
            ImGui::SetTooltip("把选中的控件打包成一个组合控件，导出成独立函数");
        ImGui::SameLine();
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.46f, 0.15f, 0.17f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonHovered, ImVec4(0.58f, 0.19f, 0.22f, 1.0f));
        ImGui::PushStyleColor(ImGuiCol_ButtonActive, ImVec4(0.38f, 0.11f, 0.13f, 1.0f));
        if (ImGui::Button(T("删除"), ImVec2(q, 0))) DeleteSelected();
        ImGui::PopStyleColor(3);
        ImGui::SameLine();
        ImGui::TextDisabled("%d/%d", index + 1, siblingCount);
        if (wrapNow) {
            WrapSelectionAsComposite();   // 节点被搬进新组合，指针失效，立刻退出
            return;
        }
    }
    ImGui::Separator();

    // 切换节点时重置键盘锚点
    if (bufOwner_ != n->id) {
        bufOwner_ = n->id;
    }

    // 标签：点按调出自绘键盘
    // （NativeActivity 没有 InputConnection，系统 IME 的文本根本到不了 native，
    //  所以这里不用 ImGui::InputText，改成按钮 + 自绘键盘）
    {
        bool editingLabel = (sysTarget_ == 0 && sysNodeId_ == n->id);
        bool blinkL = ((int)(ImGui::GetTime() * 2.6) & 1) == 0;
        std::string shownLabel = n->label.empty() ? "（空标签）" : n->label;
        (void)blinkL;
        std::string btnText = shownLabel + "##labelbtn";
        if (ImGui::Button(btnText.c_str(), ImVec2(-1, 0))) OpenInput(0, n);
        ImGui::TextDisabled(kbMode_ == 0 ? "标签 · 点按弹出系统键盘" : "标签 · 点按弹出内置键盘");
    }

    if (kNodeTypes[n->type].stateful) {
        bool editingVar = (sysTarget_ == 1 && sysNodeId_ == n->id);
        bool blinkV = ((int)(ImGui::GetTime() * 2.6) & 1) == 0;
        std::string shownVar = n->varName.empty() ? "（默认）" : n->varName;
        (void)blinkV;
        std::string btnText = shownVar + "##varbtn";
        if (ImGui::Button(btnText.c_str(), ImVec2(-1, 0))) OpenInput(1, n);
        ImGui::TextDisabled("%s", T("状态变量名 · 只保留字母数字下划线"));

        // 绑定到变量表的某个变量：导出时用变量名和变量初值，多个控件可共用一个变量
        int need = VarKindFromNodeType(n->type);
        if (need >= 0) {
            std::string cur = n->bindVarName.empty() ? T("（不绑定 · 自动命名）") : n->bindVarName;
            ImGui::SetNextItemWidth(-1);
            if (ImGui::BeginCombo("##bindvar", cur.c_str())) {
                if (ImGui::Selectable(T("（不绑定 · 自动命名）"), n->bindVarName.empty())) {
                    PushUndo();
                    n->bindVarName.clear();
                    TouchProject();
                }
                bool any = false;
                for (size_t i = 0; i < vars_.size(); ++i) {
                    if (!VarKindCompatible(vars_[i].kind, need)) continue;
                    any = true;
                    bool sel = (n->bindVarName == vars_[i].name);
                    std::string item = vars_[i].name + "  ·  " + VarKindName(vars_[i].kind);
                    if (ImGui::Selectable(item.c_str(), sel)) {
                        PushUndo();
                        n->bindVarName = vars_[i].name;
                        TouchProject();
                    }
                }
                if (!any) ImGui::TextDisabled("还没有 %s 类型的变量", VarKindName(need));
                ImGui::Separator();
                if (ImGui::Selectable("＋ 新建变量并绑定")) {
                    int idx = NewVar(need);
                    if (idx >= 0 && idx < (int)vars_.size()) n->bindVarName = vars_[idx].name;
                }
                ImGui::EndCombo();
            }
            if (n->bindVarName.empty())
                ImGui::TextDisabled("%s", T("绑定后在变量表里统一改初值"));
            else
                ImGui::TextColored(ImVec4(0.45f, 0.80f, 0.60f, 1.0f), "已绑定 %s", n->bindVarName.c_str());
        }
    }

    // 组合控件：函数名 + 解散
    if (n->type == NODE_COMPOSITE) {
        ImGui::Separator();
        ImGui::TextColored(ImVec4(0.45f, 0.78f, 0.62f, 1.0f), "组合控件 · 导出为独立函数");
        {
            std::string fn = "Draw" + (n->extra.empty() ? ("Widget" + std::to_string(n->id)) : n->extra) + "()";
            if (ImGui::Button(fn.c_str(), ImVec2(-1, 0))) OpenInput(5, n);
            ImGui::TextDisabled("函数名 · 只保留字母数字下划线");
        }
        float half = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        if (ImGui::Button("解散组合", ImVec2(half, 0))) {
            int cid = n->id;
            UnwrapComposite(cid);
            return;
        }
        ImGui::SameLine();
        ImGui::TextDisabled("子控件 %d 个", (int)n->children.size());
        ImGui::TextDisabled("导出时其它地方只留一行 DrawXxx() 调用");
    }

    // ---- 交互绑定：点这个控件干什么（导出时会生成对应语句）----
    {
        ImGui::Separator();
        ImGui::TextDisabled("%s", T("交互 · 点了干什么"));
        static const char* kActNames = "无\0切到场景\0变量 +1\0变量 -1\0切换窗口可见\0弹提示\0";
        int before = n->actType;
        int want = before;
        ImGui::SetNextItemWidth(-1);
        if (ImGui::Combo("##acttype", &want, kActNames)) {
            if (want != before) {
                n->actType = before;
                PushUndo();
                n->actType = want;
                TouchProject();
            }
        }
        if (n->actType != 0) {
            const char* hint = (n->actType == 1) ? "填场景名" :
                               (n->actType == 2 || n->actType == 3) ? "填变量名" :
                               (n->actType == 4) ? "填窗口标题" : "填提示文本";
            std::string cur = n->actArg.empty() ? std::string(hint) : n->actArg;
            float half2 = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.62f;
            ImGui::BeginDisabled(false);
            if (ImGui::Button(cur.c_str(), ImVec2(half2, 0))) {
                actEditNode_ = n->id;
                OpenInput(8, n);   // target 8 = 动作目标文本（普通文本输入）
            }
            ImGui::EndDisabled();
            ImGui::SameLine();
            ImGui::TextDisabled("%s", T("目标"));
        }
    }

    // ---- 每控件样式覆盖：只影响这一个控件，不动全局样式 ----
    {
        ImGui::Separator();
        ImGui::TextDisabled("%s", T("样式覆盖 · 只作用于本控件"));
        int oldFlags = n->styleFlags;
        int newFlags = oldFlags;
        bool changed = false;

        bool cText = (oldFlags & 1) != 0;
        if (ImGui::Checkbox(T("文字色"), &cText)) { newFlags ^= 1; changed = true; }
        if (cText) {
            ImGui::SameLine();
            ImVec4 col = ImGui::ColorConvertU32ToFloat4(n->styleTextColor);
            if (ImGui::ColorEdit4("##styletext", &col.x,
                                  ImGuiColorEditFlags_NoInputs | ImGuiColorEditFlags_AlphaBar)) {
                n->styleTextColor = ImGui::ColorConvertFloat4ToU32(col);
                TouchProject();
            }
        }

        bool cPad = (oldFlags & 4) != 0;
        if (ImGui::Checkbox(T("内边距"), &cPad)) { newFlags ^= 4; changed = true; }
        if (cPad) {
            ImGui::SameLine();
            float pad2[2] = {n->stylePadX, n->stylePadY};
            ImGui::SetNextItemWidth(140.0f);
            if (ImGui::DragFloat2("##stylepad", pad2, 0.5f, 0.0f, 40.0f, "%.0f")) {
                n->stylePadX = pad2[0];
                n->stylePadY = pad2[1];
                TouchProject();
            }
        }

        bool cRound = (oldFlags & 8) != 0;
        if (ImGui::Checkbox(T("圆角"), &cRound)) { newFlags ^= 8; changed = true; }
        if (cRound) {
            ImGui::SameLine();
            ImGui::SetNextItemWidth(140.0f);
            if (ImGui::SliderFloat("##styleround", &n->styleRounding, 0.0f, 16.0f, "%.0f")) {
                TouchProject();
            }
        }

        if (changed) {
            n->styleFlags = oldFlags;
            PushUndo();
            n->styleFlags = newFlags;
            TouchProject();
        }
        if (n->styleFlags == 0) ImGui::TextDisabled("%s", T("未覆盖 · 全走全局样式"));
    }

    // ---- 锚点：贴在父容器的某个位置（自适应界面用）----
    {
        ImGui::Separator();
        ImGui::TextDisabled("%s", T("锚点 · 相对父容器"));
        static const char* kAnchors = "跟随流式\0左上\0上中\0右上\0左中\0居中\0右中\0左下\0下中\0右下\0";
        int beforeA = n->anchor;
        int wantA = beforeA;
        ImGui::SetNextItemWidth(-1);
        if (ImGui::Combo("##anchor", &wantA, kAnchors)) {
            if (wantA != beforeA) {
                n->anchor = beforeA;
                PushUndo();
                n->anchor = wantA;
                TouchProject();
            }
        }
        if (n->anchor != 0) {
            float off[2] = {n->posX, n->posY};
            ImGui::SetNextItemWidth(150.0f);
            if (ImGui::DragFloat2("##anchoroff", off, 0.5f, -400.0f, 800.0f, "偏移 %.0f")) {
                n->posX = off[0];
                n->posY = off[1];
                TouchProject();
            }
            int ax = (n->anchor - 1) % 3, ay = (n->anchor - 1) / 3;
            const char* hx = (ax == 0) ? "左" : (ax == 1) ? "水平居中" : "右";
            const char* hy = (ay == 0) ? "上" : (ay == 1) ? "垂直居中" : "下";
            ImGui::TextDisabled("%s / %s · 偏移从锚点算起", hx, hy);
        }
    }

    // 容器：子项排列方式（影响预览和导出代码，两边一致）
    if (kNodeTypes[n->type].container) {
        ImGui::Separator();
        ImGui::TextDisabled("子项自动排列");
        int before = n->layout;
        int want = before;
        if (ImGui::RadioButton(T("垂直"), before == 0)) want = 0;
        ImGui::SameLine();
        if (ImGui::RadioButton(T("水平"), before == 1)) want = 1;
        ImGui::SameLine();
        if (ImGui::RadioButton(T("网格"), before == 2)) want = 2;
        if (want != before) {
            // PushUndo 抓的是「当前」树，所以先还原再提交，撤销回去才是原样
            n->layout = before;
            PushUndo();
            n->layout = want;
            TouchProject();
        }
        if (n->layout == 2) {
            ImGui::SetNextItemWidth(150.0f);
            if (ImGui::DragInt("##gridcols", &n->cols, 0.1f, 1, 8, "每行 %d 个")) {
                if (n->cols < 1) n->cols = 1;
                TouchProject();
            }
        }
        if (n->layout == 1)
            ImGui::TextDisabled("水平：子项之间自动插 SameLine，放不下会溢出容器");
    }

    // 容器节点：一键把子项圈进多选，接着就能批量改
    if (kNodeTypes[n->type].container && !n->children.empty()) {
        ImGui::Separator();
        ImGui::TextDisabled("子项批量处理（%d 个直接子项）", (int)n->children.size());
        float cq = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        if (ImGui::Button("选中全部子项", ImVec2(cq, 0))) {
            std::vector<int> ids;
            std::function<void(const std::vector<Node>&)> pick = [&](const std::vector<Node>& list) {
                for (size_t k = 0; k < list.size(); ++k) {
                    ids.push_back(list[k].id);
                    pick(list[k].children);
                }
            };
            pick(n->children);
            selIds_ = ids;
            multiSel_ = !ids.empty();
            if (!ids.empty()) selectedId_ = ids.back();
            previewDirty_ = true;
            status_ = "已选中 " + std::to_string(ids.size()) + " 个子项";
            statusTime_ = 1.8f;
        }
        ImGui::SameLine();
        if (ImGui::Button("只选同类子项", ImVec2(cq, 0))) {
            std::vector<int> ids;
            std::function<void(const std::vector<Node>&)> pick2 = [&](const std::vector<Node>& list) {
                for (size_t k = 0; k < list.size(); ++k) {
                    if (list[k].type == n->type) ids.push_back(list[k].id);
                    pick2(list[k].children);
                }
            };
            pick2(n->children);
            if (ids.empty()) {
                status_ = std::string("子项里没有 ") + NodeName(n->type);
                statusTime_ = 2.0f;
            } else {
                selIds_ = ids;
                multiSel_ = true;
                selectedId_ = ids.back();
                previewDirty_ = true;
                status_ = "已选中 " + std::to_string(ids.size()) + " 个同类子项";
                statusTime_ = 1.8f;
            }
        }
    }

    // 窗口：位置在这儿改，配合网格对齐；其他控件位置由父容器排
    if (n->type == NODE_WINDOW) {
        float xy[2] = {n->posX, n->posY};
        ImGui::SetNextItemWidth(-1);
        if (ImGui::DragFloat2("##wpos", xy, 1.0f, 0.0f, 4000.0f, "X %.0f / Y %.0f")) {
            n->posX = SnapValue(xy[0]);
            n->posY = SnapValue(xy[1]);
            snapApplyId_ = n->id;
            TouchProject();
        }
        ImGui::SameLine(0, 6);
        if (ImGui::SmallButton(T("居中"))) {
            PushUndo();
            float pw = wantPreviewW_ > 0 ? (float)wantPreviewW_ : (float)previewW_;
            float ph = wantPreviewH_ > 0 ? (float)wantPreviewH_ : (float)previewH_;
            n->posX = SnapValue((pw - n->width) * 0.5f);
            n->posY = SnapValue((ph - n->height) * 0.5f);
            snapApplyId_ = n->id;
            TouchProject();
        }
        ImGui::SameLine(0, 6);
        ImGui::Checkbox(T("网格"), &gridSnap_);
    }

    ImGui::Spacing();

    // 类型专属
    switch (n->type) {
        case NODE_BUTTON: {
            float wh[2] = {n->width, n->height};
            ImGui::SetNextItemWidth(-1);
            if (ImGui::DragFloat2("##wh", wh, 1.0f, 1.0f, 4000.0f, "宽 %.0f / 高 %.0f")) {
                n->width = wh[0];
                n->height = wh[1];
                TouchProject();
            }
            ImGui::TextDisabled("按钮尺寸");
            break;
        }
        case NODE_CHECKBOX: {
            if (ImGui::Checkbox("默认勾选", &n->boolValue)) TouchProject();
            break;
        }
        case NODE_SLIDER: {
            float r[3] = {n->sliderMin, n->sliderMax, n->sliderValue};
            ImGui::SetNextItemWidth(-1);
            if (ImGui::DragFloat3("##range", r, 0.1f, 0.0f, 100000.0f,
                                  "最小 %.2f / 最大 %.2f / 默认 %.2f")) {
                n->sliderMin = r[0];
                n->sliderMax = r[1];
                n->sliderValue = r[2];
                TouchProject();
            }
            ImGui::TextDisabled("区间与默认值");
            break;
        }
        case NODE_INPUTTEXT: {
            ImGui::TextDisabled("缓冲区固定 %d 字节", (int)sizeof(n->textBuf));
            break;
        }
        case NODE_COMBO: {
            std::string btnText = n->comboItems.empty() ? "（空）" : n->comboItems;
            btnText += "##combo btn";
            if (ImGui::Button(btnText.c_str(), ImVec2(-1, 0))) OpenInput(2, n);
            ImGui::TextDisabled("下拉选项 · 逗号分隔");
            break;
        }
        case NODE_COLOREDIT3: {
            ImGui::Combo("形态##colmode", &n->aux, "拾色条 Edit3\0拾色条 Edit4\0调色盘 Picker3\0调色盘 Picker4\0", 4);
            if (ImGui::IsItemDeactivatedAfterEdit()) TouchProject();
            ImVec4 c4 = ImGui::ColorConvertU32ToFloat4(n->color);
            bool ch = false;
            if (n->aux >= 2) ch = ImGui::ColorPicker4("##color", (float*)&c4);
            else             ch = ImGui::ColorEdit4("##color", (float*)&c4);
            if (ch) {
                n->color = ImGui::ColorConvertFloat4ToU32(c4);
                TouchProject();
            }
            ImGui::TextDisabled("颜色值 · 预览和导出一致");
            break;
        }
        case NODE_DRAGFLOAT: {
            float r[3] = {n->sliderValue, n->sliderMin, n->sliderMax};
            ImGui::SetNextItemWidth(-1);
            if (ImGui::DragFloat3("##dragval", r, 0.1f, -100000.0f, 100000.0f,
                                  "值 %.2f / 最小 %.0f / 最大 %.0f")) {
                n->sliderValue = r[0];
                n->sliderMin = r[1];
                n->sliderMax = r[2];
                TouchProject();
            }
            ImGui::TextDisabled("当前值 / 区间");
            float sp = n->step;
            if (ImGui::DragFloat("拖拽步长", &sp, 0.01f, 0.01f, 100.0f, "%.2f")) {
                n->step = sp;
                TouchProject();
            }
            break;
        }
        case NODE_INPUTINT: {
            if (ImGui::DragInt("默认值", &n->intValue, 1, -1000000, 1000000)) TouchProject();
            float sp = n->step;
            if (ImGui::DragFloat("步进", &sp, 1.0f, 1.0f, 1000.0f, "%.0f")) {
                n->step = sp;
                TouchProject();
            }
            break;
        }
        case NODE_RADIO: {
            std::string btnText2 = n->comboItems.empty() ? "（空）" : n->comboItems;
            btnText2 += "##radioitems";
            if (ImGui::Button(btnText2.c_str(), ImVec2(-1, 0))) OpenInput(2, n);
            ImGui::TextDisabled("单选选项 · 逗号分隔");
            if (n->comboIndex < 0) n->comboIndex = 0;
            break;
        }
        case NODE_TABLE: {
            int c = n->cols;
            if (ImGui::DragInt("列数", &c, 1, 1, 16)) {
                n->cols = c;
                TouchProject();
            }
            ImGui::TextDisabled("子控件按顺序铺进单元格");
            break;
        }
        case NODE_PROGRESSBAR: {
            float pct = n->sliderValue * 100.0f;
            if (ImGui::DragFloat("进度 %", &pct, 1.0f, 0.0f, 100.0f, "%.0f%%")) {
                n->sliderValue = pct / 100.0f;
                TouchProject();
            }
            float w = n->width;
            if (ImGui::DragFloat("宽度", &w, 1.0f, 40.0f, 4000.0f, "%.0f")) {
                n->width = w;
                TouchProject();
            }
            break;
        }
        case NODE_INPUTFLOAT: {
            float v = n->sliderValue;
            if (ImGui::DragFloat("默认值", &v, 0.05f, -1e6f, 1e6f, "%.2f")) {
                n->sliderValue = v;
                TouchProject();
            }
            float sp = n->step;
            if (ImGui::DragFloat("步进", &sp, 0.01f, 0.01f, 100.0f, "%.2f")) {
                n->step = sp;
                TouchProject();
            }
            break;
        }
        case NODE_SLIDERINT:
        case NODE_DRAGINT: {
            ImGui::DragInt("当前值", &n->intValue, 1, -1000000, 1000000);
            if (ImGui::IsItemDeactivatedAfterEdit()) TouchProject();
            int lo = (int)n->sliderMin, hi = (int)n->sliderMax;
            if (ImGui::DragIntRange2("区间", &lo, &hi, 1.0f, -1000000, 1000000)) {
                n->sliderMin = (float)lo;
                n->sliderMax = (float)hi;
                TouchProject();
            }
            if (n->type == NODE_DRAGINT) {
                float sp = n->step;
                if (ImGui::DragFloat("步长", &sp, 0.1f, 0.1f, 100.0f, "%.1f")) {
                    n->step = sp;
                    TouchProject();
                }
            }
            break;
        }
        case NODE_SELECTABLE: {
            if (ImGui::Checkbox("默认选中", &n->boolValue)) TouchProject();
            float w = n->width;
            if (ImGui::DragFloat("宽度", &w, 1.0f, 40.0f, 4000.0f, "%.0f")) {
                n->width = w;
                TouchProject();
            }
            break;
        }
        case NODE_LISTBOX: {
            std::string btnText3 = n->comboItems.empty() ? "（空）" : n->comboItems;
            btnText3 += "##listboxitems";
            if (ImGui::Button(btnText3.c_str(), ImVec2(-1, 0))) OpenInput(2, n);
            ImGui::TextDisabled("列表项 · 逗号分隔");
            float wh2[2] = {n->width, n->height};
            ImGui::SetNextItemWidth(-1);
            if (ImGui::DragFloat2("##lbsize", wh2, 1.0f, 40.0f, 4000.0f, "宽 %.0f / 高 %.0f")) {
                n->width = wh2[0];
                n->height = wh2[1];
                TouchProject();
            }
            break;
        }
        case NODE_PLOTLINES: {
            ImGui::Combo("形态##plotmode", &n->aux, "折线 PlotLines\0直方图 PlotHistogram\0", 2);
            if (ImGui::IsItemDeactivatedAfterEdit()) TouchProject();
            int cnt = n->cols;
            if (ImGui::DragInt("数据点数", &cnt, 1, 6, 64)) {
                n->cols = cnt;
                TouchProject();
            }
            float wh3[2] = {n->width, n->height};
            ImGui::SetNextItemWidth(-1);
            if (ImGui::DragFloat2("##plsize", wh3, 1.0f, 40.0f, 4000.0f, "宽 %.0f / 高 %.0f")) {
                n->width = wh3[0];
                n->height = wh3[1];
                TouchProject();
            }
            break;
        }
        case NODE_CHILD: {
            float wh4[2] = {n->width, n->height};
            ImGui::SetNextItemWidth(-1);
            if (ImGui::DragFloat2("##csize", wh4, 1.0f, 40.0f, 4000.0f, "宽 %.0f / 高 %.0f")) {
                n->width = wh4[0];
                n->height = wh4[1];
                TouchProject();
            }
            ImGui::TextDisabled("带边框的子区域，可继续往里加控件");
            float al2 = n->alpha;
            if (ImGui::SliderFloat("背景不透明度##childalpha", &al2, 0.05f, 1.0f, "%.2f")) {
                n->alpha = al2;
                TouchProject();
            }
            ImGui::TextDisabled("子区域背景不透明度");
            break;
        }
        case NODE_GROUP:
            ImGui::TextDisabled("无边框分组：子控件按顺序排，用来整块移动");
            break;
        case NODE_TEXT_DISABLED:
            ImGui::TextDisabled("灰色小字，用来写注释、说明");
            break;
        case NODE_LABEL_TEXT:
            ImGui::TextDisabled("左边是灰标签，右边是值");
            break;
        case NODE_IMAGE:
        case NODE_IMAGE_BUTTON: {
            float wh5[2] = {n->width, n->height};
            ImGui::SetNextItemWidth(-1);
            if (ImGui::DragFloat2("##imgsize", wh5, 1.0f, 8.0f, 4000.0f, "宽 %.0f / 高 %.0f")) {
                n->width = wh5[0];
                n->height = wh5[1];
                TouchProject();
            }
            ImGui::TextDisabled("预览画的是占位网格，导出时传纹理");
            break;
        }
        case NODE_ARROW_BUTTON: {
            ImGui::Combo("方向##arrowdir", &n->aux, "上\0下\0左\0右\0", 4);
            if (ImGui::IsItemDeactivatedAfterEdit()) TouchProject();
            break;
        }
        case NODE_INVISIBLE_BTN: {
            float wh6[2] = {n->width, n->height};
            ImGui::SetNextItemWidth(-1);
            if (ImGui::DragFloat2("##invsize", wh6, 1.0f, 4.0f, 4000.0f, "宽 %.0f / 高 %.0f")) {
                n->width = wh6[0];
                n->height = wh6[1];
                TouchProject();
            }
            ImGui::TextDisabled("看不见但能点中：盖在图片上做热区");
            break;
        }
        case NODE_COLOR_BUTTON: {
            ImVec4 cc = ImGui::ColorConvertU32ToFloat4(n->color);
            if (ImGui::ColorEdit4("##cbcolor", (float*)&cc)) {
                n->color = ImGui::ColorConvertFloat4ToU32(cc);
                TouchProject();
            }
            float wh7[2] = {n->width, n->height};
            ImGui::SetNextItemWidth(-1);
            if (ImGui::DragFloat2("##cbsize", wh7, 1.0f, 0.0f, 4000.0f, "宽 %.0f / 高 %.0f")) {
                n->width = wh7[0];
                n->height = wh7[1];
                TouchProject();
            }
            break;
        }
        case NODE_CHECKBOX_FLAGS: {
            int bit = n->aux;
            if (ImGui::DragInt("第几位 bit", &bit, 1, 0, 30)) {
                n->aux = bit;
                TouchProject();
            }
            ImGui::TextDisabled("导出 CheckboxFlags(..., 1 << bit)");
            break;
        }
        case NODE_MENU_BAR:
            ImGui::TextDisabled("放在窗口里的第一个位置，子控件放「菜单」");
            break;
        case NODE_MENU:
            ImGui::TextDisabled("子控件是菜单项，可继续加子菜单");
            break;
        case NODE_MENU_ITEM:
            if (ImGui::Checkbox("默认选中", &n->boolValue)) TouchProject();
            ImGui::TextDisabled("导出 MenuItem，快捷键用代码行补");
            break;
        case NODE_INPUTTEXT_ML: {
            float wh8[2] = {n->width, n->height};
            ImGui::SetNextItemWidth(-1);
            if (ImGui::DragFloat2("##mlsize", wh8, 1.0f, 40.0f, 4000.0f, "宽 %.0f / 高 %.0f")) {
                n->width = wh8[0];
                n->height = wh8[1];
                TouchProject();
            }
            break;
        }
        case NODE_INPUTTEXT_HINT:
            ImGui::TextDisabled("空着时显示下面的占位提示");
            break;
        case NODE_NUM2:
        case NODE_NUM3:
        case NODE_NUM4: {
            ImGui::Combo("形态##nummode", &n->aux, "拖拽 Drag\0滑块 Slider\0输入 Input\0", 3);
            if (ImGui::IsItemDeactivatedAfterEdit()) TouchProject();
            float vals[4] = {n->vec[0], n->vec[1], n->vec[2], n->vec[3]};
            bool ch2 = false;
            if (n->type == NODE_NUM2)      ch2 = ImGui::DragFloat2("默认值##vec", vals, 0.1f);
            else if (n->type == NODE_NUM3) ch2 = ImGui::DragFloat3("默认值##vec", vals, 0.1f);
            else                           ch2 = ImGui::DragFloat4("默认值##vec", vals, 0.1f);
            if (ch2) {
                for (int k = 0; k < 4; ++k) n->vec[k] = vals[k];
                TouchProject();
            }
            if (n->aux != 2) {
                float r2[2] = {n->sliderMin, n->sliderMax};
                ImGui::SetNextItemWidth(-1);
                if (ImGui::DragFloat2("##numrange", r2, 1.0f, -1e6f, 1e6f, "最小 %.1f / 最大 %.1f")) {
                    n->sliderMin = r2[0];
                    n->sliderMax = r2[1];
                    TouchProject();
                }
            }
            if (n->aux == 0) {
                float sp2 = n->step;
                if (ImGui::DragFloat("步长", &sp2, 0.01f, 0.01f, 100.0f, "%.2f")) {
                    n->step = sp2;
                    TouchProject();
                }
            }
            break;
        }
        case NODE_SLIDER_ANGLE: {
            float ang = n->sliderValue * 57.29578f;
            if (ImGui::DragFloat("角度 deg", &ang, 1.0f, -360.0f, 360.0f, "%.0f")) {
                n->sliderValue = ang * 0.01745329f;
                TouchProject();
            }
            break;
        }
        case NODE_CODE:
            ImGui::TextWrapped("%s", n->extra.empty() ? "（空）" : n->extra.c_str());
            ImGui::TextDisabled("原样写进导出代码，缩进自动对齐");
            break;
        case NODE_DUMMY: {
            float wh9[2] = {n->width, n->height};
            ImGui::SetNextItemWidth(-1);
            if (ImGui::DragFloat2("##dumsize", wh9, 1.0f, 2.0f, 4000.0f, "宽 %.0f / 高 %.0f")) {
                n->width = wh9[0];
                n->height = wh9[1];
                TouchProject();
            }
            break;
        }
        case NODE_TEXTWRAP:
            ImGui::TextDisabled("文本会按可用宽度自动换行");
            break;
        case NODE_TREE:
            ImGui::TextDisabled("子控件是树节点内的内容");
            break;
        case NODE_TABBAR:
            ImGui::TextDisabled("每个子节点的名字就是标签页名");
            ImGui::TextDisabled("选中页（缩进块）再加控件");
            break;
        case NODE_WINDOW: {
            float wh[2] = {n->width, n->height};
            ImGui::SetNextItemWidth(-1);
            if (ImGui::DragFloat2("##winsize", wh, 1.0f, 20.0f, 4000.0f, "宽 %.0f / 高 %.0f")) {
                n->width = wh[0];
                n->height = wh[1];
                n->applySizeOnce = true;
                TouchProject();
            }
            ImGui::TextDisabled("窗口初始尺寸");
            if (ImGui::Checkbox("无标题栏", &n->noTitleBar)) TouchProject();
            if (ImGui::Checkbox("禁止缩放", &n->noResize)) TouchProject();
            if (ImGui::Checkbox("禁止折叠", &n->noCollapse)) TouchProject();
            if (ImGui::Checkbox("锁定位置", &n->noMove)) TouchProject();
            if (ImGui::Checkbox("隐藏滚动条", &n->noScrollbar)) TouchProject();
            if (ImGui::Checkbox("按内容自动收缩", &n->autoResize)) TouchProject();
            if (ImGui::Checkbox("右上角可关闭", &n->closable)) {
                if (n->closable) n->boolValue = true;
                TouchProject();
            }
            if (n->closable)
                ImGui::TextDisabled("点 X 只会在预览里闪一下，导出带 open 变量");
            float al = n->alpha;
            if (ImGui::SliderFloat("背景不透明度##winalpha", &al, 0.05f, 1.0f, "%.2f")) {
                n->alpha = al;
                TouchProject();
            }
            ImGui::TextDisabled("窗口背景不透明度");
            break;
        }
        default:
            break;
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.52f, 0.62f, 0.78f, 1.0f), "效果");

    if (ImGui::Checkbox("置灰禁用（不可交互）", &n->disabled)) TouchProject();

    {
        std::string tb = n->tip.empty() ? "（无悬停提示）" : n->tip;
        size_t nl2 = tb.find('\n');
        if (nl2 != std::string::npos) tb = tb.substr(0, nl2) + " …";
        if (tb.size() > 46) tb = tb.substr(0, 46) + " …";
        tb += "##tipbtn";
        if (ImGui::Button(tb.c_str(), ImVec2(-1, 0))) OpenInput(4, n);
        ImGui::TextDisabled("鼠标/手指悬停时浮出的提示");
    }

    if (n->type == NODE_LABEL_TEXT || n->type == NODE_INPUTTEXT_HINT || n->type == NODE_CODE) {
        std::string shown = n->extra.empty() ? "（空）" : n->extra;
        size_t nl = shown.find('\n');
        if (nl != std::string::npos) shown = shown.substr(0, nl) + " …";
        if (shown.size() > 60) shown = shown.substr(0, 60) + " …";
        shown += "##extrabtn";
        if (ImGui::Button(shown.c_str(), ImVec2(-1, 0))) OpenInput(5, n);
        ImGui::TextDisabled(n->type == NODE_LABEL_TEXT ? "标签右侧的值"
                            : n->type == NODE_INPUTTEXT_HINT ? "输入框占位提示"
                            : "要原样输出的 C++ 代码");
    }

    ImGui::Spacing();
    ImGui::Separator();
    if (ImGui::Button("添加常用中文标签")) ImGui::OpenPopup("quicklabel");
    if (ImGui::BeginPopup("quicklabel")) {
        const char* presets[] = {"开火", "自瞄", "透视", "速度", "跳跃",
                                 "距离", "启用", "关闭", "状态", "设置"};
        for (int i = 0; i < 10; ++i) {
            if (ImGui::Selectable(presets[i])) {
                PushUndo();
                n->label = presets[i];
                TouchProject();
                ImGui::CloseCurrentPopup();
            }
        }
        ImGui::EndPopup();
    }
}

// ============================ 状态栏 ============================
static void CountNodes(const Node& n, int* c) {
    (*c)++;
    for (size_t i = 0; i < n.children.size(); ++i) CountNodes(n.children[i], c);
}

void Editor::DrawStatusBar() {
    ImGui::Separator();
    if (statusTime_ > 0.0f && !status_.empty()) {
        ImGui::TextColored(ImVec4(0.35f, 0.80f, 0.45f, 1.0f), "%s", status_.c_str());
    } else {
        ImGui::TextDisabled("就绪 · %s", workDir_.c_str());
    }

    int count = 0;
    for (size_t i = 0; i < roots_.size(); ++i) CountNodes(roots_[i], &count);

    ImGui::SameLine();
    ImGui::TextDisabled("｜ %d 个控件", count);

    Node* sel = Selected();
    ImGui::SameLine();
    if (sel) {
        ImGui::TextColored(ImVec4(0.35f, 0.62f, 0.98f, 1.0f), "｜ 选中：%s",
                           sel->label.empty() ? NodeName(sel->type) : sel->label.c_str());
    } else {
        ImGui::TextDisabled("｜ 未选中");
    }

    ImGui::SameLine();
    ImGui::TextDisabled("｜ 预览 %.0f%%", previewZoom_ * 100.0f);

    if (playMode_) {
        ImGui::SameLine();
        ImGui::TextColored(ImVec4(1.0f, 0.78f, 0.25f, 1.0f), "｜ 试玩中，画布已锁定");
    }
}

// ============================ 交互 ============================
Node* Editor::Selected() { return FindNode(roots_, selectedId_); }

void Editor::SelectNode(int id) {
    selectedId_ = id;
    selIds_.clear();
    if (id >= 0) selIds_.push_back(id);
    previewDirty_ = true;
    bufOwner_ = -1;  // 触发一次属性缓冲刷新
}

void Editor::AddNode(int type) {
    PushUndo();

    Node n;
    n.id = nextId_++;
    n.type = type;
    n.label = std::string(NodeName(type)) + std::to_string(n.id);

    switch (type) {
        case NODE_BUTTON:
            n.width = 160.0f;
            n.height = 32.0f;
            break;
        case NODE_WINDOW:
            n.width = 320.0f;
            n.height = 300.0f;
            n.posX = 60.0f + (float)(nextId_ % 5) * 30.0f;
            n.posY = 60.0f + (float)(nextId_ % 5) * 30.0f;
            break;
        case NODE_CHECKBOX:
            n.varName = "flag_" + std::to_string(n.id);
            break;
        case NODE_SLIDER:
            n.varName = "value_" + std::to_string(n.id);
            n.sliderMin = 0.0f;
            n.sliderMax = 10.0f;
            n.sliderValue = 5.0f;
            break;
        case NODE_INPUTTEXT:
            n.varName = "text_" + std::to_string(n.id);
            break;
        case NODE_COMBO:
            n.varName = "choice_" + std::to_string(n.id);
            n.comboItems = "选项1,选项2,选项3";
            break;
        case NODE_COLOREDIT3:
            n.varName = "color_" + std::to_string(n.id);
            break;
        case NODE_DRAGFLOAT:
            n.varName = "drag_" + std::to_string(n.id);
            n.sliderMin = 0.0f;
            n.sliderMax = 100.0f;
            n.sliderValue = 20.0f;
            n.step = 0.5f;
            break;
        case NODE_INPUTINT:
            n.varName = "count_" + std::to_string(n.id);
            n.intValue = 10;
            n.step = 1.0f;
            n.sliderMin = 0.0f;
            n.sliderMax = 1000.0f;
            break;
        case NODE_RADIO:
            n.varName = "mode_" + std::to_string(n.id);
            n.comboItems = "关闭,开启";
            n.comboIndex = 0;
            break;
        case NODE_TABLE:
            n.cols = 2;
            n.label = "表格";
            break;
        case NODE_TREE:
            n.label = "树节点";
            break;
        case NODE_PROGRESSBAR:
            n.varName = "progress_" + std::to_string(n.id);
            n.sliderValue = 0.45f;
            n.width = 220.0f;
            break;
        case NODE_TEXTWRAP:
            n.label = "这一段文字会自动换行，用来写说明、警告或者长句";
            break;
        case NODE_INPUTFLOAT:
            n.varName = "amount_" + std::to_string(n.id);
            n.sliderValue = 1.0f;
            n.step = 0.1f;
            break;
        case NODE_SLIDERINT:
            n.varName = "count_" + std::to_string(n.id);
            n.intValue = 50;
            n.sliderMin = 0.0f;
            n.sliderMax = 100.0f;
            break;
        case NODE_DRAGINT:
            n.varName = "num_" + std::to_string(n.id);
            n.intValue = 10;
            n.sliderMin = 0.0f;
            n.sliderMax = 100.0f;
            n.step = 1.0f;
            break;
        case NODE_SELECTABLE:
            n.varName = "selected_" + std::to_string(n.id);
            n.width = 200.0f;
            break;
        case NODE_LISTBOX:
            n.varName = "pick_" + std::to_string(n.id);
            n.comboItems = "第一项,第二项,第三项";
            n.width = 200.0f;
            n.height = 120.0f;
            break;
        case NODE_PLOTLINES:
            n.cols = 24;
            n.width = 240.0f;
            n.height = 70.0f;
            break;
        case NODE_CHILD:
            n.label = "子区域";
            n.width = 280.0f;
            n.height = 160.0f;
            break;
        case NODE_GROUP:
            n.label = "分组";
            break;
        case NODE_TEXT_DISABLED:
            n.label = "这里是一段说明文字";
            break;
        case NODE_LABEL_TEXT:
            n.label = T("标签");
            n.extra = "值";
            break;
        case NODE_IMAGE:
        case NODE_IMAGE_BUTTON:
            n.label = "图片";
            n.width = 160.0f;
            n.height = 110.0f;
            break;
        case NODE_ARROW_BUTTON:
            n.label = "箭头";
            break;
        case NODE_INVISIBLE_BTN:
            n.label = "隐形按钮";
            n.width = 120.0f;
            n.height = 40.0f;
            break;
        case NODE_COLOR_BUTTON:
            n.label = "颜色块";
            n.color = IM_COL32(76, 139, 245, 255);
            n.width = 44.0f;
            n.height = 44.0f;
            break;
        case NODE_CHECKBOX_FLAGS:
            n.varName = "flags_" + std::to_string(n.id);
            n.label = "标志";
            n.aux = 0;
            break;
        case NODE_MENU_BAR:
            n.label = "菜单栏";
            break;
        case NODE_MENU:
            n.label = "文件";
            break;
        case NODE_MENU_ITEM:
            n.varName = "menuPick_" + std::to_string(n.id);
            n.label = "菜单项";
            break;
        case NODE_INPUTTEXT_ML:
            n.varName = "multiline_" + std::to_string(n.id);
            n.width = 280.0f;
            n.height = 90.0f;
            break;
        case NODE_INPUTTEXT_HINT:
            n.varName = "hinted_" + std::to_string(n.id);
            n.extra = "在这里输入…";
            break;
        case NODE_NUM2:
        case NODE_NUM3:
        case NODE_NUM4: {
            int cnt = (type == NODE_NUM2) ? 2 : (type == NODE_NUM3) ? 3 : 4;
            n.varName = "vec" + std::to_string(cnt) + "_" + std::to_string(n.id);
            n.aux = 0;
            n.step = 0.5f;
            n.sliderMin = 0.0f;
            n.sliderMax = 100.0f;
            n.vec[0] = 1.0f;
            n.vec[1] = 2.0f;
            if (cnt > 2) n.vec[2] = 3.0f;
            if (cnt > 3) n.vec[3] = 4.0f;
            break;
        }
        case NODE_SLIDER_ANGLE:
            n.varName = "angle_" + std::to_string(n.id);
            n.sliderMin = -180.0f;
            n.sliderMax = 180.0f;
            n.sliderValue = 45.0f;
            break;
        case NODE_CODE:
            n.label = "代码行";
            n.extra = "// 在这里写任意 ImGui 调用";
            break;
        case NODE_DUMMY:
            n.label = "占位块";
            n.width = 120.0f;
            n.height = 40.0f;
            break;
        case NODE_TABBAR: {
            n.label = "标签页";
            // 默认给两个空标签页，省得加完还要自己造
            for (int i = 1; i <= 2; ++i) {
                Node tab;
                tab.id = nextId_++;
                tab.type = NODE_INDENT;
                tab.label = "页" + std::to_string(i);
                n.children.push_back(tab);
            }
            break;
        }
        default:
            break;
    }

    Node* sel = Selected();
    bool intoContainer = (sel != nullptr) && kNodeTypes[sel->type].container && type != NODE_WINDOW;

    if (intoContainer) {
        sel->children.push_back(n);
    } else if (sel != nullptr) {
        std::vector<Node>* sib = FindSiblings(roots_, sel->id);
        if (sib) {
            for (size_t i = 0; i < sib->size(); ++i) {
                if (sib->at(i).id == sel->id) {
                    sib->insert(sib->begin() + i + 1, n);
                    break;
                }
            }
        } else {
            roots_.push_back(n);
        }
    } else {
        roots_.push_back(n);
    }

    // 菜单栏必须是窗口的第一个子控件才画得出来，加进来就自动挪到最前
    if (type == NODE_MENU_BAR) {
        std::vector<Node>* sib = FindSiblings(roots_, n.id);
        if (sib && !sib->empty()) {
            for (size_t i = 0; i < sib->size(); ++i) {
                if (sib->at(i).id == n.id && i > 0) {
                    Node tmp = sib->at(i);
                    sib->erase(sib->begin() + i);
                    sib->insert(sib->begin(), tmp);
                    break;
                }
            }
        }
    }

    SelectNode(n.id);
    TouchProject();
    status_ = std::string("已添加 ") + NodeName(type);
    statusTime_ = 1.5f;
}

void Editor::MoveSelected(int delta) {
    Node* n = Selected();
    if (!n) return;
    std::vector<Node>* sib = FindSiblings(roots_, n->id);
    if (!sib) return;

    int idx = -1;
    for (size_t i = 0; i < sib->size(); ++i) {
        if (sib->at(i).id == n->id) {
            idx = (int)i;
            break;
        }
    }
    if (idx < 0) return;

    int target = idx + delta;
    if (target < 0 || target >= (int)sib->size()) {
        status_ = delta < 0 ? "已经在最上面" : "已经在最下面";
        statusTime_ = 1.5f;
        return;
    }

    PushUndo();
    Node tmp = sib->at(idx);
    sib->erase(sib->begin() + idx);
    sib->insert(sib->begin() + target, tmp);
    TouchProject();
}

void Editor::DuplicateSelected() {
    Node* n = Selected();
    if (!n) return;
    std::vector<Node>* sib = FindSiblings(roots_, n->id);
    if (!sib) return;

    int idx = -1;
    for (size_t i = 0; i < sib->size(); ++i) {
        if (sib->at(i).id == n->id) {
            idx = (int)i;
            break;
        }
    }
    if (idx < 0) return;

    PushUndo();
    Node copy = CloneNodeWithNewIds(sib->at(idx), &nextId_);
    sib->insert(sib->begin() + idx + 1, copy);
    SelectNode(copy.id);
    TouchProject();
    status_ = "已复制";
    statusTime_ = 1.5f;
}

void Editor::ToggleSelect(int id) {
    if (id < 0) return;
    for (size_t i = 0; i < selIds_.size(); ++i) {
        if (selIds_[i] == id) {
            selIds_.erase(selIds_.begin() + i);
            selectedId_ = selIds_.empty() ? -1 : selIds_.back();
            previewDirty_ = true;
            return;
        }
    }
    selIds_.push_back(id);
    selectedId_ = id;
    previewDirty_ = true;
}

void Editor::DeleteSelectedBatch() {
    if (selIds_.empty()) return;
    PushUndo();
    std::vector<int> ids = selIds_;
    int n = 0;
    for (size_t i = 0; i < ids.size(); ++i) {
        if (!FindNode(roots_, ids[i])) continue;
        RemoveNode(roots_, ids[i]);
        ++n;
    }
    selIds_.clear();
    selectedId_ = -1;
    TouchProject();
    status_ = "已删除 " + std::to_string(n) + " 个控件";
    statusTime_ = 1.8f;
}

void Editor::DuplicateSelectedBatch() {
    if (selIds_.empty()) return;
    PushUndo();
    std::vector<int> made;
    // 逐个复制到各自父级的同一位置后面：复制顺序稳定，兄弟顺序不会乱
    std::vector<int> ids = selIds_;
    for (size_t k = 0; k < ids.size(); ++k) {
        Node* n = FindNode(roots_, ids[k]);
        if (!n) continue;
        std::vector<Node>* sib = FindSiblings(roots_, n->id);
        if (!sib) continue;
        int idx = -1;
        for (size_t i = 0; i < sib->size(); ++i)
            if (sib->at(i).id == n->id) { idx = (int)i; break; }
        if (idx < 0) continue;
        Node copy = CloneNodeWithNewIds(sib->at(idx), &nextId_);
        made.push_back(copy.id);
        sib->insert(sib->begin() + idx + 1, copy);
    }
    selIds_ = made;
    selectedId_ = made.empty() ? -1 : made.back();
    TouchProject();
    status_ = "已复制 " + std::to_string(made.size()) + " 个控件";
    statusTime_ = 1.8f;
}

int Editor::BindSelectedToVar(const std::string& varName) {
    if (varName.empty() || selIds_.empty()) return 0;
    VarDecl* d = FindVar(varName);
    if (!d) return 0;
    int hit = 0;
    for (size_t k = 0; k < selIds_.size(); ++k) {
        Node* n = FindNode(roots_, selIds_[k]);
        if (!n || !kNodeTypes[n->type].stateful) continue;
        int need = VarKindFromNodeType(n->type);
        if (need < 0) continue;
        if (!VarKindCompatible(d->kind, need)) continue;   // 类型不合的不硬绑
        n->bindVarName = varName;
        ++hit;
    }
    if (hit) TouchProject();
    return hit;
}

void Editor::DeleteSelected() {
    Node* n = Selected();
    if (!n) return;
    int id = n->id;
    PushUndo();
    RemoveNode(roots_, id);
    selectedId_ = -1;
    TouchProject();
    status_ = "已删除";
    statusTime_ = 1.5f;
}

// ============================ 导出 ============================
void Editor::ExportToFile(int kind) {
    std::string text;
    std::string filename;
    switch (kind) {
        case 0:
            text = codegen::Snippet(roots_, &style_, &vars_);
            filename = "menu_snippet.cpp";
            break;
        case 1:
            text = codegen::FullDemo(roots_, &style_, &vars_);
            filename = "menu_demo.cpp";
            break;
        case 2:
            text = codegen::ModuleHeader(roots_, &vars_, &style_);
            filename = "imgui_menu.h";
            break;
        case 3:
            text = codegen::ModuleSource(roots_, &vars_, &style_);
            filename = "imgui_menu.cpp";
            break;
        default:
            return;
    }

    std::string dir = workDir_ + "/exports";
    EnsureDirLocal(dir);
    std::string path = dir + "/" + filename;

    std::ofstream f(path.c_str(), std::ios::binary);
    if (!f.good()) {
        status_ = "写入失败：" + path;
        statusTime_ = 3.0f;
        return;
    }
    f << text;
    f.close();

    // 素材一起带走：导出的代码注释里写了 assets/xxx，文件得在同一份目录里
    ScanAssets();
    if (!assets_.empty()) {
        std::string adir = dir + "/assets";
        EnsureDirLocal(dir);
        EnsureDirLocal(adir);
        int copied = 0;
        for (size_t i = 0; i < assets_.size(); ++i) {
            std::ifstream src((assetsDir() + "/" + assets_[i].name).c_str(), std::ios::binary);
            if (!src.good()) continue;
            std::ofstream dst((adir + "/" + assets_[i].name).c_str(), std::ios::binary);
            if (!dst.good()) continue;
            dst << src.rdbuf();
            ++copied;
        }
        if (copied > 0) {
            // 顺手写一份清单：哪些素材、多大、被哪些控件引用
            std::ofstream man((adir + "/README.md").c_str(), std::ios::binary);
            if (man) {
                man << "# 素材清单\n\n";
                man << "由 ImGui 原生可视化编辑器导出，代码注释里的 `assets/xxx` 都指这里的文件。\n";
                man << "纹理需要你自己加载（stb_image / AImageDecoder 等），编辑器不代管加载器。\n\n";
                man << "| 文件 | 尺寸 | 体积 | 引用控件 |\n";
                man << "| --- | --- | --- | --- |\n";
                for (size_t i = 0; i < assets_.size(); ++i) {
                    const AssetInfo& a = assets_[i];
                    std::string users;
                    std::function<void(const std::vector<Node>&)> walk2 = [&](const std::vector<Node>& list) {
                        for (size_t k = 0; k < list.size(); ++k) {
                            if (list[k].extra == a.name &&
                                (list[k].type == NODE_IMAGE || list[k].type == NODE_IMAGE_BUTTON)) {
                                if (!users.empty()) users += "、";
                                users += list[k].label.empty() ? std::string("图片") : list[k].label;
                            }
                            walk2(list[k].children);
                        }
                    };
                    walk2(roots_);
                    if (users.empty()) users = "（未引用）";
                    char dims[32];
                    if (a.w > 0) std::snprintf(dims, sizeof(dims), "%d×%d", a.w, a.h);
                    else std::snprintf(dims, sizeof(dims), "—");
                    char kb[32];
                    std::snprintf(kb, sizeof(kb), "%.0f KB", a.size / 1024.0);
                    man << "| " << a.name << " | " << dims << " | " << kb << " | " << users << " |\n";
                }
                std::string font = CurrentCustomFontPath();
                if (!font.empty()) {
                    size_t sl = font.find_last_of('/');
                    man << "\n字体：工程当前用自选字体 `" << (sl == std::string::npos ? font : font.substr(sl + 1))
                        << "`，导出后需自行打包进 APK 的 assets 再加载。\n";
                }
            }
            status_ = "已导出 " + filename + "，素材 " + std::to_string(copied) + " 个";
            statusTime_ = 3.0f;
            exportPath_ = path;
            return;
        }
    }

    exportPath_ = path;
    status_ = "已导出 " + filename;
    statusTime_ = 3.0f;
}

// ============================ 撤销 / 重做 ============================
void Editor::PushUndo() {
    SyncScene();
    Snapshot snap;
    snap.roots = roots_;
    snap.vars = vars_;
    snap.scenes = scenes_;
    snap.activeScene = activeScene_;
    snap.selectedId = selectedId_;
    snap.nextId = nextId_;
    undoStack_.push_back(snap);
    if (undoStack_.size() > 60) undoStack_.erase(undoStack_.begin());
    redoStack_.clear();
}

void Editor::DoUndo() {
    if (undoStack_.empty()) {
        status_ = "没有可撤销的操作";
        statusTime_ = 1.5f;
        return;
    }
    Snapshot cur;
    cur.roots = roots_;
    cur.vars = vars_;
    cur.selectedId = selectedId_;
    cur.nextId = nextId_;
    redoStack_.push_back(cur);

    const Snapshot& prev = undoStack_.back();
    roots_ = prev.roots;
    vars_ = prev.vars;
    scenes_ = prev.scenes;
    activeScene_ = prev.activeScene;
    if (scenes_.empty()) { Scene sc; sc.name = "场景 1"; sc.roots = roots_; scenes_.push_back(sc); activeScene_ = 0; }
    if (activeScene_ < 0 || activeScene_ >= (int)scenes_.size()) activeScene_ = 0;
    roots_ = scenes_[activeScene_].roots;
    selectedId_ = prev.selectedId;
    nextId_ = prev.nextId;
    undoStack_.pop_back();

    if (selectedId_ >= 0 && FindNode(roots_, selectedId_) == nullptr) selectedId_ = -1;
    {
        std::vector<int> keep;
        for (size_t i = 0; i < selIds_.size(); ++i)
            if (FindNode(roots_, selIds_[i])) keep.push_back(selIds_[i]);
        selIds_ = keep;
        if (!selIds_.empty()) selectedId_ = selIds_.back();
    }
    if (undoStack_.size() > 0 && nextId_ < 1) nextId_ = 1;
    bufOwner_ = -1;
    TouchProject();
    status_ = "已撤销";
    statusTime_ = 1.5f;
}

void Editor::DoRedo() {
    if (redoStack_.empty()) {
        status_ = "没有可重做的操作";
        statusTime_ = 1.5f;
        return;
    }
    Snapshot cur;
    cur.roots = roots_;
    cur.vars = vars_;
    cur.selectedId = selectedId_;
    cur.nextId = nextId_;
    undoStack_.push_back(cur);

    const Snapshot& nxt = redoStack_.back();
    roots_ = nxt.roots;
    vars_ = nxt.vars;
    scenes_ = nxt.scenes;
    activeScene_ = nxt.activeScene;
    if (scenes_.empty()) { Scene sc; sc.name = "场景 1"; sc.roots = roots_; scenes_.push_back(sc); activeScene_ = 0; }
    if (activeScene_ < 0 || activeScene_ >= (int)scenes_.size()) activeScene_ = 0;
    roots_ = scenes_[activeScene_].roots;
    selectedId_ = nxt.selectedId;
    nextId_ = nxt.nextId;
    redoStack_.pop_back();

    if (selectedId_ >= 0 && FindNode(roots_, selectedId_) == nullptr) selectedId_ = -1;
    {
        std::vector<int> keep;
        for (size_t i = 0; i < selIds_.size(); ++i)
            if (FindNode(roots_, selIds_[i])) keep.push_back(selIds_[i]);
        selIds_ = keep;
        if (!selIds_.empty()) selectedId_ = selIds_.back();
    }
    bufOwner_ = -1;
    TouchProject();
    status_ = "已重做";
    statusTime_ = 1.5f;
}

// ============================ 虚拟键盘 ============================
// NativeActivity 是 hasCode=false 的纯 native 壳，没有 Java 层的 View/InputConnection，
// 系统输入法提交的文本根本进不到 native。所以这里自己画一个键盘：
// 点一下就把字符追加进缓冲，最后「完成」时写回节点。
namespace {

// 6 页 × 40 项（混了单字和高频两字词，点一下能插入多个字）
const char* const kHanPages[6][40] = {
    {"开","关","启","停","设","置","保","存","加","载",
     "删","除","重","置","显","示","隐","藏","刷","新",
     "导","出","导","入","生","成","复","制","粘","贴",
     "撤","销","重","做","确","定","取","消","返","回"},

    {"开火","自瞄","透视","速度","跳跃","距离","范围","角度","瞄准","射击",
     "攻击","防御","血量","护甲","魔法","技能","冷却","等级","经验","金币",
     "奖励","任务","目标","敌人","队友","位置","坐标","方向","高度","重力",
     "飞行","隐身","无敌","传送","加速","减速","锁定","追踪","切换","重置"},

    {"状态","信息","提示","警告","错误","成功","失败",T("加载"),"进度","结果",
     "等待","就绪","在线","离线","连接","断开","同步","缓存","内存","网络",
     "延迟","帧率","性能","优化","默认","自定义","高级","基础","设置","显示",
     "全部","部分","详细","简化",T("刷新"),"重载",T("保存"),T("应用"),"恢复",T("完成")},

    {"零","一","二","三","四","五","六","七","八","九",
     "十","百","千","万","秒","分","时","天","周","月",
     "年","倍","次","个","米","度","点","最大值","最小值","平均值",
     T("当前"),"总值","上限","下限","范围","数值","数量","间隔","时长","次数"},

    {"红","橙","黄","绿","青","蓝","紫","粉","黑","白",
     "灰","深","浅","亮","暗","透明","颜色","渐变","描边","阴影",
     T("圆角"),T("边框"),"背景","前景",T("字体"),"字号","粗体","斜体","对齐",T("居中"),
     "左对齐","右对齐","顶部","底部","内部","外部",T("间距"),"边距","宽度","高度"},

    {"菜单","面板","按钮","滑动","复选","输入","下拉","列表","窗口",T("标签"),
     "图标","分组","选项","参数","配置","文件","路径","名称","版本","作者",
     "帮助","关于","更新",T("日志"),"模式","主题","语言","快捷","工具","插件",
     "模块","功能","特性","项目","工程",T("保存"),"导出",T("预览"),"运行","调试"}
};

const int kHanPageCount = 6;

} // namespace

void Editor::DrawVirtualKeyboard() {
    if (!kbOpen_) return;

    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x * 0.94f, io.DisplaySize.y * 0.70f),
                             ImGuiCond_Always);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.03f, io.DisplaySize.y * 0.26f),
                            ImGuiCond_Always);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoResize | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoCollapse | ImGuiWindowFlags_NoSavedSettings;
    ImGui::Begin("输入文本##kb", nullptr, flags);

    const char* tip = (kbTarget_ == 6) ? (nameEditWhat_ == 1 ? "编辑场景名" : "编辑变量名")
                    : (kbTarget_ == 0) ? "编辑标签"
                    : (kbTarget_ == 1) ? "编辑变量名"
                    : (kbTarget_ == 2) ? "编辑下拉选项"
                    : (kbTarget_ == 4) ? "编辑悬停提示"
                    : "编辑附加文本";
    ImGui::TextColored(ImVec4(0.30f, 0.55f, 0.96f, 1.0f), "%s", tip);

    ImGui::BeginChild("##kbtxt", ImVec2(0, ImGui::GetTextLineHeight() * 2.3f),
                      ImGuiChildFlags_Border);
    ImGui::TextWrapped("%s|", kbText_.c_str());
    ImGui::EndChild();

    if (ImGui::Button("英文 / 符号")) kbHanTab_ = false;
    ImGui::SameLine();
    if (ImGui::Button("汉字")) kbHanTab_ = true;
    ImGui::SameLine();
    ImGui::TextDisabled("共 %d 字节", (int)kbText_.size());

    float availW = ImGui::GetContentRegionAvail().x;
    float bh = ImGui::GetTextLineHeight() * 1.8f;
    if (bh < 44.0f * uiScale_) bh = 44.0f * uiScale_;

    auto put = [&](const char* t) {
        if (kbText_.size() < 220) kbText_ += t;
    };
    auto backspace = [&]() {
        if (kbText_.empty()) return;
        size_t i = kbText_.size() - 1;
        while (i > 0 && ((unsigned char)kbText_[i] & 0xC0) == 0x80) --i;
        kbText_.erase(i);
    };

    if (!kbHanTab_) {
        const float gap = 4.0f;
        float bw = (availW - 9.0f * gap) / 10.0f;
        const char* rows[4] = {"1234567890", "qwertyuiop", "asdfghjkl", "zxcvbnm"};
        for (int r = 0; r < 4; ++r) {
            int cnt = (int)strlen(rows[r]);
            for (int i = 0; i < cnt; ++i) {
                char ch = rows[r][i];
                if (ch >= 'a' && ch <= 'z' && kbShift_) ch = (char)(ch - 32);
                char txt[2] = {ch, 0};
                ImGui::PushID(r * 100 + i);
                if (ImGui::Button(txt, ImVec2(bw, bh))) put(txt);
                ImGui::PopID();
                if (i + 1 < cnt) ImGui::SameLine(0, gap);
            }
            if (r == 3) {
                ImGui::SameLine(0, gap);
                if (ImGui::Button(kbShift_ ? "大写" : "小写", ImVec2(bw, bh))) kbShift_ = !kbShift_;
                ImGui::SameLine(0, gap);
                if (ImGui::Button("退格", ImVec2(bw * 1.5f, bh))) backspace();
            }
        }
        const char* sym = "-_./:;?!@#*";
        int scnt = (int)strlen(sym);
        for (int i = 0; i < scnt; ++i) {
            char txt[2] = {sym[i], 0};
            ImGui::PushID(900 + i);
            if (ImGui::Button(txt, ImVec2(bw, bh))) put(txt);
            ImGui::PopID();
            if (i + 1 < scnt) ImGui::SameLine(0, gap);
        }
        ImGui::SameLine(0, gap);
        if (ImGui::Button("空格", ImVec2(bw * 3.0f + gap * 2.0f, bh))) put(" ");
    } else {
        float pw = (availW - 5.0f * 6.0f) / 6.0f;
        for (int i = 0; i < kHanPageCount; ++i) {
            ImGui::PushID(i);
            bool cur = (i == kbPage_);
            if (cur) ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.30f, 0.55f, 0.96f, 1.0f));
            char nm[8];
            snprintf(nm, sizeof(nm), "%d", i + 1);
            if (ImGui::Button(nm, ImVec2(pw, bh * 0.78f))) kbPage_ = i;
            if (cur) ImGui::PopStyleColor();
            ImGui::PopID();
            if (i + 1 < kHanPageCount) ImGui::SameLine(0, 6.0f);
        }

        int page = kbPage_;
        if (page < 0) page = 0;
        if (page >= kHanPageCount) page = kHanPageCount - 1;

        const float gap = 4.0f;
        float hw = (availW - 9.0f * gap) / 10.0f;
        for (int i = 0; i < 40; ++i) {
            const char* ch = kHanPages[page][i];
            if (!ch || !ch[0]) continue;
            ImGui::PushID(page * 100 + i);
            if (ImGui::Button(ch, ImVec2(hw, bh))) put(ch);
            ImGui::PopID();
            if (i % 10 != 9) ImGui::SameLine(0, gap);
        }
    }

    ImGui::Spacing();
    ImGui::Separator();
    float bw2 = (availW - 8.0f * 2.0f) / 3.0f;
    if (ImGui::Button(T("清空"), ImVec2(bw2 * 0.6f, bh))) kbText_.clear();
    ImGui::SameLine();
    if (ImGui::Button(T("取消"), ImVec2(bw2 * 0.6f, bh))) kbOpen_ = false;
    ImGui::SameLine();
    if (ImGui::Button(T("完成"), ImVec2(bw2 * 1.2f, bh))) {
        if (kbTarget_ == 6) {
            PushUndo();
            std::string v;
            for (size_t i = 0; i < kbText_.size(); ++i) {
                char c = kbText_[i];
                if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (c >= '0' && c <= '9') || c == '_')
                    v += c;
            }
            if (nameEditWhat_ == 1) {
                if (varEditIdx_ >= 0 && varEditIdx_ < (int)scenes_.size()) scenes_[varEditIdx_].name = v;
            } else if (varEditIdx_ >= 0 && varEditIdx_ < (int)vars_.size()) {
                vars_[varEditIdx_].name = v;
            }
            TouchProject();
            status_ = (nameEditWhat_ == 1) ? "场景名已更新" : "变量名已更新";
            statusTime_ = 1.5f;
        } else {
        Node* n = FindNode(roots_, kbNodeId_);
        if (n) {
            PushUndo();
            if (kbTarget_ == 4) n->tip = kbText_;
            else if (kbTarget_ == 5) n->extra = kbText_;
            else if (kbTarget_ == 0) n->label = kbText_;
            else if (kbTarget_ == 1) {
                std::string v;
                for (size_t i = 0; i < kbText_.size(); ++i) {
                    char c = kbText_[i];
                    if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                        (c >= '0' && c <= '9') || c == '_')
                        v += c;
                }
                n->varName = v;   // 变量名只留合法标识符字符
            } else {
                n->comboItems = kbText_;
            }
            bufOwner_ = -1;
            TouchProject();
            status_ = "文本已更新";
            statusTime_ = 1.5f;
        }
        }
        kbOpen_ = false;
    }

    ImGui::End();
}

// ======================= 输入条光标：UTF-8 小工具 =======================
// 光标必须停在字符边界上，否则会在半个汉字中间画竖线
static int U8Next(const std::string& s, int i) {
    if (i < 0) return 0;
    if (i >= (int)s.size()) return (int)s.size();
    unsigned char c = (unsigned char)s[i];
    int n = 1;
    if ((c >> 5) == 0x06) n = 2;
    else if ((c >> 4) == 0x0E) n = 3;
    else if ((c >> 3) == 0x1E) n = 4;
    int r = i + n;
    return r > (int)s.size() ? (int)s.size() : r;
}
static int U8Prev(const std::string& s, int i) {
    if (i <= 0) return 0;
    int p = i - 1;
    while (p > 0 && ((unsigned char)s[p] & 0xC0) == 0x80) --p;
    return p;
}
static int U8Snap(const std::string& s, int i) {
    if (i < 0) return 0;
    if (i > (int)s.size()) i = (int)s.size();
    int p = i;
    while (p > 0 && p < (int)s.size() && ((unsigned char)s[p] & 0xC0) == 0x80) --p;
    return (p == i) ? i : p;
}

// 输入法改了文本以后，用「公共前缀 + 公共后缀」反推插入点落在了哪里。
// 在中间粘一段、上屏一个词、删一个字，都会得到正确的光标位置。
static void UpdateCaretFromLive(const std::string& live, int& caret, std::string& last) {
    if (live == last) return;                  // 文本没变就绝不动光标，否则每帧都会被推到末尾
    if (last.empty() && caret == 0) {          // 第一次
        last = live;
        caret = (int)live.size();
        return;
    }
    size_t o = last.size(), n = live.size();
    size_t p = 0;
    while (p < o && p < n && last[p] == live[p]) ++p;
    size_t q = 0;
    while (q < o - p && q < n - p && last[o - 1 - q] == live[n - 1 - q]) ++q;
    int c = (int)(p + (n - p - q));
    last = live;
    caret = U8Snap(live, c);
}

// 单行显示文本，在插入点位置画一根闪烁竖线；宽度不够就掐头/掐尾并加省略号
// 每个字符边界的位置（相对文字起点），供「点一下把光标放这儿」用
static std::vector<float> g_caretX;
static std::vector<int> g_caretB;
static int CaretFromX(float x) {
    if (g_caretX.empty()) return -1;
    int best = g_caretB[0];
    float bd = 1e30f;
    for (size_t i = 0; i < g_caretX.size(); ++i) {
        float d = g_caretX[i] - x;
        if (d < 0) d = -d;
        if (d < bd) { bd = d; best = g_caretB[i]; }
    }
    return best;
}

static void DrawTextWithCaret(const std::string& text, int caret, float budget) {
    int c = U8Snap(text, caret);

    // 掐头：插入点左边最多占 60% 宽
    float headBudget = budget * 0.6f;
    float headW = 0.0f;
    int start = c;
    while (start > 0) {
        int prev = U8Prev(text, start);
        float cw = ImGui::CalcTextSize(text.substr(prev, start - prev).c_str()).x;
        if (headW + cw > headBudget) break;
        headW += cw;
        start = prev;
    }
    bool cutHead = (start > 0);

    // 掐尾
    float ellW = ImGui::CalcTextSize("…").x;
    float tailBudget = budget - headW - (cutHead ? ellW : 0.0f);
    float tailW = 0.0f;
    int end = c;
    while (end < (int)text.size()) {
        int next = U8Next(text, end);
        float cw = ImGui::CalcTextSize(text.substr(end, next - end).c_str()).x;
        if (tailW + cw > tailBudget) break;
        tailW += cw;
        end = next;
    }
    bool cutTail = (end < (int)text.size());

    // 记下每个字符边界的 x（相对文字起点），点击定位光标时查这张表
    g_caretX.clear();
    g_caretB.clear();
    {
        float acc = 0.0f;
        if (cutHead) {
            g_caretX.push_back(0.0f);
            g_caretB.push_back(start);
            acc += ellW;
        }
        for (int i = start; i < c; i = U8Next(text, i)) {
            g_caretX.push_back(acc);
            g_caretB.push_back(i);
            acc += ImGui::CalcTextSize(text.substr(i, U8Next(text, i) - i).c_str()).x;
        }
        g_caretX.push_back(acc);
        g_caretB.push_back(c);
        for (int i = c; i < end; i = U8Next(text, i)) {
            acc += ImGui::CalcTextSize(text.substr(i, U8Next(text, i) - i).c_str()).x;
            g_caretX.push_back(acc);
            g_caretB.push_back(U8Next(text, i));
        }
    }

    ImVec2 base = ImGui::GetCursorScreenPos();
    ImGui::SetCursorScreenPos(ImVec2(base.x + 8.0f, base.y + 6.0f));

    std::string pre = (cutHead ? "…" : "") + text.substr(start, c - start);
    ImGui::TextUnformatted(pre.c_str());
    ImVec2 caretPos = ImGui::GetItemRectMax();
    caretPos.y = base.y + 6.0f;

    ImGui::SameLine(0.0f, 0.0f);
    std::string post = text.substr(c, end - c) + (cutTail ? "…" : "");
    ImGui::TextUnformatted(post.c_str());

    // 竖线：2px，实心，闪烁 —— 这才是真光标，不再是「正在输入」的装饰
    bool on = (((int)(ImGui::GetTime() * 2.2f)) & 1) == 0;
    if (on) {
        ImGui::GetWindowDrawList()->AddRectFilled(
            ImVec2(caretPos.x, caretPos.y),
            ImVec2(caretPos.x + 2.0f, caretPos.y + ImGui::GetTextLineHeight()),
            ImGui::GetColorU32(ImVec4(0.42f, 0.80f, 1.0f, 1.0f)));
    }
}

// 进入代码输入：和改组件名同一条通路（透明代理 + 顶部输入条），只是代理切多行
void Editor::OpenCodeInput() {
    if (!JavaInputAvailable()) {
        status_ = "这台设备没有 Java 输入壳，没法用系统输入法";
        statusTime_ = 2.4f;
        return;
    }
    kbOpen_ = false;
    sysTarget_ = 7;
    sysNodeId_ = -1;
    sysBackup_ = codeText_;
    sysLastLive_ = codeText_;
    sysCaret_ = (int)codeText_.size();
    JavaCodeOpen(codeText_.c_str());
    status_ = "代码输入中：回车换行，顶栏点「完成」收工";
    statusTime_ = 2.0f;
}

// 代码输入条：键盘只会盖住下半屏，所以整条贴在顶部，直接把实时文本画出来。
// 注意：贴在 Java 侧编辑框里的字，native 这一层不一定看得到（窗口 surface 会被
// ImGui 每帧重绘盖住），所以文字必须由我们自己画，才稳定可见。
void Editor::DrawCodeInputBar() {
    ImGuiIO& io = ImGui::GetIO();
    std::string live = JavaInputLive();
    codeText_ = live;

    float w = io.DisplaySize.x * 0.96f;
    if (w > 1600.0f) w = 1600.0f;
    if (w < 320.0f) w = 320.0f;
    float h = io.DisplaySize.y * 0.34f;
    if (h < 160.0f) h = 160.0f;

    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, 6.0f), ImGuiCond_Always,
                            ImVec2(0.5f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(w, h));
    ImGui::SetNextWindowBgAlpha(0.98f);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_NoSavedSettings |
                             ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoFocusOnAppearing |
                             ImGuiWindowFlags_NoNav;
    if (!ImGui::Begin("##codeinputbar", nullptr, flags)) {
        ImGui::End();
        return;
    }

    // 第一行：状态 + 完成 / 取消（按钮贴右，拇指够得到）
    ImGui::TextColored(ImVec4(0.42f, 0.80f, 1.0f, 1.0f), "正在输入 C++ 代码");
    ImGui::SameLine(0, 12);
    int lineCount = (int)std::count(live.begin(), live.end(), '\n') + 1;
    ImGui::TextDisabled("%d 行 · %d 字节 · 回车换行", lineCount, (int)live.size());

    float btnW = 88.0f;
    ImGui::SameLine(ImGui::GetWindowContentRegionMax().x - btnW * 2.0f - 8.0f);
    if (ImGui::Button(T("完成"), ImVec2(btnW, 0))) {
        sysTarget_ = -1;
        JavaCodeEnd();
        JavaInputClose(false);
        codeTouched_ = true;
        status_ = "代码已收回：" + std::to_string((int)codeText_.size()) + " 字节";
        statusTime_ = 2.0f;
        ImGui::End();
        return;
    }
    ImGui::SameLine(0, 6);
    if (ImGui::Button(T("取消"), ImVec2(btnW, 0))) {
        codeText_ = sysBackup_;
        sysTarget_ = -1;
        JavaCodeEnd();
        JavaInputClose(false);
        status_ = "已取消本次代码编辑";
        statusTime_ = 1.6f;
        ImGui::End();
        return;
    }

    // 第二行：实时文本（只读绘制，光标位置靠末尾竖线提示，自动滚到最后一行）
    float ch = ImGui::GetContentRegionAvail().y;
    if (ch < 60.0f) ch = 60.0f;
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.055f, 0.070f, 0.090f, 1.0f));
    ImGui::BeginChild("##codepreview", ImVec2(-1, ch), true,
                      ImGuiWindowFlags_HorizontalScrollbar);
    ImGui::TextUnformatted(live.empty() ? "（空）" : live.c_str());
    if (!live.empty()) {
        bool head = (((int)(ImGui::GetTime() * 2.2f)) & 1) == 0;
        if (head) {
            ImVec2 p = ImGui::GetItemRectMax();
            ImGui::GetWindowDrawList()->AddRectFilled(
                ImVec2(p.x + 1.0f, p.y - ImGui::GetTextLineHeight()),
                ImVec2(p.x + 3.0f, p.y),
                ImGui::GetColorU32(ImVec4(0.42f, 0.80f, 1.0f, 1.0f)));
        }
        if (ImGui::GetScrollMaxY() > 0.0f) ImGui::SetScrollY(ImGui::GetScrollMaxY());
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    ImGui::End();
}

// ======================= 系统输入法（Java EditText 代理）=======================

// 统一入口：系统键盘可用就用系统键盘（能打任意中文），否则用内置键盘
void Editor::OpenInput(int target, Node* n) {
    if (target != 3 && target != 6 && !n) return;

    if (kbMode_ == 0 && JavaInputAvailable()) {
        if (target != 3) PushUndo();      // 记录编辑前状态，取消时撤销这一步即可
        sysTarget_ = target;
        sysNodeId_ = (target == 3 || target == 6) ? -1 : n->id;
        if (target == 6) {
            if (nameEditWhat_ == 1)
                sysBackup_ = (varEditIdx_ >= 0 && varEditIdx_ < (int)scenes_.size())
                                 ? scenes_[varEditIdx_].name : std::string();
            else
                sysBackup_ = (varEditIdx_ >= 0 && varEditIdx_ < (int)vars_.size())
                                 ? vars_[varEditIdx_].name : std::string();
        }
        else if (target == 0) sysBackup_ = n->label;
        else if (target == 1) sysBackup_ = n->varName;
        else if (target == 2) sysBackup_ = n->comboItems;
        else if (target == 4) sysBackup_ = n->tip;
        else if (target == 5) sysBackup_ = n->extra;
        else if (target == 8) sysBackup_ = n->actArg;
        else if (target == 9) sysBackup_ = treeFilter_;
        else sysBackup_ = paletteFilter_;

        sysCaret_ = (int)sysBackup_.size();   // 光标先放末尾
        sysLastLive_ = sysBackup_;

        kbOpen_ = false;                  // 两个键盘不能同时开
        // 变量名走「关联想」模式，其余走联想 + 纠错
        JavaInputOpen(sysBackup_.c_str(), target == 1);
        status_ = (target == 3) ? "输入筛选词"
                : (target == 6) ? "输入变量名（字母数字下划线）"
                                : "已唤起系统键盘";
        statusTime_ = 1.2f;
        return;
    }

    // 兜底：内置自绘键盘（搜索没节点，只能写进 paletteFilter_）
    kbOpen_ = true;
    kbTarget_ = (target == 3) ? 0 : target;
    kbNodeId_ = (target == 3 || target == 6) ? -1 : n->id;
    kbText_ = (target == 6) ? ((varEditIdx_ >= 0 && varEditIdx_ < (int)vars_.size())
                                ? vars_[varEditIdx_].name : std::string())
             : (target == 3) ? paletteFilter_
             : (target == 0) ? n->label
             : (target == 1) ? n->varName
             : (target == 2) ? n->comboItems
             : (target == 4) ? n->tip
             : n->extra;
    kbHanTab_ = (target != 1);
    sysTarget_ = -1;
}

// 每帧：把系统键盘里的实时文本写进节点，并处理「完成」
void Editor::SyncSystemInput() {
    if (!JavaInputAvailable() && kbMode_ == 0) kbMode_ = 1;   // 没有 Java 壳就强制内置

    if (sysTarget_ < 0) return;

    // 代码输入：实时把代理里的文本抓回来，面板跟着走
    if (sysTarget_ == 7) {
        std::string live7 = JavaInputLive();
        codeText_ = live7;
        codeTouched_ = true;
        if (JavaInputTakeCommit()) {
            sysTarget_ = -1;
            JavaCodeEnd();
            JavaInputClose(false);
            status_ = "代码已收回：" + std::to_string((int)codeText_.size()) + " 字节";
            statusTime_ = 2.0f;
        }
        return;
    }

    // 层级树搜索
    if (sysTarget_ == 9) {
        std::string live9 = JavaInputLive();
        treeFilter_ = live9;
        if (JavaInputTakeCommit()) {
            sysTarget_ = -1;
            JavaInputClose(false);
            status_ = treeFilter_.empty() ? "搜索已清空" : ("搜索：" + treeFilter_);
            statusTime_ = 1.5f;
        }
        return;
    }

    // 组件库搜索：不写节点，只更新筛选词
    if (sysTarget_ == 3) {
        std::string live3 = JavaInputLive();
        UpdateCaretFromLive(live3, sysCaret_, sysLastLive_);
        paletteFilter_ = live3;
        if (JavaInputTakeCommit()) {
            sysTarget_ = -1;
            JavaInputClose(false);
            status_ = "筛选：" + paletteFilter_;
            statusTime_ = 1.5f;
        }
        return;
    }

    // 变量表改名：不挂节点，直接写 vars_
    if (sysTarget_ == 6) {
        std::string live6 = JavaInputLive();
        UpdateCaretFromLive(live6, sysCaret_, sysLastLive_);
        std::string v;
        for (size_t i = 0; i < live6.size(); ++i) {
            char c = live6[i];
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || c == '_')
                v += c;
        }
        if (nameEditWhat_ == 1) {
            if (varEditIdx_ >= 0 && varEditIdx_ < (int)scenes_.size()) scenes_[varEditIdx_].name = v;
        } else if (varEditIdx_ >= 0 && varEditIdx_ < (int)vars_.size()) {
            vars_[varEditIdx_].name = v;
        }
        if (JavaInputTakeCommit()) {
            if (nameEditWhat_ == 1) {
                if (varEditIdx_ >= 0 && varEditIdx_ < (int)scenes_.size() && scenes_[varEditIdx_].name.empty())
                    scenes_[varEditIdx_].name = "场景 " + std::to_string(varEditIdx_ + 1);
            } else if (varEditIdx_ >= 0 && varEditIdx_ < (int)vars_.size() && vars_[varEditIdx_].name.empty()) {
                vars_[varEditIdx_].name = "var" + std::to_string(varEditIdx_ + 1);
            }
            sysTarget_ = -1;
            JavaInputClose(false);
            TouchProject();
            status_ = "变量名已更新";
            statusTime_ = 1.5f;
        }
        return;
    }

    Node* n = FindNode(roots_, sysNodeId_);
    if (!n) {
        sysTarget_ = -1;
        JavaInputClose(false);
        return;
    }

    std::string live = JavaInputLive();
    UpdateCaretFromLive(live, sysCaret_, sysLastLive_);
    if (sysTarget_ == 0) {
        n->label = live;
    } else if (sysTarget_ == 1) {
        std::string v;
        for (size_t i = 0; i < live.size(); ++i) {
            char c = live[i];
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                (c >= '0' && c <= '9') || c == '_')
                v += c;
        }
        n->varName = v;
    } else if (sysTarget_ == 2) {
        n->comboItems = live;
    } else if (sysTarget_ == 4) {
        n->tip = live;
    } else if (sysTarget_ == 8) {
        n->actArg = live;
    } else {
        n->extra = live;
    }

    // 输入法敲了「完成/回车」
    if (JavaInputTakeCommit()) {
        sysTarget_ = -1;
        bufOwner_ = -1;
        TouchProject();
        JavaInputClose(false);
        status_ = "文本已更新";
        statusTime_ = 1.5f;
    }
}

// 屏幕顶部的提示条：这里放「完成」「取消」两个按钮。
// 键盘会遮住下半屏，所以必须贴在顶部，不能跟着属性面板走。
void Editor::DrawSystemInputBar() {
    if (sysTarget_ < 0) return;
    if (sysTarget_ == 7) { DrawCodeInputBar(); return; }

    ImGuiIO& io = ImGui::GetIO();
    const char* what = (sysTarget_ == 6) ? (nameEditWhat_ == 1 ? "场景名" : T("变量名"))
                     : (sysTarget_ == 0) ? T("标签")
                     : (sysTarget_ == 1) ? T("变量名")
                     : (sysTarget_ == 2) ? "选项"
                     : (sysTarget_ == 4) ? "悬停提示"
                     : (sysTarget_ == 5) ? "附加文本"
                     : (sysTarget_ == 8) ? "动作目标"
                     : (sysTarget_ == 9) ? "节点搜索"
                     : "筛选词";

    std::string live = JavaInputLive();
    int caret = U8Snap(live, sysCaret_);
    sysCaret_ = caret;

    // 字符序号（给用户看「第几个字」，字节数没意义）
    int charsBefore = 0, charsAll = 0;
    for (int i = 0; i < (int)live.size(); ) { int n = U8Next(live, i); if (i < caret) ++charsBefore; i = n; ++charsAll; }

    float boxW = io.DisplaySize.x - 40.0f;
    if (boxW > 1400.0f) boxW = 1400.0f;
    if (boxW < 300.0f) boxW = 300.0f;
    float lineH = ImGui::GetTextLineHeight();

    ImGui::SetNextWindowPos(ImVec2(10.0f, 8.0f), ImGuiCond_Always, ImVec2(0.0f, 0.0f));
    ImGui::SetNextWindowSize(ImVec2(boxW + 20.0f, 0.0f));
    ImGui::SetNextWindowBgAlpha(0.96f);
    ImGuiWindowFlags flags = ImGuiWindowFlags_NoDecoration | ImGuiWindowFlags_AlwaysAutoResize |
                             ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_NoMove |
                             ImGuiWindowFlags_NoFocusOnAppearing | ImGuiWindowFlags_NoNav;
    if (!ImGui::Begin("##sysinputbar", nullptr, flags)) {
        ImGui::End();
        return;
    }

    // 第一行：在改哪个字段 + 光标位置
    ImGui::TextColored(ImVec4(0.42f, 0.80f, 1.0f, 1.0f), "正在编辑 · %s", what);
    ImGui::SameLine(0, 16);
    ImGui::TextDisabled("光标 %d / %d 字 · 点文本框可定位", charsBefore, charsAll);

    // 第二行：真实文本 + 光标（点这儿就能把光标挪过去）
    ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.055f, 0.070f, 0.090f, 1.0f));
    ImGui::BeginChild("##caretbox", ImVec2(boxW, lineH + 26.0f), true,
                      ImGuiWindowFlags_NoScrollbar | ImGuiWindowFlags_NoScrollWithMouse);
    ImVec2 boxMin = ImGui::GetCursorScreenPos();
    DrawTextWithCaret(live, caret, boxW - 20.0f);
    // 命中层：点一下把光标挪到最近的字缝
    ImGui::SetCursorScreenPos(boxMin);
    ImGui::InvisibleButton("##caretclick", ImVec2(boxW - 22.0f, lineH + 12.0f));
    if (ImGui::IsItemDeactivated() && io.MouseDragMaxDistanceSqr[0] < 100.0f) {
        int b = CaretFromX(io.MousePos.x - (boxMin.x + 8.0f));
        if (b >= 0) sysCaret_ = b;
    }
    ImGui::EndChild();
    ImGui::PopStyleColor();

    // 第三行：光标操作 + 剪贴板 + 收尾
    if (ImGui::Button("‹", ImVec2(58, 0))) sysCaret_ = U8Prev(live, caret);
    ImGui::SameLine(0, 6);
    if (ImGui::Button("›", ImVec2(58, 0))) sysCaret_ = U8Next(live, caret);
    ImGui::SameLine(0, 6);
    if (ImGui::Button("删", ImVec2(58, 0))) {
        int p = U8Prev(live, caret);
        if (p < caret) JavaInputSetText((live.substr(0, p) + live.substr(caret)).c_str());
    }
    ImGui::SameLine(0, 6);
    if (ImGui::Button("全选", ImVec2(70, 0))) sysCaret_ = (int)live.size();
    ImGui::SameLine(0, 14);

    if (ImGui::Button("粘贴", ImVec2(72, 0))) {
        std::string cliptext = JavaInputPaste();
        if (cliptext.empty()) {
            status_ = "剪贴板里没有文本";
        } else {
            int c = U8Snap(live, sysCaret_);
            std::string merged = live.substr(0, c) + cliptext + live.substr(c);   // 插在光标处，不是往后接
            if (sysTarget_ == 1) {
                std::string v;
                for (size_t i = 0; i < merged.size(); ++i) {
                    char ch = merged[i];
                    if ((ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
                        (ch >= '0' && ch <= '9') || ch == '_')
                        v += ch;
                }
                merged = v;
            }
            JavaInputSetText(merged.c_str());
            status_ = "已粘贴到光标处";
        }
        statusTime_ = 1.5f;
    }
    ImGui::SameLine(0, 6);
    if (ImGui::Button(T("复制"), ImVec2(72, 0))) {
        JavaInputCopy(live.c_str());
        status_ = "已复制到剪贴板";
        statusTime_ = 1.5f;
    }

    ImGui::SameLine(0, 18);
    if (ImGui::Button(T("完成"), ImVec2(80, 0))) {
        bool wasSearch = (sysTarget_ == 3);
        sysTarget_ = -1;
        JavaInputClose(false);
        if (!wasSearch) {
            bufOwner_ = -1;
            TouchProject();
            status_ = "文本已更新";
        } else {
            status_ = "筛选：" + paletteFilter_;
        }
        statusTime_ = 1.5f;
    }
    ImGui::SameLine(0, 6);
    if (ImGui::Button(T("取消"), ImVec2(80, 0))) {
        bool wasSearch = (sysTarget_ == 3);
        sysTarget_ = -1;
        JavaInputClose(false);
        if (wasSearch) {
            paletteFilter_ = sysBackup_;    // 搜索不入栈，直接还原
            status_ = "已取消";
        } else {
            DoUndo();                       // 回到编辑前（OpenInput 时压过一次栈）
            status_ = "已取消编辑";
        }
        statusTime_ = 1.5f;
    }

    ImGui::End();
}

// ======================= 字体与字形 =======================

static void CollectNodeChars(const Node& n, std::string& out) {
    out += n.label;
    out += n.varName;
    out += n.comboItems;
    size_t len = strnlen(n.textBuf, sizeof(n.textBuf));
    out.append(n.textBuf, len);
    for (size_t i = 0; i < n.children.size(); ++i) CollectNodeChars(n.children[i], out);
}

// 把所有「屏幕上可能出现的字」汇总起来，交给 main 去和字形图集比对
void Editor::CollectTextChars(std::string& out) const {
    out.clear();
    out.reserve(4096);
    for (size_t i = 0; i < roots_.size(); ++i) CollectNodeChars(roots_[i], out);

    // 内置键盘的候选字表（不烘进图集就会显示成方块）
    for (int p = 0; p < 6; ++p)
        for (int k = 0; k < 40; ++k) out += kHanPages[p][k];

    // i18n 词表里所有文案（新加词条不用再手动补白名单）
    out += AllUiChars();

    // 界面上写死的中文
    out += "标签变量名选项筛选词完成取消粘贴复制全选字体字形样式导入导出撤销重做"
           "基础控件数值与输入布局与容器装饰拖拽数值整数输入单选组表格树节点标签页"
           "搜索画布预览试玩编辑已保存未保存属性名称宽度高度位置颜色边框圆角间距"
           "‹›•·…—–"
           // 第二轮扩充：新组件名与新面板文案
           "文本与显示按钮与交互媒体与绘图装饰与排版菜单与容器"
           "灰字说明标签文本图片图片按钮箭头按钮隐形按钮颜色块标志复选"
           "菜单栏菜单菜单项多行输入提示输入二维数值三维数值四维数值角度滑块"
           "代码行占位块换行对齐文本进度条折线图直方图"
           "效果置灰禁用不可交互无悬停提示标签右侧的值输入框占位提示要原样输出的代码"
           "背景不透明度窗口子区域锁定位置隐藏滚动条按内容自动收缩右上角可关闭"
           "形态拖拽滑块输入拾色条调色盘方向上下左右第几位"
           "颜色值预览和导出一致预览画的是占位网格导出时传纹理灰色小字用来写注释说明"
           "看不见但能点中盖在图片上做热区左边是灰标签右边是值"
           "放在窗口里的第一个位置子控件是菜单项可继续加子菜单默认选中"
           "导出带变量点只会在预览里闪一下空着时显示下面的占位提示"
           "原样写进导出代码缩进自动对齐鼠标手指悬停时浮出的提示"
           "点属性面板写代码当前没有需要保存状态的控件"
           "已向屏幕刷绿色块初始化完成工作目录字号图集缺字重建自选系统字体"
           // 诊断日志按钮
           "日志启动痕迹崩溃现场复制到剪贴板直接粘贴发出去没有文件可能根本没"
           "回溯堆栈异常信号设备型号页大小"
           // 变量表 / 层级树 / 检查器 / 监视器
           "变量表层级组件检查器监视实时值未绑定已绑定删除新建并绑定未使用处"
           "绑定后统一改初值自动命名不要还没有类型的变量"
           "绑定了变量的控件导出时用变量名和这里的初值多个控件可共用一个变量"
           "点上面按钮加一个或者到属性面板里已删除变量名更新字母数字下划线"
           "未选中层级点一行即选中容器点三角展开场景为空先去加一个"
           "试玩时操作控件值会跟着变"
           // 主题预设 / 样式槽
           "主题预设深色浅色经典圆润高对比我的样式存工程目录换机不带槽空已存样式"
           "恢复默认"
           // 多选 / 多场景
           "对齐与布局等宽等高同尺寸水平居中垂直居中等距分布网格对齐格只动窗口其余控件是流式布局"
           "居中网格只是"
           "子项批量处理直接全部只选同类圈进多选里没有"
           "素材导入图片刷新目录也可以电脑上把文件直接丢进这刷新即可还没有点上面"
           "或用系统文件管理器放进选中图片控件就把指给它代码里带文件名注释"
           "多选加选取消批量复制删除绑定选一个变量还空逐条点谁场景改名当前工程共"
           "个新建空白至少保留一个切换进撤销栈按错撤销即可顶层节点"
           // 模板 / 性能统计
           "模板登录框设置页工具栏消息弹窗账号手机号邮箱密码请输记住我取消"
           "通用开机自启自动更新音量画面亮度分辨率垂直同步应用关闭帮助确认"
           "确定要删除这个场景吗后可以撤销未保存的改动会一起丢失说明文字骨架"
           "点一下插到当前场景之后当普通节点改无标题栏一排按钮贴顶整体拖动插完"
           "统计帧率最大嵌套容器嵌套偏深建议拆成组层控件数量"
           "自动声明个控件需要状态变量已绑定的直接复用未按类型命名"
           // 组合控件 / 动画演示
           "组合控件导出为独立函数解散子控件个数封装把选中的打包成一成"
           "动画演示淡入淡出滑动展开收起折叠头渡原生点我展开过程本身渐变"
           "两秒来回目标高度按逼近自动裁掉溢出部分提示条被裁切的内容区域"
           "这几行会一起动作推走看到得这么写能得到什么效果参照没有系统靠时间插值"
           "自己算复制示范代码贴到绘制里就能动前两种是演示界面不会同已经出去副本"
           "注意后改动步到函名只保留字母数字下划线处调用"
           "子项自动排列垂直水平网格每行个放不下会溢出容器"
           "文件插入资源视图编辑多选模式界面模板变量监视性能统计复制日志画布箭头"
           "代码实时跟随界面应用到画布并试玩系统输入法收回这段不是本认得的写法空字节行刷新"
           "按当前重新生成手动改过停在这个版次这台设备没有输壳没法用已"
           // 交互 / 样式覆盖 / 锚点 / 历史 / CMake 导出
           "交互点了干什么无切到场景变量切换窗口可见弹提示目标填场景名窗口标题提示文本"
           "样式覆盖只作用于本控件文字色内边距圆角未全走全局样式"
           "锚点相对父容器跟随流式左上中右偏移动画布的替代方案"
           "历史记录最多保留步最近会随工程一起存盘还没有可回退的操作第顶层个回到"
           "同层顺序上移下移已经是最面了节点搜索清空"
           "配套生成与说明骨架依赖入口齐全保证替你做资源加载平台适配改名为然后跑"
           "对应下的文件纹理要自己份只含源码解到本目录已经有这份界面编译怎么"
           "复制示例程序里换成你页面的结构体加进状态先把它";
}

void Editor::NotifyFontChanged(const char* msg) {
    status_ = msg ? msg : "";
    statusTime_ = 2.2f;
}

void Editor::DrawFontPopup() {
    if (!showFont_) return;
    ImGuiIO& io = ImGui::GetIO();

    float w = io.DisplaySize.x * 0.55f;
    if (w > 900.0f) w = 900.0f;
    if (w < 420.0f) w = 420.0f;
    float h = io.DisplaySize.y * 0.66f;
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Appearing);

    if (!ImGui::Begin("字体与字形", &showFont_, ImGuiWindowFlags_NoSavedSettings)) {
        ImGui::End();
        return;
    }

    ImGui::TextWrapped("中文变成「?」或黑方块，只有一种原因：字形图集里没烘进这个字。"
                       "ImGui 1.91 不能运行时补字形，所以这里把项目里出现的字全部预先烘进去，"
                       "换字体也只是换一个字形来源。");
    ImGui::Spacing();
    ImGui::Separator();

    ImGui::TextUnformatted(FontStatusLine().c_str());

    std::string wanted;
    CollectTextChars(wanted);
    int miss = FontMissingCount(wanted);
    ImGui::Spacing();
    if (miss > 0) {
        ImGui::TextColored(ImVec4(1.0f, 0.60f, 0.35f, 1.0f), "还有 %d 个字形没烘：", miss);
        ImGui::TextWrapped("%s", FontMissingSample(wanted, 30).c_str());
        ImGui::TextDisabled("改完文字会自动重建一次；也可以点下面的「立刻重建」");
    } else {
        ImGui::TextColored(ImVec4(0.45f, 0.86f, 0.50f, 1.0f), "画布里的字已全部覆盖");
    }

    ImGui::Spacing();
    ImGui::Separator();
    ImGui::Spacing();

    if (ImGui::Button("选择本地字体…", ImVec2(210, 0))) {
        OpenFontPicker();
        status_ = "已打开文件选择器";
        statusTime_ = 2.0f;
    }
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("从手机里挑一个 .ttf / .otf / .ttc，优先用它来烘字形");
    ImGui::SameLine();
    if (ImGui::Button("用系统字体", ImVec2(150, 0))) {
        ClearCustomFont();
        status_ = "已回到系统字体";
        statusTime_ = 2.0f;
    }
    ImGui::SameLine();
    if (ImGui::Button("立刻重建", ImVec2(140, 0))) {
        RequestFontRebuild();
        status_ = "正在重建字形…";
        statusTime_ = 2.0f;
    }

    ImGui::Spacing();
    ImGui::TextDisabled("说明");
    ImGui::BulletText("重建会在启动后的一次操作里卡 0.3~1 秒，属于一次性代价");
    ImGui::BulletText("选字体只换「字形来源」，缺字仍会自动补烘");
    ImGui::BulletText("表情符号（U+1F600 一带）烘不出来，ImGui 用的是 16 位码点");
    ImGui::BulletText("自选字体会记在工程目录的 fontpath.txt，下次启动自动加载");

    ImGui::End();
}

// ======================= 样式编辑器 =======================
void Editor::DrawStylePopup() {
    if (!showStyle_) return;

    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x * 0.34f, io.DisplaySize.y * 0.82f),
                             ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::Begin("样式 · 只影响预览与导出", &showStyle_, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return;
    }

    bool changed = false;

    // —— 预设：一键换整套风格，再往下细调 ——
    static bool themesLoaded = false;
    if (!themesLoaded) { themesLoaded = true; LoadThemes(); }

    ImGui::TextColored(ImVec4(0.55f, 0.72f, 0.95f, 1.0f), "%s", T("主题预设"));
    {
        const char* names[5] = {T("深色"), T("浅色"), T("经典"), T("圆润"), T("高对比")};
        float pw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 2.0f) / 2.6f;
        for (int i = 0; i < 5; ++i) {
            if (i % 3 != 0) ImGui::SameLine();
            if (ImGui::Button(names[i], ImVec2(pw, 0))) ApplyThemePreset(i);
        }
    }

    ImGui::Spacing();
    ImGui::TextDisabled("%s", T("我的样式（存在工程目录，换机不带）"));
    for (int i = 0; i < 3; ++i) {
        ImGui::PushID(700 + i);
        std::string lbl = "槽 " + std::to_string(i + 1) + (themeSet_[i] ? "" : " · 空");
        ImGui::BeginDisabled(!themeSet_[i]);
        if (ImGui::Button(lbl.c_str(), ImVec2(150, 0))) {
            style_ = themes_[i];
            ApplyPreviewStyle();
            TouchProject();
        }
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::SmallButton(T("存入"))) {
            themes_[i] = style_;
            themeSet_[i] = true;
            SaveThemes();
            status_ = "已存入样式槽 " + std::to_string(i + 1);
            statusTime_ = 1.6f;
        }
        if (ImGui::IsItemHovered()) ImGui::SetTooltip("把当前样式存进这个槽");
        ImGui::PopID();
    }

    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.55f, 0.72f, 0.95f, 1.0f), "%s", T("圆角"));
    ImGui::SetNextItemWidth(-1);
    changed |= ImGui::SliderFloat("##wr", &style_.windowRounding, 0.0f, 14.0f, "窗口圆角 %.1f");
    ImGui::SetNextItemWidth(-1);
    changed |= ImGui::SliderFloat("##fr", &style_.frameRounding, 0.0f, 14.0f, "控件圆角 %.1f");
    ImGui::SetNextItemWidth(-1);
    changed |= ImGui::SliderFloat("##cr", &style_.childRounding, 0.0f, 14.0f, "子区域圆角 %.1f");
    ImGui::SetNextItemWidth(-1);
    changed |= ImGui::SliderFloat("##tr", &style_.tabRounding, 0.0f, 14.0f, "标签页圆角 %.1f");
    ImGui::SetNextItemWidth(-1);
    changed |= ImGui::SliderFloat("##pr", &style_.popupRounding, 0.0f, 14.0f, "弹窗圆角 %.1f");

    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.55f, 0.72f, 0.95f, 1.0f), "%s", T("间距"));
    ImGui::SetNextItemWidth(-1);
    changed |= ImGui::SliderFloat("##isx", &style_.itemSpacingX, 0.0f, 24.0f, "控件间距 X %.1f");
    ImGui::SetNextItemWidth(-1);
    changed |= ImGui::SliderFloat("##isy", &style_.itemSpacingY, 0.0f, 24.0f, "控件间距 Y %.1f");
    ImGui::SetNextItemWidth(-1);
    changed |= ImGui::SliderFloat("##wpx", &style_.windowPaddingX, 0.0f, 24.0f, "窗口内边距 X %.1f");
    ImGui::SetNextItemWidth(-1);
    changed |= ImGui::SliderFloat("##wpy", &style_.windowPaddingY, 0.0f, 24.0f, "窗口内边距 Y %.1f");

    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.55f, 0.72f, 0.95f, 1.0f), "%s", T("配色"));
    changed |= ImGui::ColorEdit4(T("窗口底色"), (float*)&style_.windowBg, ImGuiColorEditFlags_NoInputs);
    changed |= ImGui::ColorEdit4(T("子区域底色"), (float*)&style_.childBg, ImGuiColorEditFlags_NoInputs);
    changed |= ImGui::ColorEdit4(T("文字"), (float*)&style_.text, ImGuiColorEditFlags_NoInputs);
    changed |= ImGui::ColorEdit4(T("边框"), (float*)&style_.border, ImGuiColorEditFlags_NoInputs);
    changed |= ImGui::ColorEdit4(T("强调色"), (float*)&style_.accent, ImGuiColorEditFlags_NoInputs);

    if (changed) {
        ApplyPreviewStyle();
        TouchProject();
    }

    ImGui::Separator();
    if (ImGui::Button(T("恢复默认（深色）"), ImVec2(-1, 0))) ApplyThemePreset(0);
    ImGui::TextDisabled("导出的 C++ 里会带上这些值（只初始化一次）");

    ImGui::End();
}

// ======================= 导入 C++（反向解析）=======================
static std::string TrimLine(const std::string& in) {
    size_t a = 0, b = in.size();
    while (a < b && (in[a] == ' ' || in[a] == '\t' || in[a] == '\r')) a++;
    while (b > a && (in[b - 1] == ' ' || in[b - 1] == '\t' || in[b - 1] == '\r')) b--;
    return in.substr(a, b - a);
}

static std::string FirstQuoted(const std::string& l) {
    size_t q1 = l.find('"');
    if (q1 == std::string::npos) return std::string();
    size_t q2 = l.find('"', q1 + 1);
    if (q2 == std::string::npos) return std::string();
    return l.substr(q1 + 1, q2 - q1 - 1);
}

static std::string AmpIdent(const std::string& l) {
    size_t a = l.find('&');
    if (a == std::string::npos) return std::string();
    size_t st = a + 1;
    while (st < l.size() && l[st] == ' ') st++;
    size_t e = st;
    while (e < l.size()) {
        char c = l[e];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_')
            e++;
        else
            break;
    }
    if (e == st) return std::string();
    return l.substr(st, e - st);
}

static bool Has(const std::string& l, const char* needle) {
    return l.find(needle) != std::string::npos;
}

// 只覆盖常见写法：认不出来的一律跳过，不会瞎猜
static int ParseImportedCode(const std::string& code, std::vector<Node>* out, int* nextId) {
    std::vector<int> containers;   // 空 = 根
    int made = 0;
    int listboxId = -1;            // BeginListBox 块里收集选项，块内其它行不建节点
    bool wrapNext = false;         // PushTextWrapPos 之后那一句 Text 算段落文本

    std::istringstream ss(code);
    std::string raw;
    while (std::getline(ss, raw)) {
        std::string l = TrimLine(raw);
        if (l.empty()) continue;
        if (l.rfind("//", 0) == 0) continue;

        std::vector<Node>* cur = out;
        if (!containers.empty()) {
            Node* c = FindNode(*out, containers.back());
            if (c) cur = &c->children;
        }

        std::string label = FirstQuoted(l);
        std::string var = AmpIdent(l);

        auto add = [&](int type) -> Node* {
            Node n;
            n.id = (*nextId)++;
            n.type = type;
            n.label = label;
            n.varName = var;
            cur->push_back(n);
            made++;
            return &cur->back();
        };

        // 列表框块内：只收 Selectable 的文本当选项，不建子节点
        if (listboxId >= 0) {
            if (Has(l, "ImGui::EndListBox(")) {
                listboxId = -1;
            } else if (Has(l, "ImGui::Selectable(") && !label.empty()) {
                Node* lb = FindNode(*out, listboxId);
                if (lb) lb->comboItems += lb->comboItems.empty() ? label : ("," + label);
            }
            continue;
        }

        // 容器：收尾的先处理
        if (Has(l, "ImGui::EndTabItem(")) {
            if (!containers.empty()) containers.pop_back();
            continue;
        }
        if (Has(l, "ImGui::EndTabBar(") || Has(l, "ImGui::EndTable(") || Has(l, "ImGui::TreePop(") ||
            Has(l, "ImGui::Unindent(") || Has(l, "ImGui::EndChild(") || Has(l, "ImGui::EndGroup(") ||
            Has(l, "ImGui::EndMenuBar(") || Has(l, "ImGui::EndMenu(")) {
            if (!containers.empty()) containers.pop_back();
            continue;
        }
        if (Has(l, "ImGui::End()")) {
            if (!containers.empty()) containers.pop_back();
            continue;
        }

        // 打开容器
        if (Has(l, "ImGui::BeginTabBar(")) {
            Node* n = add(NODE_TABBAR);
            n->label = "标签页";
            containers.push_back(n->id);
            continue;
        }
        if (Has(l, "ImGui::BeginTabItem(")) {
            Node* n = add(NODE_INDENT);
            containers.push_back(n->id);
            continue;
        }
        if (Has(l, "ImGui::BeginTable(")) {
            Node* n = add(NODE_TABLE);
            n->cols = 2;
            containers.push_back(n->id);
            continue;
        }
        if (Has(l, "ImGui::TreeNode(") || Has(l, "ImGui::TreeNodeEx(")) {
            Node* n = add(NODE_TREE);
            containers.push_back(n->id);
            continue;
        }
        if (Has(l, "ImGui::Indent(")) {
            Node* n = add(NODE_INDENT);
            containers.push_back(n->id);
            continue;
        }
        if (Has(l, "ImGui::BeginChild(")) {
            Node* n = add(NODE_CHILD);
            n->width = 280.0f;
            n->height = 160.0f;
            containers.push_back(n->id);
            continue;
        }
        if (Has(l, "ImGui::BeginMenuBar(")) {
            Node* n = add(NODE_MENU_BAR);
            n->label = "菜单栏";
            containers.push_back(n->id);
            continue;
        }
        if (Has(l, "ImGui::BeginMenu(")) {
            Node* n = add(NODE_MENU);
            containers.push_back(n->id);
            continue;
        }
        if (Has(l, "ImGui::BeginGroup(")) {
            Node* n = add(NODE_GROUP);
            containers.push_back(n->id);
            continue;
        }
        if (Has(l, "ImGui::BeginListBox(")) {
            Node* n = add(NODE_LISTBOX);
            n->width = 200.0f;
            n->height = 120.0f;
            n->comboItems = "";
            listboxId = n->id;
            continue;
        }
        if (Has(l, "ImGui::Begin(") && !Has(l, "BeginChild") && !Has(l, "BeginCombo")) {
            Node* n = add(NODE_WINDOW);
            n->width = 320.0f;
            n->height = 260.0f;
            containers.push_back(n->id);
            continue;
        }

        if (Has(l, "ImGui::TableNextColumn(") || Has(l, "ImGui::TableNextRow") ||
            Has(l, "ImGui::PushTextWrapPos(") || Has(l, "ImGui::PopTextWrapPos(") ||
            Has(l, "ImGui::PushStyleColor(") || Has(l, "ImGui::PopStyleColor(") ||
            Has(l, "ImGui::BeginDisabled(") || Has(l, "ImGui::EndDisabled(")) {
            if (Has(l, "ImGui::PushTextWrapPos(")) wrapNext = true;
            continue;
        }

        // 叶子控件
        if (Has(l, "ImGui::TextColored(")) {
            add(NODE_TEXT_COLORED)->color = IM_COL32(255, 200, 120, 255);
        } else if (Has(l, "ImGui::TextUnformatted(") || Has(l, "ImGui::Text(")) {
            if (Has(l, "ImGui::TextWrapped(")) {
                add(NODE_TEXTWRAP);
            } else if (wrapNext) {
                wrapNext = false;
                add(NODE_TEXTWRAP);
            } else {
                add(NODE_TEXT);
            }
        } else if (Has(l, "ImGui::BulletText(")) {
            add(NODE_BULLET);
        } else if (Has(l, "ImGui::Button(")) {
            Node* n = add(NODE_BUTTON);
            n->width = 150.0f;
            n->height = 32.0f;
        } else if (Has(l, "ImGui::SmallButton(")) {
            Node* n = add(NODE_BUTTON);
            n->width = 80.0f;
            n->height = 26.0f;
        } else if (Has(l, "ImGui::Checkbox(")) {
            add(NODE_CHECKBOX);
        } else if (Has(l, "ImGui::SliderFloat(")) {
            add(NODE_SLIDER);
        } else if (Has(l, "ImGui::DragFloat(")) {
            add(NODE_DRAGFLOAT);
        } else if (Has(l, "ImGui::InputInt(")) {
            add(NODE_INPUTINT);
        } else if (Has(l, "ImGui::InputFloat(")) {
            add(NODE_INPUTFLOAT);
        } else if (Has(l, "ImGui::SliderInt(")) {
            add(NODE_SLIDERINT);
        } else if (Has(l, "ImGui::DragInt(")) {
            add(NODE_DRAGINT);
        } else if (Has(l, "ImGui::ProgressBar(")) {
            add(NODE_PROGRESSBAR);
        } else if (Has(l, "ImGui::PlotLines(") || Has(l, "ImGui::PlotHistogram(")) {
            add(NODE_PLOTLINES);
        } else if (Has(l, "ImGui::Selectable(")) {
            add(NODE_SELECTABLE);
        } else if (Has(l, "ImGui::InputText(")) {
            add(NODE_INPUTTEXT);
        } else if (Has(l, "ImGui::Combo(")) {
            Node* n = add(NODE_COMBO);
            n->comboItems = "选项1,选项2,选项3";
        } else if (Has(l, "ImGui::RadioButton(")) {
            // 同一个变量的连续 RadioButton 合并成一组
            bool merged = false;
            if (!cur->empty()) {
                Node& last = cur->back();
                if (last.type == NODE_RADIO && last.comboItems.size() > 0 && !last.varName.empty() &&
                    last.varName == var) {
                    last.comboItems += "," + label;
                    merged = true;
                }
            }
            if (!merged) {
                Node* n = add(NODE_RADIO);
                n->comboItems = label;
                n->comboIndex = 0;
            }
        } else if (Has(l, "ImGui::ColorEdit3(") || Has(l, "ImGui::ColorEdit4(")) {
            add(NODE_COLOREDIT3);
        } else if (Has(l, "ImGui::MenuItem(")) {
            add(NODE_MENU_ITEM);
        } else if (Has(l, "ImGui::TextDisabled(")) {
            add(NODE_TEXT_DISABLED);
        } else if (Has(l, "ImGui::LabelText(")) {
            Node* n = add(NODE_LABEL_TEXT);
            n->extra = label;
        } else if (Has(l, "ImGui::InputTextMultiline(")) {
            add(NODE_INPUTTEXT_ML);
        } else if (Has(l, "ImGui::InputTextWithHint(")) {
            add(NODE_INPUTTEXT_HINT);
        } else if (Has(l, "ImGui::SliderFloat2(") || Has(l, "ImGui::DragFloat2(") ||
                   Has(l, "ImGui::InputFloat2(")) {
            Node* n = add(NODE_NUM2);
            n->aux = Has(l, "ImGui::SliderFloat2(") ? 1 : (Has(l, "ImGui::InputFloat2(") ? 2 : 0);
        } else if (Has(l, "ImGui::SliderFloat3(") || Has(l, "ImGui::DragFloat3(") ||
                   Has(l, "ImGui::InputFloat3(")) {
            Node* n = add(NODE_NUM3);
            n->aux = Has(l, "ImGui::SliderFloat3(") ? 1 : (Has(l, "ImGui::InputFloat3(") ? 2 : 0);
        } else if (Has(l, "ImGui::SliderFloat4(") || Has(l, "ImGui::DragFloat4(") ||
                   Has(l, "ImGui::InputFloat4(")) {
            Node* n = add(NODE_NUM4);
            n->aux = Has(l, "ImGui::SliderFloat4(") ? 1 : (Has(l, "ImGui::InputFloat4(") ? 2 : 0);
        } else if (Has(l, "ImGui::SliderAngle(")) {
            add(NODE_SLIDER_ANGLE);
        } else if (Has(l, "ImGui::Dummy(")) {
            add(NODE_DUMMY);
        } else if (Has(l, "ImGui::NewLine(")) {
            add(NODE_NEWLINE);
        } else if (Has(l, "ImGui::AlignTextToFramePadding(")) {
            add(NODE_ALIGN_TEXT);
        } else if (Has(l, "ImGui::Separator(")) {
            add(NODE_SEPARATOR);
        } else if (Has(l, "ImGui::Spacing(")) {
            add(NODE_SPACING);
        } else if (Has(l, "ImGui::SameLine(")) {
            add(NODE_SAME_LINE);
        } else if (Has(l, "ImGui::CollapsingHeader(")) {
            add(NODE_HEADER);
        }
    }
    return made;
}

void Editor::DrawImportPopup() {
    if (!showImport_) return;

    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x * 0.46f, io.DisplaySize.y * 0.84f),
                             ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::Begin("导入 C++ 代码", &showImport_, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return;
    }

    ImGui::TextWrapped("把现成的菜单代码复制到剪贴板，点下面按钮读进来，再解析成节点树。"
                       "认得的是标准写法，认不出的行直接跳过。");
    ImGui::Spacing();

    if (ImGui::Button("从剪贴板读取代码", ImVec2(-1, 0))) {
        importText_ = JavaInputPaste();
        status_ = importText_.empty() ? "剪贴板是空的" : "已读取代码，可以点解析";
        statusTime_ = 2.0f;
    }
    ImGui::TextDisabled("文本：Text / TextWrapped / TextDisabled / TextColored / LabelText / BulletText");
    ImGui::TextDisabled("按钮：Button / Checkbox / CheckboxFlags / Selectable / MenuItem");
    ImGui::TextDisabled("数值：Slider(Float/Int/2/3/4/Angle) · Drag(Float/Int/2/3/4) · Input(Int/Float/2/3/4)");
    ImGui::TextDisabled("输入：InputText / Multiline / WithHint · Combo · ListBox · RadioButton");
    ImGui::TextDisabled("容器：Begin/End · MenuBar/Menu · Table · TabBar · Tree · Child · Group · Indent");
    ImGui::TextDisabled("其余：ProgressBar · PlotLines · ColorEdit3/4 · CollapsingHeader · Dummy · NewLine");

    float codeH = ImGui::GetContentRegionAvail().y - 90.0f;
    if (codeH < 60.0f) codeH = 60.0f;
    ImGui::InputTextMultiline("##impcode", const_cast<char*>(importText_.c_str()),
                              importText_.size() + 1, ImVec2(-1, codeH),
                              ImGuiInputTextFlags_ReadOnly);

    ImGui::BeginDisabled(importText_.empty());
    if (ImGui::Button("解析并替换画布", ImVec2(-1, 0))) {
        int nid = 1;
        std::vector<Node> parsed;
        int made = ParseImportedCode(importText_, &parsed, &nid);
        if (made == 0 || parsed.empty()) {
            status_ = "没解析出控件，检查一下代码写法";
            statusTime_ = 3.0f;
        } else {
            PushUndo();
            roots_ = parsed;
            nextId_ = nid;
            selectedId_ = -1;
            showImport_ = false;
            TouchProject();
            status_ = "已导入 " + std::to_string(made) + " 个节点";
            statusTime_ = 3.0f;
        }
    }
    ImGui::EndDisabled();

    ImGui::End();
}

// ============================ 变量表 ============================
static void CountBindRec(const std::vector<Node>& list, const std::string& name, int* hit) {
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i].bindVarName == name) ++(*hit);
        CountBindRec(list[i].children, name, hit);
    }
}

// 变量表窗口：声明变量、改类型无关的初值、删除。导出时只有绑定了的变量才会出现
// 历史：列出撤销栈，点一下直接跳回去（不用连点几十次撤销）
void Editor::RestoreSnapshot(int idx) {
    if (idx < 0 || idx >= (int)undoStack_.size()) return;
    Snapshot snap = undoStack_[idx];
    undoStack_.resize(idx);          // 这一条之后的历史作废
    redoStack_.clear();
    roots_ = snap.roots;
    vars_ = snap.vars;
    scenes_ = snap.scenes;
    activeScene_ = snap.activeScene;
    if (scenes_.empty()) {
        Scene sc; sc.name = "场景 1"; sc.roots = roots_; scenes_.push_back(sc); activeScene_ = 0;
    }
    if (activeScene_ < 0 || activeScene_ >= (int)scenes_.size()) activeScene_ = 0;
    roots_ = scenes_[activeScene_].roots;
    selectedId_ = snap.selectedId;
    nextId_ = snap.nextId;
    if (selectedId_ >= 0 && !FindNode(roots_, selectedId_)) selectedId_ = -1;
    selIds_.clear();
    bufOwner_ = -1;
    TouchProject();
    status_ = "已回到第 " + std::to_string(idx + 1) + " 步";
    statusTime_ = 2.0f;
}

void Editor::DrawHistoryPanel() {
    if (!showHistory_) return;
    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x * 0.42f, io.DisplaySize.y * 0.72f),
                             ImGuiCond_Appearing);
    if (!ImGui::Begin("历史记录", &showHistory_, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return;
    }
    ImGui::TextDisabled("最多保留 60 步；最近 12 步会随工程一起存盘");
    ImGui::Separator();
    if (undoStack_.empty()) {
        ImGui::TextDisabled("还没有可回退的操作");
    }
    // 从新到旧列出来
    for (int i = (int)undoStack_.size() - 1; i >= 0; --i) {
        const Snapshot& sn = undoStack_[i];
        int topNodes = 0;
        int scN = (int)sn.scenes.size();
        if (sn.activeScene >= 0 && sn.activeScene < scN)
            topNodes = (int)sn.scenes[sn.activeScene].roots.size();
        char line[128];
        std::snprintf(line, sizeof(line), "第 %d 步 · 场景 %d/%d · 顶层 %d 个", i + 1,
                      sn.activeScene + 1, scN, topNodes);
        ImGui::PushID(i);
        if (ImGui::Selectable(line, false, 0, ImVec2(0, 0))) RestoreSnapshot(i);
        ImGui::PopID();
    }
    ImGui::End();
}

// 一键生成 CMake 工程骨架：导出的 .cpp 旁边多一份 CMakeLists.txt + 构建说明
void Editor::ExportBuildFiles() {
    std::string dir = workDir_ + "/exports";
    EnsureDirLocal(dir);
    std::string cmake = dir + "/CMakeLists.txt";
    std::ofstream f(cmake.c_str(), std::ios::binary);
    if (!f.good()) {
        status_ = "写入失败：" + cmake;
        statusTime_ = 3.0f;
        return;
    }
    f << "cmake_minimum_required(VERSION 3.16)\n"
         "project(imgui_menu LANGUAGES CXX)\n\n"
         "set(CMAKE_CXX_STANDARD 17)\n"
         "set(CMAKE_CXX_STANDARD_REQUIRED ON)\n\n"
         "# dear imgui 放这里：imgui.cpp / imgui_draw.cpp / imgui_tables.cpp / imgui_widgets.cpp\n"
         "# 以及 backends/imgui_impl_glfw.cpp / backends/imgui_impl_opengl3.cpp\n"
         "set(IMGUI_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/imgui)\n\n"
         "add_executable(imgui_menu\n"
         "    main.cpp\n"
         "    ${IMGUI_DIR}/imgui.cpp\n"
         "    ${IMGUI_DIR}/imgui_draw.cpp\n"
         "    ${IMGUI_DIR}/imgui_tables.cpp\n"
         "    ${IMGUI_DIR}/imgui_widgets.cpp\n"
         "    ${IMGUI_DIR}/backends/imgui_impl_glfw.cpp\n"
         "    ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp\n"
         ")\n\n"
         "target_include_directories(imgui_menu PRIVATE ${IMGUI_DIR} ${IMGUI_DIR}/backends)\n"
         "find_package(glfw3 3.3 REQUIRED)\n"
         "find_package(OpenGL REQUIRED)\n"
         "target_link_libraries(imgui_menu PRIVATE glfw OpenGL::GL)\n";
    f.close();

    std::string readme = dir + "/README_BUILD.md";
    std::ofstream r(readme.c_str(), std::ios::binary);
    if (r) {
        r << "# 怎么编译这份界面\n\n"
             "1. 把 dear imgui 源码解到 `third_party/imgui`（含 `backends/`）。\n"
             "2. 本目录已经有 `main.cpp`（点「保存到文件 → 完整示例」生成），改名为 main.cpp。\n"
             "3. `cmake -B build && cmake --build build`，然后跑 `build/imgui_menu`。\n"
             "4. 代码注释里的 `assets/xxx` 对应本目录 `assets/` 下的文件，纹理要自己加载。\n\n"
             "这份骨架只保证依赖和入口齐全，不替你做资源加载与平台适配。\n";
        r.close();
    }
    status_ = "已生成 CMakeLists.txt 与 README_BUILD.md：" + dir;
    statusTime_ = 3.0f;
}

void Editor::DrawCodePanel() {
    if (!showCode_) return;

    // 输入中由顶栏接管（顶栏在视线内、键盘盖不到），这里先不画，免得两块窗口打架
    if (sysTarget_ == 7) return;

    ImGuiIO& io = ImGui::GetIO();
    ImGui::SetNextWindowSize(ImVec2(io.DisplaySize.x * 0.54f, io.DisplaySize.y * 0.86f),
                             ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.52f, io.DisplaySize.y * 0.52f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    if (!ImGui::Begin("C++ 代码（实时）", &showCode_, ImGuiWindowFlags_NoCollapse)) {
        ImGui::End();
        return;
    }

    // 跟随：没被手改过就每帧按当前界面重新生成，改控件立即能看到代码变化
    if (codeFollow_ && !codeTouched_)
        codeText_ = codegen::Snippet(roots_, &style_, &vars_);

    const float bw = 0.0f;   // 0 = 按文字自适应
    (void)bw;

    if (ImGui::Button(T("刷新"), ImVec2(0, 0))) {
        codeText_ = codegen::Snippet(roots_, &style_, &vars_);
        codeTouched_ = false;
        status_ = "已按当前界面重新生成";
        statusTime_ = 1.6f;
    }
    ImGui::SameLine();
    std::string sysEditLabel = std::string(T("编辑")) + "（系统输入法）";
    ImGui::BeginDisabled(sysTarget_ == 7);
    if (ImGui::Button(sysEditLabel.c_str(), ImVec2(0, 0))) OpenCodeInput();
    ImGui::EndDisabled();
    if (ImGui::IsItemHovered() && sysTarget_ == 7)
        ImGui::SetTooltip("正在输入中：顶栏点「完成」再继续");
    ImGui::SameLine();
    if (ImGui::Button(T("复制"), ImVec2(0, 0))) {
        JavaInputCopy(codeText_.c_str());
        status_ = "代码已复制";
        statusTime_ = 1.6f;
    }
    ImGui::SameLine();
    ImGui::Checkbox(T("跟随界面"), &codeFollow_);
    if (ImGui::IsItemHovered())
        ImGui::SetTooltip("打开时界面一改代码就跟着重生成；手动改过代码会自动停在这一版");

    ImGui::Spacing();

    // 应用：把代码解析回节点树；试玩则同时进试玩模式
    auto applyToCanvas = [this](bool play) {
        if (codeText_.empty()) {
            status_ = "代码是空的";
            statusTime_ = 2.0f;
            return;
        }
        int nid = 1;
        std::vector<Node> parsed;
        int made = ParseImportedCode(codeText_, &parsed, &nid);
        if (made == 0 || parsed.empty()) {
            status_ = "没解析出控件：这段代码不是本编辑器认得的写法";
            statusTime_ = 3.0f;
            return;
        }
        PushUndo();
        roots_ = parsed;
        nextId_ = nid;
        selectedId_ = -1;
        selIds_.clear();
        if (play) playMode_ = true;
        TouchProject();
        status_ = play ? ("已应用 " + std::to_string(made) + " 个节点，进入试玩")
                       : ("已应用 " + std::to_string(made) + " 个节点");
        statusTime_ = 3.0f;
    };

    if (ImGui::Button(T("应用到画布"), ImVec2(160, 0))) applyToCanvas(false);
    ImGui::SameLine();
    {
        ImGui::PushStyleColor(ImGuiCol_Button, ImVec4(0.76f, 0.45f, 0.10f, 1.0f));
        if (ImGui::Button(T("应用并试玩"), ImVec2(160, 0))) applyToCanvas(true);
        ImGui::PopStyleColor();
    }

    char lines[64];
    std::snprintf(lines, sizeof(lines), "%d 行 / %d 字节", (int)std::count(codeText_.begin(), codeText_.end(), '\n') + 1,
                  (int)codeText_.size());
    ImGui::SameLine();
    ImGui::TextDisabled("%s", lines);

    ImGui::Spacing();
    float h = ImGui::GetContentRegionAvail().y;
    if (h < 80.0f) h = 80.0f;
    ImGui::InputTextMultiline("##codesrc", const_cast<char*>(codeText_.c_str()),
                              codeText_.size() + 1, ImVec2(-1, h),
                              ImGuiInputTextFlags_ReadOnly);

    ImGui::End();
}

void Editor::DrawVarsPopup() {
    if (!showVars_) return;
    ImGuiIO& io = ImGui::GetIO();
    float w = io.DisplaySize.x * 0.78f;
    float h = io.DisplaySize.y * 0.74f;
    if (w > 760.0f) w = 760.0f;
    if (h > 620.0f) h = 620.0f;
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    bool open = true;
    ImGui::Begin(T("变量表"), &open, ImGuiWindowFlags_NoSavedSettings);
    if (!open) { showVars_ = false; ImGui::End(); return; }

    // 新建：四种常用类型并排
    float bw = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x * 3.0f) / 4.0f;
    if (ImGui::Button("＋ bool", ImVec2(bw, 0))) NewVar(VARD_BOOL);
    ImGui::SameLine();
    if (ImGui::Button("＋ int", ImVec2(bw, 0))) NewVar(VARD_INT);
    ImGui::SameLine();
    if (ImGui::Button("＋ float", ImVec2(bw, 0))) NewVar(VARD_FLOAT);
    ImGui::SameLine();
    if (ImGui::Button("＋ text", ImVec2(bw, 0))) NewVar(VARD_TEXT);

    ImGui::TextDisabled("绑定了变量的控件，导出时用变量名 + 这里的初值；多个控件可共用一个变量");
    ImGui::Separator();

    if (vars_.empty()) {
        ImGui::TextDisabled("还没有变量。点上面按钮加一个，或者到属性面板里「新建变量并绑定」");
    }

    int delIdx = -1;
    for (size_t i = 0; i < vars_.size(); ++i) {
        VarDecl& v = vars_[i];
        ImGui::PushID((int)i + 9000);

        // 名字：点一下唤起键盘改名，与节点的变量名同一套输入通道
        bool editing = (sysTarget_ == 6 && varEditIdx_ == (int)i);
        std::string nb = v.name + (editing ? " ✎" : "");
        if (ImGui::Button(nb.c_str(), ImVec2(150, 0))) {
            nameEditWhat_ = 0;
            varEditIdx_ = (int)i;
            OpenInput(6, nullptr);
        }
        ImGui::SameLine();
        ImGui::TextDisabled("%-6s", VarKindName(v.kind));
        ImGui::SameLine();

        float editW = 160.0f;
        switch (v.kind) {
            case VARD_BOOL:
                ImGui::Checkbox("##bv", &v.b);
                break;
            case VARD_INT:
                ImGui::SetNextItemWidth(editW);
                if (ImGui::DragInt("##iv", &v.i, 0.2f, -1000000, 1000000)) TouchProject();
                break;
            case VARD_FLOAT:
                ImGui::SetNextItemWidth(editW);
                if (ImGui::DragFloat("##fv", &v.f, 0.05f, -1000000.0f, 1000000.0f, "%.3f"))
                    TouchProject();
                break;
            case VARD_TEXT:
                ImGui::TextDisabled("%s", v.s.empty() ? "（空串）" : v.s.c_str());
                break;
            default: {
                ImGui::SetNextItemWidth(editW);
                if (ImGui::DragFloat4("##vv", v.v, 0.02f, -1000000.0f, 1000000.0f, "%.2f"))
                    TouchProject();
                break;
            }
        }

        ImGui::SameLine();
        int hit = 0;
        CountBindRec(roots_, v.name, &hit);
        ImGui::TextDisabled(hit ? "绑定 %d 处" : "未使用", hit);

        ImGui::SameLine();
        if (ImGui::SmallButton(T("删除"))) delIdx = (int)i;
        ImGui::PopID();
    }

    if (delIdx >= 0) {
        PushUndo();
        std::string gone = vars_[delIdx].name;
        vars_.erase(vars_.begin() + delIdx);
        // 绑定清理交给 EnsureBoundVars：名字不存在的一律摘掉
        EnsureBoundVars();
        TouchProject();
        status_ = "已删除变量 " + gone;
        statusTime_ = 1.8f;
    }

    ImGui::Separator();
    if (ImGui::Button(T("完成"), ImVec2(120, 0))) showVars_ = false;
    ImGui::End();
}

// ============================ 变量监视器 ============================
// 变量本身不在预览里跑（预览直接改节点字段），所以「实时值」取第一个绑定控件的当前值：
// 试玩时拖动滑块，这里的数字会跟着变，用来确认绑定关系对不对
static Node* FindBoundNode(std::vector<Node>& list, const std::string& varName) {
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i].bindVarName == varName) return &list[i];
        if (Node* r = FindBoundNode(list[i].children, varName)) return r;
    }
    return nullptr;
}

static std::string NodeValueText(const Node& n) {
    char b[128];
    switch (n.type) {
        case NODE_CHECKBOX:
        case NODE_CHECKBOX_FLAGS:
        case NODE_SELECTABLE:
        case NODE_MENU_ITEM:
            return n.boolValue ? "true" : "false";
        case NODE_SLIDER:
        case NODE_DRAGFLOAT:
        case NODE_INPUTFLOAT:
        case NODE_PROGRESSBAR:
        case NODE_SLIDER_ANGLE:
            std::snprintf(b, sizeof(b), "%.3f", n.sliderValue);
            return b;
        case NODE_SLIDERINT:
        case NODE_DRAGINT:
        case NODE_INPUTINT:
            std::snprintf(b, sizeof(b), "%d", n.intValue);
            return b;
        case NODE_COMBO:
        case NODE_LISTBOX:
        case NODE_RADIO:
            std::snprintf(b, sizeof(b), "idx %d", n.comboIndex);
            return b;
        case NODE_COLOREDIT3:
            std::snprintf(b, sizeof(b), "%.2f %.2f %.2f", n.vec[0], n.vec[1], n.vec[2]);
            return b;
        default:
            break;
    }
    if (n.type == NODE_NUM2 || n.type == NODE_NUM3 || n.type == NODE_NUM4) {
        std::snprintf(b, sizeof(b), "%.2f %.2f %.2f", n.vec[0], n.vec[1], n.vec[2]);
        return b;
    }
    if (n.type == NODE_INPUTTEXT || n.type == NODE_INPUTTEXT_ML || n.type == NODE_INPUTTEXT_HINT)
        return std::string(n.textBuf);
    return "—";
}

void Editor::DrawVarMonitor() {
    if (!showVarMonitor_) return;
    ImGuiIO& io = ImGui::GetIO();
    float w = 320.0f;
    if (w > io.DisplaySize.x * 0.6f) w = io.DisplaySize.x * 0.6f;
    ImGui::SetNextWindowSize(ImVec2(w, 0), ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x - w - 24.0f, 96.0f), ImGuiCond_Appearing);
    if (!ImGui::Begin(T("变量监视"), &showVarMonitor_,
                      ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize)) {
        ImGui::End();
        return;
    }
    if (vars_.empty()) ImGui::TextDisabled("没有变量");
    for (size_t i = 0; i < vars_.size(); ++i) {
        Node* bn = FindBoundNode(roots_, vars_[i].name);
        std::string val = bn ? NodeValueText(*bn) : std::string("未绑定");
        ImGui::TextColored(ImVec4(0.52f, 0.62f, 0.78f, 1.0f), "%s", vars_[i].name.c_str());
        ImGui::SameLine();
        ImGui::TextDisabled("%s", VarKindName(vars_[i].kind));
        ImGui::SameLine();
        if (bn) ImGui::Text("%s", val.c_str());
        else ImGui::TextDisabled("%s", val.c_str());
    }
    ImGui::Separator();
    ImGui::TextDisabled("试玩时操作控件，值会跟着变");
    ImGui::End();
}

// ============================ 层级树 ============================
// 和画布双向联动：点树 → 选中节点；选中节点在树里高亮
void Editor::DrawTreePanel() {
    // 搜索：按标签 / 类型名过滤，只有命中的分支展开
    if (ImGui::Button(treeFilter_.empty() ? "搜索节点" : treeFilter_.c_str(), ImVec2(-1, 0)))
        OpenInput(9, nullptr);
    if (!treeFilter_.empty()) {
        ImGui::SameLine(0, 4);
        if (ImGui::SmallButton("×")) { treeFilter_.clear(); }
    }
    ImGui::TextDisabled("层级 · 点一行即选中，容器点三角展开");
    ImGui::Separator();

    if (roots_.empty()) {
        ImGui::TextDisabled("场景为空，先去「组件」加一个");
        return;
    }

    // 命中判定：自己命中，或后代里有命中的
    std::function<bool(const Node&)> hit = [&](const Node& n) {
        if (treeFilter_.empty()) return true;
        const std::string& f = treeFilter_;
        auto has = [&](const std::string& hay) {
            if (hay.size() < f.size()) return false;
            for (size_t i = 0; i + f.size() <= hay.size(); ++i) {
                bool ok = true;
                for (size_t k = 0; k < f.size(); ++k) {
                    char a = hay[i + k], b = f[k];
                    if (a >= 'A' && a <= 'Z') a = (char)(a - 'A' + 'a');
                    if (b >= 'A' && b <= 'Z') b = (char)(b - 'A' + 'a');
                    if (a != b) { ok = false; break; }
                }
                if (ok) return true;
            }
            return false;
        };
        if (has(n.label) || has(NodeName(n.type))) return true;
        for (size_t i = 0; i < n.children.size(); ++i)
            if (hit(n.children[i])) return true;
        return false;
    };

    std::function<void(std::vector<Node>&, int)> walk = [&](std::vector<Node>& list, int depth) {
        for (size_t i = 0; i < list.size(); ++i) {
            Node& n = list[i];
            if (!hit(n)) continue;
            ImGui::PushID(n.id);

            ImGuiTreeNodeFlags flags = ImGuiTreeNodeFlags_OpenOnArrow |
                                       ImGuiTreeNodeFlags_SpanAvailWidth |
                                       ImGuiTreeNodeFlags_DefaultOpen;
            if (n.children.empty()) flags |= ImGuiTreeNodeFlags_Leaf | ImGuiTreeNodeFlags_NoTreePushOnOpen;
            bool inSel = false;
            for (size_t k = 0; k < selIds_.size(); ++k) if (selIds_[k] == n.id) inSel = true;
            if (inSel) flags |= ImGuiTreeNodeFlags_Selected;

            std::string caption = n.label.empty() ? std::string("（空）") : n.label;
            caption += "  ·  " + std::string(NodeName(n.type));
            if (!n.bindVarName.empty()) caption += "  →" + n.bindVarName;

            bool isOpen = ImGui::TreeNodeEx("##t", flags, "%s", caption.c_str());
            if (ImGui::IsItemClicked() && !ImGui::IsItemToggledOpen()) {
                if (multiSel_) ToggleSelect(n.id);
                else SelectNode(n.id);
            }

            if (isOpen && !n.children.empty()) {
                walk(n.children, depth + 1);
                ImGui::TreePop();
            }
            ImGui::PopID();
        }
    };
    walk(roots_, 0);

    ImGui::Spacing();
    ImGui::Separator();
    if (selectedId_ >= 0) {
        const Node* cur = FindNode(roots_, selectedId_);
        if (cur) ImGui::TextColored(ImVec4(0.45f, 0.80f, 0.60f, 1.0f), "选中 #%d %s", cur->id,
                                    NodeName(cur->type));
    } else {
        ImGui::TextDisabled("未选中");
    }

    if (selectedId_ >= 0) {
        ImGui::TextDisabled("同层顺序（拖动画布的替代方案）");
        float half3 = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
        if (ImGui::Button("上移", ImVec2(half3, 0))) {
            int id = selectedId_;
            PushUndo();
            if (!MoveNodeWithinSiblings(roots_, id, -1)) {
                DoUndo();
                status_ = "已经在最上面了";
                statusTime_ = 1.6f;
            } else {
                TouchProject();
                status_ = "已上移";
                statusTime_ = 1.2f;
            }
        }
        ImGui::SameLine();
        if (ImGui::Button("下移", ImVec2(half3, 0))) {
            int id = selectedId_;
            PushUndo();
            if (!MoveNodeWithinSiblings(roots_, id, 1)) {
                DoUndo();
                status_ = "已经在最下面了";
                statusTime_ = 1.6f;
            } else {
                TouchProject();
                status_ = "已下移";
                statusTime_ = 1.2f;
            }
        }
    }
}

// ============================ 场景管理 ============================
static bool s_scenePopPrev = false;
void Editor::DrawScenePopup() {
    if (!showScenes_) { s_scenePopPrev = false; return; }
    ImGuiIO& io = ImGui::GetIO();
    float w = io.DisplaySize.x * 0.46f;
    if (w > 460.0f) w = 460.0f;
    if (w < 280.0f) w = 280.0f;
    ImGui::SetNextWindowSize(ImVec2(w, 0), ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.42f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    bool open = true;
    ImGui::Begin(T("场景"), &open, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
    if (!open) { showScenes_ = false; ImGui::End(); return; }

    if (!s_scenePopPrev) SyncScene();   // 只在打开时同步一次，别每帧拷整棵树
    s_scenePopPrev = true;
    ImGui::TextDisabled("当前工程共 %d 个场景，导出的是当前场景", (int)scenes_.size());
    ImGui::Separator();

    for (size_t i = 0; i < scenes_.size(); ++i) {
        ImGui::PushID((int)i + 5000);
        bool act = ((int)i == activeScene_);
        if (act) ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.45f, 0.80f, 0.60f, 1.0f));
        std::string nm = scenes_[i].name + (act ? "  ·当前" : "");
        if (ImGui::Button(nm.c_str(), ImVec2(150, 0))) SwitchScene((int)i);
        if (act) ImGui::PopStyleColor();
        ImGui::SameLine();
        // 改个名：复用名字输入通道（target 6 + nameEditWhat_ = 1）
        if (ImGui::SmallButton(T("改名"))) {
            nameEditWhat_ = 1;
            varEditIdx_ = (int)i;
            OpenInput(6, nullptr);
        }
        ImGui::SameLine();
        ImGui::BeginDisabled(scenes_.size() <= 1);
        if (ImGui::SmallButton(T("删除"))) DeleteScene((int)i);
        ImGui::EndDisabled();
        ImGui::SameLine();
        ImGui::TextDisabled("%d 个顶层节点", (int)scenes_[i].roots.size());
        ImGui::PopID();
    }

    ImGui::Separator();
    if (ImGui::Button(T("＋ 新建空白场景"), ImVec2(-1, 0))) {
        NewScene();
        showScenes_ = false;
    }
    ImGui::TextDisabled("切换/新建/删除都进撤销栈，按错了撤销即可");
    ImGui::End();
}

// ============================ 素材面板 ============================
void Editor::DrawAssetsPopup() {
    // 系统选择器回来的图片：Java 侧已经拷进 assets，这里只刷新列表
    {
        std::string picked = TakePickedImage();
        if (!picked.empty()) {
            size_t sl = picked.find_last_of('/');
            std::string nm = (sl == std::string::npos) ? picked : picked.substr(sl + 1);
            ScanAssets();
            status_ = "已导入素材 " + nm;
            statusTime_ = 2.2f;
        }
    }

    if (!showAssets_) return;
    ImGuiIO& io = ImGui::GetIO();
    float w = io.DisplaySize.x * 0.62f;
    float h = io.DisplaySize.y * 0.66f;
    if (w > 620.0f) w = 620.0f;
    if (h > 520.0f) h = 520.0f;
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    bool open = true;
    ImGui::Begin(T("素材"), &open, ImGuiWindowFlags_NoSavedSettings);
    if (!open) { showAssets_ = false; ImGui::End(); return; }

    float halfW = (ImGui::GetContentRegionAvail().x - ImGui::GetStyle().ItemSpacing.x) * 0.5f;
    if (ImGui::Button(T("＋ 导入图片"), ImVec2(halfW, 0))) OpenImagePicker();
    ImGui::SameLine();
    if (ImGui::Button(T("刷新"), ImVec2(halfW, 0))) ScanAssets();

    ImGui::TextDisabled("目录：%s", assetsDir().c_str());
    ImGui::TextDisabled("也可以在电脑上把文件直接丢进这个目录，点刷新即可");
    ImGui::Separator();

    const Node* sel = Selected();
    bool selIsImage = sel && (sel->type == NODE_IMAGE || sel->type == NODE_IMAGE_BUTTON);

    if (assets_.empty()) {
        ImGui::TextDisabled("还没有素材。点上面「导入图片」，或用系统文件管理器放进上面的目录。");
    }

    std::string delName;
    for (size_t i = 0; i < assets_.size(); ++i) {
        const AssetInfo& a = assets_[i];
        ImGui::PushID((int)i + 300);
        std::string nm = a.name;
        if (nm.size() > 34) nm = nm.substr(0, 33) + "…";
        ImGui::Text("%s", nm.c_str());
        ImGui::SameLine(230.0f);
        if (a.image && a.w > 0)
            ImGui::TextDisabled("%d×%d", a.w, a.h);
        else
            ImGui::TextDisabled("—");
        ImGui::SameLine(320.0f);
        ImGui::TextDisabled("%.0f KB", a.size / 1024.0);
        ImGui::SameLine(400.0f);
        ImGui::BeginDisabled(!selIsImage);
        if (ImGui::SmallButton(T("指给选中"))) BindAssetToSelected(a.name);
        ImGui::EndDisabled();
        ImGui::SameLine();
        if (ImGui::SmallButton(T("删除"))) delName = a.name;
        ImGui::PopID();
    }
    if (!delName.empty()) DeleteAsset(delName);

    ImGui::Separator();
    if (selIsImage) {
        ImGui::TextColored(ImVec4(0.45f, 0.80f, 0.60f, 1.0f), "选中图片控件：%s",
                           sel->extra.empty() ? "（还没指定素材）" : sel->extra.c_str());
    } else {
        ImGui::TextDisabled("选中预览里的图片控件，就能把素材指给它；导出时代码里会带素材文件名注释");
    }
    ImGui::End();
}

// ============================ 界面模板 ============================
// 模板就是预先搭好的一棵节点树，全部用已有控件，导出的代码和手搭的没有区别。
void Editor::AddTemplate(int which) {
    PushUndo();

    auto mk = [&](int type, const std::string& label) {
        Node n;
        n.id = nextId_++;
        n.type = type;
        n.label = label;
        return n;
    };
    // 位置错开，连着加几个模板也不会完全重叠
    float bx = 40.0f + (float)((int)roots_.size() % 4) * 28.0f;
    float by = 40.0f + (float)((int)roots_.size() % 4) * 28.0f;

    Node win = mk(NODE_WINDOW, "窗口");
    win.noCollapse = true;
    win.noResize = true;

    if (which == 0) {
        // ---- 登录框 ----
        win.label = "登录";
        win.width = 320.0f;
        win.height = 268.0f;
        win.children.push_back(mk(NODE_TEXT, "账号"));
        Node u = mk(NODE_INPUTTEXT_HINT, "");
        u.extra = "手机号 / 邮箱";
        u.width = 280.0f;
        u.height = 30.0f;
        win.children.push_back(u);
        win.children.push_back(mk(NODE_TEXT, "密码"));
        Node pw = mk(NODE_INPUTTEXT_HINT, "");
        pw.extra = "请输入密码";
        pw.width = 280.0f;
        pw.height = 30.0f;
        win.children.push_back(pw);
        win.children.push_back(mk(NODE_SPACING, ""));
        win.children.push_back(mk(NODE_CHECKBOX, "记住我"));
        win.children.push_back(mk(NODE_SPACING, ""));
        Node ok = mk(NODE_BUTTON, "登录");
        ok.width = 150.0f;
        ok.height = 34.0f;
        win.children.push_back(ok);
        win.children.push_back(mk(NODE_SAME_LINE, ""));
        Node cancel = mk(NODE_BUTTON, "取消");
        cancel.width = 110.0f;
        cancel.height = 34.0f;
        win.children.push_back(cancel);

    } else if (which == 1) {
        // ---- 设置页：标签页 + 各类开关 ----
        win.label = "设置";
        win.width = 360.0f;
        win.height = 300.0f;

        Node tabs = mk(NODE_TABBAR, "标签页");
        tabs.label = "";

        Node t1 = mk(NODE_GROUP, "通用");
        t1.children.push_back(mk(NODE_CHECKBOX, "开机自启"));
        t1.children.push_back(mk(NODE_CHECKBOX, "自动更新"));
        Node vol = mk(NODE_SLIDER, "音量");
        vol.sliderMin = 0.0f;
        vol.sliderMax = 100.0f;
        vol.sliderValue = 70.0f;
        t1.children.push_back(vol);

        Node t2 = mk(NODE_GROUP, "画面");
        Node bri = mk(NODE_SLIDER, "亮度");
        bri.sliderMin = 0.0f;
        bri.sliderMax = 100.0f;
        bri.sliderValue = 55.0f;
        t2.children.push_back(bri);
        Node res = mk(NODE_COMBO, "分辨率");
        res.comboItems = "1280×720,1920×1080,2560×1440";
        t2.children.push_back(res);
        t2.children.push_back(mk(NODE_CHECKBOX, "垂直同步"));

        tabs.children.push_back(t1);
        tabs.children.push_back(t2);
        win.children.push_back(tabs);

        win.children.push_back(mk(NODE_SEPARATOR, ""));
        Node apply = mk(NODE_BUTTON, "应用");
        apply.width = 130.0f;
        apply.height = 34.0f;
        win.children.push_back(apply);
        win.children.push_back(mk(NODE_SAME_LINE, ""));
        Node closeB = mk(NODE_BUTTON, "关闭");
        closeB.width = 100.0f;
        closeB.height = 34.0f;
        win.children.push_back(closeB);

    } else if (which == 2) {
        // ---- 顶部工具栏：无标题栏窗口，一排按钮 ----
        win.label = "工具栏";
        win.noTitleBar = true;
        win.autoResize = true;
        win.width = 440.0f;
        win.height = 56.0f;
        win.posX = 0.0f;
        win.posY = 0.0f;
        const char* items[5] = {"新建", "打开", "保存", "撤销", "帮助"};
        for (int i = 0; i < 5; ++i) {
            Node b = mk(NODE_BUTTON, items[i]);
            b.width = 74.0f;
            b.height = 34.0f;
            win.children.push_back(b);
            if (i < 4) win.children.push_back(mk(NODE_SAME_LINE, ""));
        }

    } else {
        // ---- 消息弹窗 ----
        win.label = "确认";
        win.width = 380.0f;
        win.height = 180.0f;
        Node msg = mk(NODE_TEXTWRAP, "确定要删除这个场景吗？删除后可以撤销，但未保存的改动会一起丢失。");
        win.children.push_back(msg);
        win.children.push_back(mk(NODE_SEPARATOR, ""));
        Node yes = mk(NODE_BUTTON, "确定");
        yes.width = 130.0f;
        yes.height = 34.0f;
        win.children.push_back(yes);
        win.children.push_back(mk(NODE_SAME_LINE, ""));
        Node no = mk(NODE_BUTTON, "取消");
        no.width = 110.0f;
        no.height = 34.0f;
        win.children.push_back(no);
    }

    win.posX = SnapValue(bx);
    win.posY = SnapValue(by);
    int newId = win.id;
    roots_.push_back(win);
    SelectNode(newId);
    TouchProject();
    status_ = std::string("已插入模板：") + win.label;
    statusTime_ = 2.0f;
}

void Editor::DrawTemplatePopup() {
    if (!showTemplates_) return;
    ImGuiIO& io = ImGui::GetIO();
    float w = io.DisplaySize.x * 0.5f;
    if (w > 430.0f) w = 430.0f;
    ImGui::SetNextWindowSize(ImVec2(w, 0), ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.45f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    bool open = true;
    ImGui::Begin(T("模板"), &open, ImGuiWindowFlags_NoSavedSettings | ImGuiWindowFlags_AlwaysAutoResize);
    if (!open) { showTemplates_ = false; ImGui::End(); return; }

    ImGui::TextDisabled("点一下插到当前场景，之后当普通节点改");
    ImGui::Separator();

    struct Tpl { const char* name; const char* desc; };
    static const Tpl tpls[4] = {
        {"登录框", "账号 / 密码输入 + 记住我 + 登录取消"},
        {"设置页", "标签页骨架：通用 / 画面 + 应用按钮"},
        {"工具栏", "无标题栏窗口，一排按钮贴顶"},
        {"消息弹窗", "说明文字 + 确定取消"},
    };
    float full = ImGui::GetContentRegionAvail().x;
    for (int i = 0; i < 4; ++i) {
        ImGui::PushID(i + 900);
        if (ImGui::Button(tpls[i].name, ImVec2(full, ImGui::GetFrameHeight() * 1.25f))) {
            AddTemplate(i);
            showTemplates_ = false;
        }
        ImGui::TextDisabled("   %s", tpls[i].desc);
        ImGui::PopID();
    }
    ImGui::Separator();
    ImGui::TextDisabled("模板都在当前场景里，插完可以整体拖动");
    ImGui::End();
}

// ============================ 性能统计 ============================
void Editor::CountStats(const std::vector<Node>& list, int depth,
                        int* nodes, int* containers, int* maxDepth) const {
    for (size_t i = 0; i < list.size(); ++i) {
        const Node& n = list[i];
        (*nodes)++;
        if (kNodeTypes[n.type].container) (*containers)++;
        if (depth > *maxDepth) *maxDepth = depth;
        CountStats(n.children, depth + 1, nodes, containers, maxDepth);
    }
}

void Editor::DrawStatsOverlay(ImVec2 imMin, ImVec2 imSize) {
    int nodes = 0, containers = 0, maxDepth = 0;
    CountStats(roots_, 1, &nodes, &containers, &maxDepth);
    // 树里头单独统计一次，看的是「有多少个末端控件」
    int leafs = nodes - containers;

    char l1[96], l2[64], l3[80];
    std::snprintf(l1, sizeof(l1), "%s %d  %s %d", T("控件"), nodes, T("容器"), containers);
    std::snprintf(l2, sizeof(l2), "%s %.1f", T("帧率"), ImGui::GetIO().Framerate);
    std::snprintf(l3, sizeof(l3), "%s %d", T("最大嵌套"), maxDepth);
    bool deep = maxDepth >= 5;

    ImDrawList* dl = ImGui::GetWindowDrawList();
    ImVec2 t1 = ImGui::CalcTextSize(l1);
    ImVec2 t2 = ImGui::CalcTextSize(l2);
    ImVec2 t3 = ImGui::CalcTextSize(l3);
    ImVec2 t4 = ImGui::CalcTextSize("嵌套偏深，建议拆成组");
    float pad = 8.0f;
    float lh = ImGui::GetTextLineHeight() + 3.0f;
    float wmax = std::max(std::max(t1.x, t2.x), std::max(t3.x, deep ? t4.x : 0.0f));
    float bw = wmax + pad * 2.0f;
    float bh = lh * (deep ? 4.0f : 3.0f) + pad * 1.4f;

    ImVec2 p(imMin.x + imSize.x - bw - 8.0f, imMin.y + 8.0f);
    if (p.x < imMin.x + 4.0f) p.x = imMin.x + 4.0f;

    dl->AddRectFilled(p, ImVec2(p.x + bw, p.y + bh), IM_COL32(12, 14, 18, 190), 6.0f);
    dl->AddRect(p, ImVec2(p.x + bw, p.y + bh), IM_COL32(90, 110, 140, 160), 6.0f);

    ImU32 cText = IM_COL32(230, 236, 245, 255);
    ImU32 cDim = IM_COL32(150, 200, 175, 255);
    float y = p.y + pad * 0.7f;
    dl->AddText(ImVec2(p.x + pad, y), cText, l1);
    y += lh;
    dl->AddText(ImVec2(p.x + pad, y), cDim, l2);
    y += lh;
    dl->AddText(ImVec2(p.x + pad, y), deep ? IM_COL32(240, 176, 60, 255) : cText, l3);
    if (deep) {
        y += lh;
        dl->AddText(ImVec2(p.x + pad, y), IM_COL32(240, 176, 60, 255), "嵌套偏深，建议拆成组");
    }
    (void)leafs;
}

// ======================== 组合控件：封装 / 解散 ========================
int Editor::WrapSelectionAsComposite() {
    std::vector<int> ids;
    if (HasMulti()) {
        ids = selIds_;
    } else if (selectedId_ >= 0) {
        ids.push_back(selectedId_);
    }
    if (ids.empty()) {
        status_ = "先选中要打包的控件（多选可以一次选一批）";
        statusTime_ = 2.2f;
        return -1;
    }

    std::vector<Node>* parent = FindSiblings(roots_, ids[0]);
    if (!parent) return -1;

    // 只收同一个父容器里的节点：跨容器的没法排成一个组
    std::vector<Node> picked;
    std::vector<int> pickedIdx;
    int skipped = 0;
    for (size_t k = 0; k < ids.size(); ++k) {
        bool found = false;
        for (size_t i = 0; i < parent->size(); ++i) {
            if ((*parent)[i].id == ids[k]) {
                found = true;
                break;
            }
        }
        if (!found) { skipped++; continue; }
    }
    for (size_t i = 0; i < parent->size(); ++i) {
        for (size_t k = 0; k < ids.size(); ++k) {
            if ((*parent)[i].id == ids[k]) {
                picked.push_back((*parent)[i]);
                pickedIdx.push_back((int)i);
                break;
            }
        }
    }
    if (picked.empty()) {
        status_ = "选中的控件不在同一个容器里，没法打包";
        statusTime_ = 2.4f;
        return -1;
    }

    PushUndo();
    int insertAt = pickedIdx[0];

    Node comp;
    comp.id = nextId_++;
    comp.type = NODE_COMPOSITE;
    comp.label = "组合控件";
    comp.extra = "Widget" + std::to_string(comp.id);
    comp.children = picked;

    // 从父列表里摘掉原来的，从后往前删，前面的下标才不会乱
    for (int k = (int)pickedIdx.size() - 1; k >= 0; --k) {
        int idx = pickedIdx[k];
        if (idx >= 0 && idx < (int)parent->size()) parent->erase(parent->begin() + idx);
    }
    if (insertAt > (int)parent->size()) insertAt = (int)parent->size();
    parent->insert(parent->begin() + insertAt, comp);

    multiSel_ = false;
    selIds_.clear();
    SelectNode(comp.id);
    TouchProject();
    status_ = skipped > 0 ? "已封装为组合控件（有 " + std::to_string(skipped) + " 个跨容器的没带上）"
                          : "已封装为组合控件：导出时是一个独立函数";
    statusTime_ = 2.6f;
    return comp.id;
}

void Editor::UnwrapComposite(int id) {
    std::vector<Node>* parent = FindSiblings(roots_, id);
    if (!parent) return;
    int idx = -1;
    for (size_t i = 0; i < parent->size(); ++i) {
        if ((*parent)[i].id == id) { idx = (int)i; break; }
    }
    if (idx < 0) return;

    PushUndo();
    std::vector<Node> kids = (*parent)[idx].children;
    parent->erase(parent->begin() + idx);
    for (size_t i = 0; i < kids.size(); ++i)
        parent->insert(parent->begin() + idx + (int)i, kids[i]);
    int first = kids.empty() ? -1 : kids[0].id;
    SelectNode(first);
    TouchProject();
    status_ = "已解散组合，子控件放回原来的位置";
    statusTime_ = 2.2f;
}

// ============================ 动画演示 ============================
// 说明：这里的动画是编辑器自己在动，给的是「这么写能得到什么效果」的参照。
// ImGui 没有动画系统，登录框淡入这种要靠时间插值，所以右下角给一段可复制的示范代码。
void Editor::DrawAnimDemo() {
    if (!showAnim_) return;
    ImGuiIO& io = ImGui::GetIO();
    float w = io.DisplaySize.x * 0.5f;
    if (w > 460.0f) w = 460.0f;
    float h = io.DisplaySize.y * 0.72f;
    if (h > 620.0f) h = 620.0f;
    ImGui::SetNextWindowSize(ImVec2(w, h), ImGuiCond_Appearing);
    ImGui::SetNextWindowPos(ImVec2(io.DisplaySize.x * 0.5f, io.DisplaySize.y * 0.5f),
                            ImGuiCond_Appearing, ImVec2(0.5f, 0.5f));
    bool open = true;
    ImGui::Begin(T("动画演示"), &open, ImGuiWindowFlags_NoSavedSettings);
    if (!open) { showAnim_ = false; ImGui::End(); return; }

    float t = (float)ImGui::GetTime();

    ImGui::TextColored(ImVec4(0.52f, 0.62f, 0.78f, 1.0f), "1 · 淡入淡出");
    ImGui::TextDisabled("alpha = 0.5 - 0.5 * cos(t * π)，两秒一个来回");
    {
        float a = 0.5f - 0.5f * cosf(t * 3.14159f);
        ImDrawList* dl = ImGui::GetWindowDrawList();
        ImVec2 p = ImGui::GetCursorScreenPos();
        float bw = ImGui::GetContentRegionAvail().x;
        float bh = ImGui::GetFrameHeight() * 1.6f;
        dl->AddRectFilled(p, ImVec2(p.x + bw, p.y + bh),
                          ImGui::GetColorU32(ImVec4(0.26f, 0.59f, 0.98f, a)), 6.0f);
        ImVec2 ts = ImGui::CalcTextSize("淡入淡出的提示条");
        dl->AddText(ImVec2(p.x + (bw - ts.x) * 0.5f, p.y + (bh - ts.y) * 0.5f),
                    ImGui::GetColorU32(ImVec4(1, 1, 1, a)), "淡入淡出的提示条");
        ImGui::Dummy(ImVec2(bw, bh));
    }

    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.52f, 0.62f, 0.78f, 1.0f), "2 · 滑动展开 / 收起");
    ImGui::TextDisabled("高度按 dt 逼近目标值，BeginChild 自动裁掉溢出部分");
    {
        static bool slideOpen = true;
        static float slideH = 96.0f;
        if (ImGui::Button(slideOpen ? "收起" : "展开", ImVec2(120, 0))) slideOpen = !slideOpen;
        ImGui::SameLine();
        ImGui::TextDisabled("目标高度 %.0f", slideOpen ? 96.0f : 0.0f);
        float target = slideOpen ? 96.0f : 0.0f;
        float dt = ImGui::GetIO().DeltaTime;
        if (dt > 0.1f) dt = 0.1f;
        slideH += (target - slideH) * (1.0f - expf(-10.0f * dt));
        if (slideH < 0.5f && target <= 0.0f) slideH = 0.5f;   // 高度为 0 的 child 在某些版本里会崩
        if (slideH > 0.5f) {
            ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(0.14f, 0.17f, 0.22f, 1.0f));
            ImGui::BeginChild("##slidedemo", ImVec2(0, slideH), ImGuiChildFlags_Border);
            ImGui::TextUnformatted("这是被裁切的内容区域。");
            ImGui::TextUnformatted("高度收到 0 时，这几行会一起被推走。");
            ImGui::TextUnformatted("导出的代码里看不到这个动画，得自己补时间插值。");
            ImGui::EndChild();
            ImGui::PopStyleColor();
        }
    }

    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.52f, 0.62f, 0.78f, 1.0f), "3 · CollapsingHeader 过渡（ImGui 原生）");
    ImGui::TextDisabled("这个不用自己写，ImGui 内部就有展开动画");
    if (ImGui::CollapsingHeader("点我展开 / 收起", ImGuiTreeNodeFlags_DefaultOpen)) {
        ImGui::TextUnformatted("展开过程本身就是渐变过渡，");
        ImGui::TextUnformatted("导出的代码照样是 CollapsingHeader，动效自动带着。");
    }

    ImGui::Separator();
    ImGui::TextColored(ImVec4(0.45f, 0.78f, 0.62f, 1.0f), "怎么抄：");
    ImGui::TextDisabled("前两种是「编辑器演示」，导出的界面不会自己动。");
    if (ImGui::Button("复制示范代码", ImVec2(200, 0))) {
        const char* demo =
            "// 淡入淡出 / 滑动展开：ImGui 没有动画系统，靠时间插值自己算\n"
            "static float s_anim = 0.0f;                 // 0 = 收起，1 = 展开\n"
            "float target = g.open ? 1.0f : 0.0f;\n"
            "float dt = ImGui::GetIO().DeltaTime;\n"
            "s_anim += (target - s_anim) * (1.0f - expf(-10.0f * dt));\n"
            "\n"
            "// 方式一：整体透明度（适合提示条 / 弹层）\n"
            "ImGui::PushStyleVar(ImGuiStyleVar_Alpha, s_anim);\n"
            "ImGui::TextUnformatted(\"淡入淡出的内容\");\n"
            "ImGui::PopStyleVar();\n"
            "\n"
            "// 方式二：高度展开（适合折叠区域，Child 会裁掉溢出）\n"
            "float h = 120.0f * s_anim;\n"
            "if (h > 0.5f) {\n"
            "    ImGui::BeginChild(\"##panel\", ImVec2(0, h), ImGuiChildFlags_Border);\n"
            "    // 内容\n"
            "    ImGui::EndChild();\n"
            "}\n"
            "\n"
            "// 方式三：不用写，ImGui 的 CollapsingHeader 自带展开过渡\n";
        JavaInputCopy(demo);
        status_ = "示范代码已复制到剪贴板";
        statusTime_ = 2.0f;
    }
    ImGui::SameLine();
    ImGui::TextDisabled("贴到自己的绘制函数里就能动");
    ImGui::End();
}
