// editor.cpp —— 数据模型、项目读写、真实 ImGui 预览（独立上下文 + FBO）
#include "editor.h"

#include "../third_party/stb_image.h"

#include <functional>
#include <dirent.h>
#include <sys/stat.h>

#include "imgui_impl_opengl3.h"

#include <GLES3/gl3.h>

#include <android/log.h>
#define PLOG(...) __android_log_print(ANDROID_LOG_INFO, "ImGuiEditor", __VA_ARGS__)

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <sstream>
#include <sys/stat.h>
#include <sys/types.h>
#include <unistd.h>

// ============================ 节点类型表 ============================
const NodeTypeInfo kNodeTypes[NODE_TYPE_COUNT] = {
    /* WINDOW        */ {"窗口",     "Begin / End",            true,  false},
    /* TEXT          */ {"文本",     "TextUnformatted",         false, false},
    /* TEXT_COLORED  */ {"彩色文本", "TextColored",             false, false},
    /* BULLET        */ {"列表项",   "BulletText",              false, false},
    /* BUTTON        */ {"按钮",     "Button",                  false, false},
    /* CHECKBOX      */ {"复选框",   "Checkbox",                false, true },
    /* SLIDER        */ {"滑动条",   "SliderFloat",             false, true },
    /* INPUTTEXT     */ {"文本输入", "InputText",               false, true },
    /* COMBO         */ {"下拉框",   "Combo",                   false, true },
    /* COLOREDIT3    */ {"颜色选择", "ColorEdit3",              false, true },
    /* SEPARATOR     */ {"分隔线",   "Separator",               false, false},
    /* SPACING       */ {"间距",     "Spacing",                 false, false},
    /* SAME_LINE     */ {"同行",     "SameLine",                false, false},
    /* HEADER        */ {"折叠头",   "CollapsingHeader",        true,  false},
    /* INDENT        */ {"缩进块",   "Indent / Unindent",       true,  false},
    /* DRAGFLOAT     */ {"拖拽数值", "DragFloat",               false, true },
    /* INPUTINT      */ {"整数输入", "InputInt",                false, true },
    /* RADIO         */ {"单选组",   "RadioButton",             false, true },
    /* TABLE         */ {"表格",     "BeginTable / EndTable",   true,  false},
    /* TREE          */ {"树节点",   "TreeNode / TreePop",      true,  false},
    /* TABBAR        */ {"标签页",   "BeginTabBar / TabItem",   true,  false},
    /* PROGRESSBAR   */ {"进度条",   "ProgressBar",             false, true },
    /* TEXTWRAP      */ {"段落文本", "TextWrapped",             false, false},
    /* INPUTFLOAT    */ {"浮点输入", "InputFloat",              false, true },
    /* SLIDERINT     */ {"整数滑块", "SliderInt",               false, true },
    /* DRAGINT       */ {"整数拖拽", "DragInt",                 false, true },
    /* SELECTABLE    */ {"可选行",   "Selectable",              false, true },
    /* LISTBOX       */ {"列表框",   "BeginListBox",            false, true },
    /* PLOTLINES     */ {"折线图",   "PlotLines",               false, false},
    /* CHILD         */ {"子区域",   "BeginChild / EndChild",   true,  false},
    /* GROUP         */ {"分组",     "BeginGroup / EndGroup",   true,  false},
    /* TEXT_DISABLED */ {"灰字说明", "TextDisabled",            false, false},
    /* LABEL_TEXT    */ {"标签文本", "LabelText",               false, false},
    /* IMAGE         */ {"图片",     "Image",                   false, false},
    /* IMAGE_BUTTON  */ {"图片按钮", "ImageButton",             false, false},
    /* ARROW_BUTTON  */ {"箭头按钮", "ArrowButton",             false, false},
    /* INVISIBLE_BTN */ {"隐形按钮", "InvisibleButton",         false, false},
    /* COLOR_BUTTON  */ {"颜色块",   "ColorButton",             false, false},
    /* CHECKBOX_FLAGS*/ {"标志复选", "CheckboxFlags",           false, true },
    /* MENU_BAR      */ {"菜单栏",   "BeginMenuBar / EndMenuBar", true, false},
    /* MENU          */ {"菜单",     "BeginMenu / EndMenu",     true,  false},
    /* MENU_ITEM     */ {"菜单项",   "MenuItem",                false, true },
    /* INPUTTEXT_ML  */ {"多行输入", "InputTextMultiline",      false, true },
    /* INPUTTEXT_HINT*/ {"提示输入", "InputTextWithHint",       false, true },
    /* NUM2          */ {"二维数值", "Drag/Slider/InputFloat2", false, true },
    /* NUM3          */ {"三维数值", "Drag/Slider/InputFloat3", false, true },
    /* NUM4          */ {"四维数值", "Drag/Slider/InputFloat4", false, true },
    /* SLIDER_ANGLE  */ {"角度滑块", "SliderAngle",             false, true },
    /* CODE          */ {"代码行",   "任意 ImGui 调用",         false, false},
    /* DUMMY         */ {"占位块",   "Dummy",                   false, false},
    /* NEWLINE       */ {"换行",     "NewLine",                 false, false},
    /* ALIGN_TEXT    */ {"对齐文本", "AlignTextToFramePadding", false, false},
    /* COMPOSITE     */ {"组合控件",   "自定义函数 DrawXxx()",   true,  false},
};

// ============================ 树操作 ============================
Node* FindNode(std::vector<Node>& list, int id) {
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i].id == id) return &list[i];
        Node* hit = FindNode(list[i].children, id);
        if (hit) return hit;
    }
    return nullptr;
}

const Node* FindNode(const std::vector<Node>& list, int id) {
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i].id == id) return &list[i];
        const Node* hit = FindNode(list[i].children, id);
        if (hit) return hit;
    }
    return nullptr;
}

std::vector<Node>* FindSiblings(std::vector<Node>& roots, int id) {
    for (size_t i = 0; i < roots.size(); ++i) {
        if (roots[i].id == id) return &roots;
        std::vector<Node>* hit = FindSiblings(roots[i].children, id);
        if (hit) return hit;
    }
    return nullptr;
}

bool BuildPath(const std::vector<Node>& roots, int id, std::vector<const Node*>* out) {
    for (size_t i = 0; i < roots.size(); ++i) {
        out->push_back(&roots[i]);
        if (roots[i].id == id) return true;
        if (BuildPath(roots[i].children, id, out)) return true;
        out->pop_back();
    }
    return false;
}

static std::vector<Node>* FindSiblingList(std::vector<Node>& list, int id) {
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i].id == id) return &list;
        std::vector<Node>* r = FindSiblingList(list[i].children, id);
        if (r) return r;
    }
    return nullptr;
}

bool MoveNodeWithinSiblings(std::vector<Node>& roots, int id, int dir) {
    std::vector<Node>* list = FindSiblingList(roots, id);
    if (!list) return false;
    for (size_t i = 0; i < list->size(); ++i) {
        if ((*list)[i].id != id) continue;
        int j = (int)i + dir;
        if (j < 0 || j >= (int)list->size()) return false;
        std::swap((*list)[i], (*list)[j]);
        return true;
    }
    return false;
}

void RemoveNode(std::vector<Node>& roots, int id) {
    for (size_t i = 0; i < roots.size(); ++i) {
        if (roots[i].id == id) {
            roots.erase(roots.begin() + i);
            return;
        }
    }
    for (size_t i = 0; i < roots.size(); ++i) {
        RemoveNode(roots[i].children, id);
    }
}

Node CloneNodeWithNewIds(const Node& src, int* nextId) {
    Node copy = src;
    copy.id = (*nextId)++;
    for (size_t i = 0; i < copy.children.size(); ++i) {
        copy.children[i] = CloneNodeWithNewIds(src.children[i], nextId);
    }
    return copy;
}

void CollectStatefulNodes(std::vector<Node*>& out, std::vector<Node>& roots) {
    for (size_t i = 0; i < roots.size(); ++i) {
        if (kNodeTypes[roots[i].type].stateful) out.push_back(&roots[i]);
        CollectStatefulNodes(out, roots[i].children);
    }
}

// ============================ 文本转义 ============================
static std::string EscapeField(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\t') out += "\\t";
        else out += c;
    }
    return out;
}

static std::string UnescapeField(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '\\' && i + 1 < s.size()) {
            char c = s[++i];
            if (c == 'n') out += '\n';
            else if (c == 't') out += '\t';
            else out += c;
        } else {
            out += s[i];
        }
    }
    return out;
}

static void EnsureDir(const std::string& path) {
    std::string cur;
    for (size_t i = 0; i < path.size(); ++i) {
        cur += path[i];
        if (path[i] == '/' && cur.size() > 1) {
            mkdir(cur.c_str(), 0770);
        }
    }
    mkdir(path.c_str(), 0770);
}

// ============================ 项目读写 ============================
static void WriteNode(std::ofstream& f, const Node& n) {
    f << "n " << n.id << " " << n.type << "\n";
    f << "l " << EscapeField(n.label) << "\n";
    f << "v " << EscapeField(n.varName) << "\n";
    f << "b " << (n.boolValue ? 1 : 0) << "\n";
    f << "f " << n.sliderMin << " " << n.sliderMax << " " << n.sliderValue << "\n";
    f << "c " << n.comboIndex << "\n";
    f << "m " << EscapeField(n.comboItems) << "\n";
    f << "t " << EscapeField(std::string(n.textBuf)) << "\n";
    f << "s " << n.width << " " << n.height << "\n";
    f << "p " << n.posX << " " << n.posY << "\n";
    f << "g " << (unsigned int)n.color << "\n";
    f << "w " << (n.noTitleBar ? 1 : 0) << " " << (n.noResize ? 1 : 0) << " "
      << (n.noCollapse ? 1 : 0) << "\n";
    f << "x " << n.step << " " << n.intValue << " " << n.cols << "\n";
    f << "h " << (n.closable ? 1 : 0) << " " << (n.noMove ? 1 : 0) << " "
      << (n.noScrollbar ? 1 : 0) << " " << (n.autoResize ? 1 : 0) << " "
      << (n.disabled ? 1 : 0) << "\n";
    f << "a " << n.alpha << " " << n.aux << "\n";
    f << "L " << n.layout << "\n";
    f << "A " << n.actType << " " << EscapeField(n.actArg) << "\n";
    f << "Y " << n.styleFlags << " " << (unsigned int)n.styleTextColor << " "
      << n.styleFontSize << " " << n.stylePadX << " " << n.stylePadY << " "
      << n.styleRounding << "\n";
    f << "N " << n.anchor << "\n";
    f << "V " << n.vec[0] << " " << n.vec[1] << " " << n.vec[2] << " " << n.vec[3] << "\n";
    f << "u " << EscapeField(n.tip) << "\n";
    f << "e " << EscapeField(n.extra) << "\n";
    if (!n.bindVarName.empty()) f << "B " << EscapeField(n.bindVarName) << "\n";
    f << "k " << n.children.size() << "\n";
    for (size_t i = 0; i < n.children.size(); ++i) {
        WriteNode(f, n.children[i]);
    }
}

static Node ReadNode(std::istream& in) {
    Node n;
    std::string tag;
    in >> tag;  // "n"
    in >> n.id >> n.type;
    if (n.type < 0 || n.type >= NODE_TYPE_COUNT) n.type = NODE_TEXT;   // 文件被改坏也不越界
    std::string line;
    std::getline(in, line);  // 吃掉行尾

    while (std::getline(in, line)) {
        if (line.empty()) continue;
        std::istringstream ls(line);
        std::string key;
        ls >> key;

        if (key == "l") {
            std::string v;
            std::getline(ls, v);
            if (!v.empty() && v[0] == ' ') v = v.substr(1);
            n.label = UnescapeField(v);
        } else if (key == "v") {
            std::string v;
            std::getline(ls, v);
            if (!v.empty() && v[0] == ' ') v = v.substr(1);
            n.varName = UnescapeField(v);
        } else if (key == "b") {
            int v = 0;
            ls >> v;
            n.boolValue = (v != 0);
        } else if (key == "f") {
            ls >> n.sliderMin >> n.sliderMax >> n.sliderValue;
        } else if (key == "c") {
            ls >> n.comboIndex;
        } else if (key == "m") {
            std::string v;
            std::getline(ls, v);
            if (!v.empty() && v[0] == ' ') v = v.substr(1);
            n.comboItems = UnescapeField(v);
        } else if (key == "t") {
            std::string v;
            std::getline(ls, v);
            if (!v.empty() && v[0] == ' ') v = v.substr(1);
            std::string t = UnescapeField(v);
            strncpy(n.textBuf, t.c_str(), sizeof(n.textBuf) - 1);
            n.textBuf[sizeof(n.textBuf) - 1] = '\0';
        } else if (key == "s") {
            ls >> n.width >> n.height;
        } else if (key == "p") {
            ls >> n.posX >> n.posY;
        } else if (key == "g") {
            unsigned int v = 0;
            ls >> v;
            n.color = (ImU32)v;
        } else if (key == "w") {
            int a = 0, b = 0, c = 0;
            ls >> a >> b >> c;
            n.noTitleBar = (a != 0);
            n.noResize = (b != 0);
            n.noCollapse = (c != 0);
        } else if (key == "x") {
            ls >> n.step >> n.intValue >> n.cols;
        } else if (key == "h") {
            int a = 0, b = 0, c = 0, d = 0, e = 0;
            ls >> a >> b >> c >> d >> e;
            n.closable = (a != 0);
            n.noMove = (b != 0);
            n.noScrollbar = (c != 0);
            n.autoResize = (d != 0);
            n.disabled = (e != 0);
        } else if (key == "L") {
            ls >> n.layout;
            if (n.layout < 0 || n.layout > 2) n.layout = 0;
        } else if (key == "a") {
            ls >> n.alpha >> n.aux;
            if (n.alpha < 0.0f) n.alpha = 0.0f;
            if (n.alpha > 1.0f) n.alpha = 1.0f;
        } else if (key == "V") {
            ls >> n.vec[0] >> n.vec[1] >> n.vec[2] >> n.vec[3];
        } else if (key == "u") {
            std::string v;
            std::getline(ls, v);
            if (!v.empty() && v[0] == ' ') v = v.substr(1);
            n.tip = UnescapeField(v);
        } else if (key == "e") {
            std::string v;
            std::getline(ls, v);
            if (!v.empty() && v[0] == ' ') v = v.substr(1);
            n.extra = UnescapeField(v);
        } else if (key == "B") {
            std::string v;
            std::getline(ls, v);
            if (!v.empty() && v[0] == ' ') v = v.substr(1);
            n.bindVarName = UnescapeField(v);
        } else if (key == "A") {
            ls >> n.actType;
            std::string v;
            std::getline(ls, v);
            if (!v.empty() && v[0] == ' ') v = v.substr(1);
            n.actArg = UnescapeField(v);
            if (n.actType < 0 || n.actType > 5) n.actType = 0;
        } else if (key == "Y") {
            unsigned int col = 0;
            ls >> n.styleFlags >> col >> n.styleFontSize >> n.stylePadX >> n.stylePadY >>
                n.styleRounding;
            n.styleTextColor = (ImU32)col;
        } else if (key == "N") {
            ls >> n.anchor;
            if (n.anchor < 0 || n.anchor > 9) n.anchor = 0;
        } else if (key == "k") {
            int count = 0;
            ls >> count;
            for (int i = 0; i < count; ++i) {
                n.children.push_back(ReadNode(in));
            }
            break;  // 子节点读完即本节点结束
        }
    }
    return n;
}

// ============================ 生命周期 ============================
Editor::Editor() {}

Editor::~Editor() {}

void Editor::InitGL(int fontPx, float uiScale) {
    fontPx_ = (float)fontPx;
    uiScale_ = uiScale;

    ImGuiContext* mainCtx = ImGui::GetCurrentContext();

    previewCtx_ = ImGui::CreateContext();
    ImGui::SetCurrentContext(previewCtx_);
    {
        ImGuiIO& io = ImGui::GetIO();
        io.IniFilename = nullptr;
        io.LogFilename = nullptr;
        ImGui::StyleColorsDark();          // 先铺一层默认，再套样式编辑器里的值
        ImGui::GetStyle().ScaleAllSizes(uiScale_);
        ApplyPreviewStyle();
        LoadEditorFont(io, (int)(13.0f * uiScale_));
        ImGui_ImplOpenGL3_Init("#version 300 es");
    }
    ImGui::SetCurrentContext(mainCtx);
}

void Editor::ShutdownGL() {
    ReleaseAssetTextures();
    if (previewCtx_) {
        ImGuiContext* mainCtx = ImGui::GetCurrentContext();
        ImGui::SetCurrentContext(previewCtx_);
        ImGui_ImplOpenGL3_Shutdown();
        ImGui::DestroyContext(previewCtx_);
        previewCtx_ = nullptr;
        ImGui::SetCurrentContext(mainCtx);
    }
    if (previewTex_) {
        glDeleteTextures(1, &previewTex_);
        previewTex_ = 0;
    }
    if (previewFbo_) {
        glDeleteFramebuffers(1, &previewFbo_);
        previewFbo_ = 0;
    }
    previewW_ = previewH_ = 0;
}

void Editor::SetPreviewSize(int w, int h) {
    wantPreviewW_ = w;
    wantPreviewH_ = h;
    previewDirty_ = true;
}

void Editor::EnsurePreviewTarget(int w, int h) {
    if (w <= 0 || h <= 0) return;
    if (previewFbo_ && previewW_ == w && previewH_ == h) return;

    if (previewTex_) {
        glDeleteTextures(1, &previewTex_);
        previewTex_ = 0;
    }
    if (previewFbo_) {
        glDeleteFramebuffers(1, &previewFbo_);
        previewFbo_ = 0;
    }

    glGenTextures(1, &previewTex_);
    glBindTexture(GL_TEXTURE_2D, previewTex_);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glBindTexture(GL_TEXTURE_2D, 0);

    glGenFramebuffers(1, &previewFbo_);
    glBindFramebuffer(GL_FRAMEBUFFER, previewFbo_);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, previewTex_, 0);

    GLenum status = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (status != GL_FRAMEBUFFER_COMPLETE) {
        PLOG("预览 FBO 不完整：0x%04x（%dx%d）", status, w, h);
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
        glDeleteFramebuffers(1, &previewFbo_);
        previewFbo_ = 0;
        return;
    }
    glBindFramebuffer(GL_FRAMEBUFFER, 0);

    previewW_ = w;
    previewH_ = h;
}

// ============================ 预览渲染（真实 ImGui）============================
void Editor::RenderPreviewPass(float dt) {
    // 脏标记 + 降频：编辑态静态画面 4fps 心跳就够（顺带刷新悬停），
    // 有改动立即重画；试玩态限到 30fps，手指在控件上时才需要连续帧
    {
        double nowMs = ImGui::GetTime() * 1000.0;
        double interval = playMode_ ? 33.0 : 250.0;
        if (!previewDirty_ && (nowMs - previewLastMs_) < interval) return;
        previewDirty_ = false;
        previewLastMs_ = nowMs;
    }

    EnsurePreviewTarget(wantPreviewW_ > 0 ? wantPreviewW_ : 640,
                        wantPreviewH_ > 0 ? wantPreviewH_ : 400);
    if (!previewCtx_ || !previewFbo_) return;

    ImGuiContext* mainCtx = ImGui::GetCurrentContext();

    ImGui::SetCurrentContext(previewCtx_);
    {
        ImGuiIO& io = ImGui::GetIO();
        io.DisplaySize = ImVec2((float)previewW_, (float)previewH_);
        io.DeltaTime = (dt > 0.0f && dt < 0.5f) ? dt : (1.0f / 60.0f);

        io.AddMouseSourceEvent(ImGuiMouseSource_TouchScreen);
        io.AddMousePosEvent(previewMouse_.x, previewMouse_.y);
        io.AddMouseButtonEvent(0, playMode_ && previewMouseDown_);

        pickRects_.clear();

        ImGui_ImplOpenGL3_NewFrame();
        ImGui::NewFrame();

        ImGui::GetBackgroundDrawList()->AddRectFilled(ImVec2(0, 0), io.DisplaySize,
                                                     IM_COL32(18, 19, 22, 255));

        // 顶层没有窗口时先包一层：ImGui 的控件必须画在窗口里，否则会踩空
        bool anyWindow = false;
        for (size_t i = 0; i < roots_.size(); ++i)
            if (roots_[i].type == NODE_WINDOW) anyWindow = true;
        if (!anyWindow) {
            ImGui::SetNextWindowPos(ImVec2(0, 0));
            ImGui::SetNextWindowSize(io.DisplaySize);
            ImGui::Begin("##previewpad", nullptr,
                         ImGuiWindowFlags_NoTitleBar | ImGuiWindowFlags_NoResize |
                         ImGuiWindowFlags_NoMove | ImGuiWindowFlags_NoScrollbar |
                         ImGuiWindowFlags_NoScrollWithMouse | ImGuiWindowFlags_NoSavedSettings |
                         ImGuiWindowFlags_NoBringToFrontOnFocus);
            RenderNodesIntoPreview(roots_);
            ImGui::End();
        } else {
            RenderNodesIntoPreview(roots_);
        }

        // 检查器叠加：每个控件画一圈淡框 + 名字和尺寸，肉眼对齐用
        if (showInspector_) {
            ImDrawList* fg = ImGui::GetForegroundDrawList();
            for (size_t i = 0; i < pickRects_.size(); ++i) {
                const PickRect& r = pickRects_[i];
                fg->AddRect(r.min, r.max, IM_COL32(90, 200, 160, 110), 2.0f, 0, 1.0f);
                char cap[96];
                const Node* nn = FindNode(roots_, r.id);
                std::snprintf(cap, sizeof(cap), "%s %.0fx%.0f",
                              nn ? kNodeTypes[nn->type].name : "?",
                              r.max.x - r.min.x, r.max.y - r.min.y);
                fg->AddText(ImVec2(r.min.x + 2.0f, r.min.y - ImGui::GetTextLineHeight() - 1.0f),
                            IM_COL32(120, 220, 180, 220), cap);
            }
        }

        // 选中框：多选时每个选中的都画，最后一个（主选）画粗一点
        if (!selIds_.empty()) {
            for (size_t k = 0; k < selIds_.size(); ++k) {
                int sid = selIds_[k];
                bool primary = (sid == selectedId_);
                for (size_t i = 0; i < pickRects_.size(); ++i) {
                    if (pickRects_[i].id != sid) continue;
                    ImGui::GetForegroundDrawList()->AddRect(
                        ImVec2(pickRects_[i].min.x - 2, pickRects_[i].min.y - 2),
                        ImVec2(pickRects_[i].max.x + 2, pickRects_[i].max.y + 2),
                        primary ? IM_COL32(255, 197, 61, 255) : IM_COL32(120, 200, 255, 220),
                        3.0f, 0, primary ? 1.8f : 1.2f);
                    break;
                }
            }
        } else if (selectedId_ >= 0) {
            for (size_t i = 0; i < pickRects_.size(); ++i) {
                if (pickRects_[i].id != selectedId_) continue;
                ImGui::GetForegroundDrawList()->AddRect(
                    ImVec2(pickRects_[i].min.x - 2, pickRects_[i].min.y - 2),
                    ImVec2(pickRects_[i].max.x + 2, pickRects_[i].max.y + 2),
                    IM_COL32(255, 197, 61, 255), 3.0f, 0, 1.8f);
                break;
            }
        }

        ImGui::Render();

        static bool s_prevLogged = false;
        if (!s_prevLogged) {
            s_prevLogged = true;
            ImDrawData* pd = ImGui::GetDrawData();
            PLOG("预览首帧: %dx%d CmdLists=%d Vtx=%d TexID=%llu",
                 previewW_, previewH_, pd ? pd->CmdListsCount : -1, pd ? pd->TotalVtxCount : -1,
                 (unsigned long long)(intptr_t)io.Fonts->TexID);
        }

        glBindFramebuffer(GL_FRAMEBUFFER, previewFbo_);
        glViewport(0, 0, previewW_, previewH_);
        glClearColor(0.07f, 0.07f, 0.08f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());
        glBindFramebuffer(GL_FRAMEBUFFER, 0);
    }
    ImGui::SetCurrentContext(mainCtx);

    // 兜底恢复：预览 pass 用的是同一套 GL 状态机，显式复位一遍，
    // 免得后面主界面渲染踩到 FBO 的 viewport / 绑定纹理
    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void Editor::RenderNodesIntoPreview(std::vector<Node>& list) {
    const std::vector<Node>* prev = renderParent_;
    renderParent_ = &list;
    for (size_t i = 0; i < list.size(); ++i) {
        RenderOneNode(list[i]);
    }
    renderParent_ = prev;
}

// 下拉/单选共用的逗号拆分
static std::vector<std::string> SplitComboLocal(const std::string& items) {
    std::vector<std::string> parsed;
    std::string cur;
    for (size_t i = 0; i < items.size(); ++i) {
        if (items[i] == ',') {
            if (!cur.empty()) parsed.push_back(cur);
            cur.clear();
        } else {
            cur += items[i];
        }
    }
    if (!cur.empty()) parsed.push_back(cur);
    if (parsed.empty()) {
        parsed.push_back("选项1");
        parsed.push_back("选项2");
    }
    return parsed;
}

// 编辑模式下给「看不见的控件」画一个淡框，不然完全没法点选
static void EditHintBox(ImVec2 a, ImVec2 b, const char* caption) {
    ImDrawList* dl = ImGui::GetWindowDrawList();
    dl->AddRect(a, b, IM_COL32(120, 140, 170, 160));
    if (caption && caption[0])
        dl->AddText(ImVec2(a.x + 4.0f, a.y + 2.0f), IM_COL32(140, 162, 196, 220), caption);
}

void Editor::RenderChildList(const Node& n) {
    int cols = n.cols > 0 ? n.cols : 2;
    const std::vector<Node>* prev = renderParent_;
    renderParent_ = &n.children;
    for (size_t i = 0; i < n.children.size(); ++i) {
        Node& child = const_cast<Node&>(n.children[i]);
        if (child.anchor >= 1 && child.anchor <= 9) {
            // 锚点：按父容器内容区把自己贴到某个角/边/中心，posX/posY 变成「离锚点的偏移」
            ImVec2 wp = ImGui::GetWindowPos();
            ImVec2 rmin = ImGui::GetWindowContentRegionMin();
            ImVec2 rmax = ImGui::GetWindowContentRegionMax();
            float x0 = wp.x + rmin.x, y0 = wp.y + rmin.y;
            float rw = (wp.x + rmax.x) - x0, rh = (wp.y + rmax.y) - y0;
            if (rw < 1.0f) rw = 1.0f;
            if (rh < 1.0f) rh = 1.0f;
            int ax = (child.anchor - 1) % 3;   // 0 左 1 中 2 右
            int ay = (child.anchor - 1) / 3;   // 0 上 1 中 2 下
            float x = x0 + child.posX;
            float y = y0 + child.posY;
            if (ax == 1) x = x0 + (rw - child.width) * 0.5f + child.posX;
            if (ax == 2) x = x0 + rw - child.width - child.posX;
            if (ay == 1) y = y0 + (rh - child.height) * 0.5f + child.posY;
            if (ay == 2) y = y0 + rh - child.height - child.posY;
            ImGui::SetCursorScreenPos(ImVec2(x, y));
        } else if (n.layout == 1 && i > 0) {
            ImGui::SameLine();
        } else if (n.layout == 2 && i > 0 && (int)i % cols != 0) {
            ImGui::SameLine();
        }
        RenderOneNode(child);
    }
    renderParent_ = prev;
}

void Editor::RenderOneNode(Node& n) {
    ImGui::PushID(n.id);
    if (n.disabled) ImGui::BeginDisabled();

    // 每控件样式覆盖：文字色 / 内边距 / 圆角（样式栈成对弹出，绝不泄漏）
    int popCol = 0, popVar = 0;
    if (n.styleFlags & 1) { ImGui::PushStyleColor(ImGuiCol_Text, n.styleTextColor); ++popCol; }
    if (n.styleFlags & 4) {
        ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(n.stylePadX, n.stylePadY));
        ++popVar;
    }
    if (n.styleFlags & 8) {
        ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, n.styleRounding);
        ++popVar;
    }

    std::string labelId = n.label + "###" + std::to_string(n.id);
    std::string lbl = n.label;

    switch (n.type) {
        case NODE_WINDOW: {
            ImGuiWindowFlags flags = 0;
            if (n.noTitleBar) flags |= ImGuiWindowFlags_NoTitleBar;
            if (n.noResize) flags |= ImGuiWindowFlags_NoResize;
            if (n.noCollapse) flags |= ImGuiWindowFlags_NoCollapse;
            if (n.noMove) flags |= ImGuiWindowFlags_NoMove;
            if (n.noScrollbar) flags |= ImGuiWindowFlags_NoScrollbar;
            if (n.autoResize) flags |= ImGuiWindowFlags_AlwaysAutoResize;
            // 第一个子控件是菜单栏 → 窗口得开 MenuBar，否则菜单栏画不出来
            if (!n.children.empty() && n.children[0].type == NODE_MENU_BAR)
                flags |= ImGuiWindowFlags_MenuBar;

            if (!n.autoResize) {
                if (n.applySizeOnce) {
                    ImGui::SetNextWindowSize(ImVec2(n.width, n.height), ImGuiCond_Always);
                    n.applySizeOnce = false;
                } else {
                    ImGui::SetNextWindowSize(ImVec2(n.width, n.height), ImGuiCond_FirstUseEver);
                }
            }
            bool forcePos = (snapApplyId_ == n.id);
            ImGui::SetNextWindowPos(ImVec2(n.posX, n.posY),
                                    forcePos ? ImGuiCond_Always : ImGuiCond_FirstUseEver);
            if (forcePos) snapApplyId_ = -1;
            if (n.alpha < 1.0f) ImGui::SetNextWindowBgAlpha(n.alpha);

            bool openState = n.boolValue;
            if (n.closable) ImGui::Begin(labelId.c_str(), &openState, flags);
            else            ImGui::Begin(labelId.c_str(), nullptr, flags);

            // 预览里点了关闭：先提示一下，然后把窗口恢复出来（否则节点就选不中了）
            if (n.closable && !openState) {
                n.boolValue = true;
                status_ = "窗口被点了关闭 · 预览里已自动恢复";
                statusTime_ = 2.0f;
            }

            // 双向同步：真实拖动/缩放后的尺寸与位置回写到节点
            ImVec2 wpos = ImGui::GetWindowPos();
            ImVec2 wsz = ImGui::GetWindowSize();
            n.posX = wpos.x;
            n.posY = wpos.y;
            n.width = wsz.x;
            n.height = wsz.y;

            // 智能参考线：拖动时吸到兄弟窗口的边和中线（阈值 7 逻辑像素）
            if (!playMode_ && renderParent_ && ImGui::IsMouseDown(ImGuiMouseButton_Left) &&
                ImGui::IsWindowFocused()) {
                float cx[3] = {n.posX, n.posX + n.width * 0.5f, n.posX + n.width};
                float cy[3] = {n.posY, n.posY + n.height * 0.5f, n.posY + n.height};
                float bestDX = 1.0e9f, bestDY = 1.0e9f, guideX = -1.0f, guideY = -1.0f;
                for (size_t si2 = 0; si2 < renderParent_->size(); ++si2) {
                    const Node& sib = (*renderParent_)[si2];
                    if (sib.id == n.id) continue;
                    float sx[3] = {sib.posX, sib.posX + sib.width * 0.5f, sib.posX + sib.width};
                    float sy[3] = {sib.posY, sib.posY + sib.height * 0.5f, sib.posY + sib.height};
                    for (int a = 0; a < 3; ++a) {
                        for (int b = 0; b < 3; ++b) {
                            float dx = sx[a] - cx[b];
                            if (fabsf(dx) < 7.0f && fabsf(dx) < fabsf(bestDX)) {
                                bestDX = dx;
                                guideX = sx[a];
                            }
                            float dy = sy[a] - cy[b];
                            if (fabsf(dy) < 7.0f && fabsf(dy) < fabsf(bestDY)) {
                                bestDY = dy;
                                guideY = sy[a];
                            }
                        }
                    }
                }
                if (guideX >= 0.0f) n.posX += bestDX;
                if (guideY >= 0.0f) n.posY += bestDY;
                ImDrawList* gdl = ImGui::GetBackgroundDrawList();
                if (guideX >= 0.0f)
                    gdl->AddLine(ImVec2(guideX, 0.0f), ImVec2(guideX, 4000.0f),
                                 IM_COL32(255, 90, 160, 180), 1.0f);
                if (guideY >= 0.0f)
                    gdl->AddLine(ImVec2(0.0f, guideY), ImVec2(4000.0f, guideY),
                                 IM_COL32(255, 90, 160, 180), 1.0f);
                if (guideX >= 0.0f || guideY >= 0.0f) snapApplyId_ = n.id;
            }

            // 网格对齐：手指一松开就把窗口吸到格子上，然后强推一次位置
            if (gridSnap_ && ImGui::IsMouseReleased(ImGuiMouseButton_Left)) {
                float sx = SnapValue(n.posX), sy = SnapValue(n.posY);
                if (sx != n.posX || sy != n.posY) {
                    n.posX = sx;
                    n.posY = sy;
                    snapApplyId_ = n.id;
                }
            }

            pickRects_.push_back(PickRect{n.id, wpos, ImVec2(wpos.x + wsz.x, wpos.y + wsz.y)});

            RenderChildList(n);
            ImGui::End();
            break;
        }

        case NODE_TEXT:
            ImGui::TextUnformatted(lbl.c_str());
            break;

        case NODE_TEXT_COLORED: {
            ImVec4 col = ImGui::ColorConvertU32ToFloat4(n.color);
            ImGui::TextColored(col, "%s", lbl.c_str());
            break;
        }

        case NODE_BULLET:
            ImGui::BulletText("%s", lbl.c_str());
            break;

        case NODE_BUTTON: {
            if (ImGui::Button(labelId.c_str(), ImVec2(n.width, n.height))) {
                status_ = "按钮被点击：" + lbl;
                statusTime_ = 2.0f;
                RunNodeAction(n);
            }
            break;
        }

        case NODE_CHECKBOX:
            if (ImGui::Checkbox(labelId.c_str(), &n.boolValue)) RunNodeAction(n);
            break;

        case NODE_SLIDER:
            ImGui::SliderFloat(labelId.c_str(), &n.sliderValue, n.sliderMin, n.sliderMax);
            break;

        case NODE_INPUTTEXT:
            if (n.width > 60.0f) ImGui::SetNextItemWidth(n.width);
            ImGui::InputText(labelId.c_str(), n.textBuf, sizeof(n.textBuf));
            break;

        case NODE_COMBO: {
            // 与导出代码里的 ImGui::Combo + kItems 数组等价
            std::string items = n.comboItems;
            std::vector<std::string> parsed;
            {
                std::string cur;
                for (size_t i = 0; i < items.size(); ++i) {
                    if (items[i] == ',') {
                        if (!cur.empty()) parsed.push_back(cur);
                        cur.clear();
                    } else {
                        cur += items[i];
                    }
                }
                if (!cur.empty()) parsed.push_back(cur);
            }
            if (parsed.empty()) {
                parsed.push_back("选项1");
                parsed.push_back("选项2");
            }
            int idx = n.comboIndex;
            if (idx < 0) idx = 0;
            if (idx >= (int)parsed.size()) idx = (int)parsed.size() - 1;
            if (ImGui::BeginCombo(labelId.c_str(), parsed[idx].c_str())) {
                for (size_t i = 0; i < parsed.size(); ++i) {
                    bool sel = ((int)i == idx);
                    if (ImGui::Selectable(parsed[i].c_str(), sel)) {
                        n.comboIndex = (int)i;
                        TouchProject();
                    }
                    if (sel) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndCombo();
            }
            break;
        }

        case NODE_COLOREDIT3: {
            // aux: 0=ColorEdit3 1=ColorEdit4 2=ColorPicker3 3=ColorPicker4
            ImVec4 c4 = ImGui::ColorConvertU32ToFloat4(n.color);
            float rgba[4] = {c4.x, c4.y, c4.z, c4.w};
            bool changed = false;
            int mode = n.aux;
            if (mode == 1)      changed = ImGui::ColorEdit4(labelId.c_str(), rgba);
            else if (mode == 2) changed = ImGui::ColorPicker3(labelId.c_str(), rgba);
            else if (mode == 3) changed = ImGui::ColorPicker4(labelId.c_str(), rgba);
            else                changed = ImGui::ColorEdit3(labelId.c_str(), rgba);
            if (changed) {
                n.color = IM_COL32((int)(rgba[0] * 255.0f + 0.5f),
                                   (int)(rgba[1] * 255.0f + 0.5f),
                                   (int)(rgba[2] * 255.0f + 0.5f),
                                   (int)(rgba[3] * 255.0f + 0.5f));
                TouchProject();
            }
            break;
        }

        case NODE_SEPARATOR:
            ImGui::Separator();
            break;

        case NODE_SPACING:
            ImGui::Spacing();
            break;

        case NODE_SAME_LINE:
            ImGui::SameLine();
            break;

        case NODE_HEADER: {
            if (ImGui::CollapsingHeader(labelId.c_str())) {
                RenderChildList(n);
            }
            break;
        }

        case NODE_INDENT: {
            ImGui::Indent();
            RenderChildList(n);
            ImGui::Unindent();
            break;
        }

        case NODE_DRAGFLOAT: {
            float sp = n.step > 0.0f ? n.step : 1.0f;
            ImGui::DragFloat(labelId.c_str(), &n.sliderValue, sp, n.sliderMin, n.sliderMax, "%.2f");
            break;
        }

        case NODE_INPUTINT: {
            int sp = (int)(n.step > 0.0f ? n.step : 1.0f);
            ImGui::InputInt(labelId.c_str(), &n.intValue, sp, sp * 10);
            break;
        }

        case NODE_RADIO: {
            std::vector<std::string> items = SplitComboLocal(n.comboItems);
            int cur = n.comboIndex;
            if (cur < 0 || cur >= (int)items.size()) cur = 0;
            for (size_t i = 0; i < items.size(); ++i) {
                if (i > 0) ImGui::SameLine();
                ImGui::PushID((int)i);
                if (ImGui::RadioButton(items[i].c_str(), cur == (int)i)) {
                    n.comboIndex = (int)i;
                    TouchProject();
                }
                ImGui::PopID();
            }
            break;
        }

        case NODE_TABLE: {
            int cols = n.cols < 1 ? 1 : (n.cols > 16 ? 16 : n.cols);
            ImVec2 tstart = ImGui::GetCursorScreenPos();
            std::string tid = "##tbl" + std::to_string(n.id);
            if (ImGui::BeginTable(tid.c_str(), cols)) {
                for (size_t i = 0; i < n.children.size(); ++i) {
                    ImGui::TableNextColumn();
                    RenderOneNode(n.children[i]);
                }
                ImGui::EndTable();
            }
            ImVec2 tend = ImGui::GetCursorScreenPos();
            if (tend.y > tstart.y) {
                pickRects_.push_back(PickRect{n.id, tstart, ImVec2(tend.x, tend.y)});
            }
            break;
        }

        case NODE_TREE: {
            ImVec2 tstart = ImGui::GetCursorScreenPos();
            ImGuiTreeNodeFlags f = ImGuiTreeNodeFlags_SpanAvailWidth;
            if (!n.collapsed) f |= ImGuiTreeNodeFlags_DefaultOpen;
            bool open = ImGui::TreeNodeEx(labelId.c_str(), f);
            n.collapsed = !open;
            if (open) {
                RenderChildList(n);
                ImGui::TreePop();
            }
            ImVec2 tend = ImGui::GetCursorScreenPos();
            if (tend.y > tstart.y) {
                pickRects_.push_back(PickRect{n.id, tstart, ImVec2(tend.x, tend.y)});
            }
            break;
        }

        case NODE_TABBAR: {
            ImVec2 tstart = ImGui::GetCursorScreenPos();
            std::string tid = "##tabs" + std::to_string(n.id);
            if (ImGui::BeginTabBar(tid.c_str())) {
                for (size_t i = 0; i < n.children.size(); ++i) {
                    Node& child = n.children[i];
                    std::string tabName = child.label + "###tab" + std::to_string(child.id);
                    if (ImGui::BeginTabItem(tabName.c_str())) {
                        // 标签页头本身也记一个命中区：不然空标签页选不中，就没法往里加东西
                        ImVec2 tabMin = ImGui::GetItemRectMin();
                        ImVec2 tabMax = ImGui::GetItemRectMax();
                        if (tabMax.x > tabMin.x) pickRects_.push_back(PickRect{child.id, tabMin, tabMax});
                        if (kNodeTypes[child.type].container) {
                            for (size_t k = 0; k < child.children.size(); ++k) {
                                RenderOneNode(child.children[k]);
                            }
                        } else {
                            RenderOneNode(child);
                        }
                        ImGui::EndTabItem();
                    }
                }
                ImGui::EndTabBar();
            }
            ImVec2 tend = ImGui::GetCursorScreenPos();
            if (tend.y > tstart.y) {
                pickRects_.push_back(PickRect{n.id, tstart, ImVec2(tend.x, tend.y)});
            }
            break;
        }

        case NODE_PROGRESSBAR: {
            float v = n.sliderValue;
            if (v < 0.0f) v = 0.0f;
            if (v > 1.0f) v = 1.0f;
            char pct[32];
            snprintf(pct, sizeof(pct), "%.0f%%", v * 100.0f);
            ImGui::ProgressBar(v, ImVec2(n.width > 40.0f ? n.width : 0.0f, 0.0f), pct);
            break;
        }

        case NODE_TEXTWRAP:
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(lbl.c_str());
            ImGui::PopTextWrapPos();
            break;

        case NODE_INPUTFLOAT: {
            float sp = n.step > 0.0f ? n.step : 0.1f;
            ImGui::InputFloat(labelId.c_str(), &n.sliderValue, sp, sp * 10.0f, "%.2f");
            break;
        }

        case NODE_SLIDERINT: {
            int lo = (int)n.sliderMin, hi = (int)n.sliderMax;
            if (hi <= lo) hi = lo + 100;
            ImGui::SliderInt(labelId.c_str(), &n.intValue, lo, hi);
            break;
        }

        case NODE_DRAGINT: {
            float sp = n.step > 0.0f ? n.step : 1.0f;
            int lo = (int)n.sliderMin, hi = (int)n.sliderMax;
            if (hi <= lo) hi = lo + 100;
            ImGui::DragInt(labelId.c_str(), &n.intValue, sp, lo, hi);
            break;
        }

        case NODE_SELECTABLE: {
            if (ImGui::Selectable(labelId.c_str(), &n.boolValue, ImGuiSelectableFlags_None,
                                  ImVec2(n.width > 40.0f ? n.width : 0.0f, 0.0f))) {
                status_ = "选中行：" + lbl;
                statusTime_ = 1.5f;
            }
            break;
        }

        case NODE_LISTBOX: {
            std::vector<std::string> items = SplitComboLocal(n.comboItems);
            if (items.empty()) {
                items.push_back("选项1");
                items.push_back("选项2");
            }
            int idx = n.comboIndex;
            if (idx < 0) idx = 0;
            if (idx >= (int)items.size()) idx = (int)items.size() - 1;
            ImVec2 sz(n.width > 60.0f ? n.width : 0.0f, n.height > 30.0f ? n.height : 0.0f);
            if (ImGui::BeginListBox(labelId.c_str(), sz)) {
                for (size_t i = 0; i < items.size(); ++i) {
                    bool sel = ((int)i == idx);
                    if (ImGui::Selectable(items[i].c_str(), sel)) {
                        n.comboIndex = (int)i;
                        TouchProject();
                    }
                    if (sel) ImGui::SetItemDefaultFocus();
                }
                ImGui::EndListBox();
            } else {
                ImGui::EndListBox();
            }
            break;
        }

        case NODE_PLOTLINES: {
            static float kPlot[64];
            static bool kPlotInit = false;
            if (!kPlotInit) {
                for (int i = 0; i < 64; ++i) kPlot[i] = 0.5f + 0.45f * sinf((float)i * 0.32f);
                kPlotInit = true;
            }
            int count = n.cols;
            if (count < 6) count = 6;
            if (count > 64) count = 64;
            ImVec2 sz(n.width > 60.0f ? n.width : 220.0f, n.height > 30.0f ? n.height : 60.0f);
            if (n.aux == 1)
                ImGui::PlotHistogram(labelId.c_str(), kPlot, count, 0, nullptr, 0.0f, 1.0f, sz);
            else
                ImGui::PlotLines(labelId.c_str(), kPlot, count, 0, nullptr, 0.0f, 1.0f, sz);
            break;
        }

        case NODE_CHILD: {
            ImVec2 cstart = ImGui::GetCursorScreenPos();
            std::string cid = "##child" + std::to_string(n.id);
            ImVec2 sz(n.width > 60.0f ? n.width : 260.0f, n.height > 40.0f ? n.height : 150.0f);
            bool dim = (n.alpha < 1.0f);
            if (dim) {
                ImVec4 bg = ImGui::GetStyleColorVec4(ImGuiCol_ChildBg);
                bg.w = n.alpha;
                ImGui::PushStyleColor(ImGuiCol_ChildBg, bg);
            }
            if (ImGui::BeginChild(cid.c_str(), sz, ImGuiChildFlags_Border)) {
                RenderChildList(n);
                ImGui::EndChild();
            } else {
                ImGui::EndChild();
            }
            if (dim) ImGui::PopStyleColor();
            ImVec2 cend = ImGui::GetCursorScreenPos();
            if (cend.y > cstart.y)
                pickRects_.push_back(PickRect{n.id, cstart, ImVec2(cend.x, cend.y)});
            break;
        }

        case NODE_COMPOSITE: {
            // 预览里组合控件就是它包住的那批控件，导出才会拆成函数
            ImGui::BeginGroup();
            RenderChildList(n);
            ImGui::EndGroup();
            ImVec2 cmin = ImGui::GetItemRectMin();
            ImVec2 cmax = ImGui::GetItemRectMax();
            if (cmax.x > cmin.x && cmax.y > cmin.y)
                pickRects_.push_back(PickRect{n.id, cmin, cmax});
            break;
        }

        case NODE_GROUP: {
            ImGui::BeginGroup();
            RenderChildList(n);
            ImGui::EndGroup();
            ImVec2 gmin = ImGui::GetItemRectMin();
            ImVec2 gmax = ImGui::GetItemRectMax();
            if (gmax.x > gmin.x && gmax.y > gmin.y)
                pickRects_.push_back(PickRect{n.id, gmin, gmax});
            break;
        }

        case NODE_TEXT_DISABLED:
            ImGui::TextDisabled("%s", lbl.c_str());
            break;

        case NODE_LABEL_TEXT: {
            std::string val = n.extra.empty() ? lbl : n.extra;
            ImGui::LabelText(n.label.empty() ? "标签" : n.label.c_str(), "%s", val.c_str());
            break;
        }

        case NODE_IMAGE:
        case NODE_IMAGE_BUTTON: {
            ImVec2 sz(n.width > 20.0f ? n.width : 160.0f, n.height > 20.0f ? n.height : 110.0f);
            // 指定了素材就画真图：预览和最终跑起来看到的是同一张
            unsigned int atex = GetAssetTexture(n.extra);
            if (atex) {
                if (n.type == NODE_IMAGE_BUTTON)
                    ImGui::ImageButton(("##imgb" + std::to_string(n.id)).c_str(),
                                       (ImTextureID)(intptr_t)atex, sz);
                else
                    ImGui::Image((ImTextureID)(intptr_t)atex, sz);
                break;
            }
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImGui::Dummy(sz);
            ImVec2 p1(p0.x + sz.x, p0.y + sz.y);
            ImDrawList* dl = ImGui::GetWindowDrawList();
            dl->AddRectFilled(p0, p1, IM_COL32(38, 44, 56, 255));
            // 网格纹：一眼能看出这里要放纹理
            for (float gx = 16.0f; gx < sz.x; gx += 16.0f)
                dl->AddLine(ImVec2(p0.x + gx, p0.y), ImVec2(p0.x + gx, p1.y), IM_COL32(56, 66, 84, 255));
            for (float gy = 16.0f; gy < sz.y; gy += 16.0f)
                dl->AddLine(ImVec2(p0.x, p0.y + gy), ImVec2(p1.x, p0.y + gy), IM_COL32(56, 66, 84, 255));
            dl->AddRect(p0, p1, IM_COL32(110, 124, 150, 255));
            const char* cap = (n.type == NODE_IMAGE_BUTTON) ? "图片按钮（导出时传纹理）" : "图片（导出时传纹理）";
            dl->AddText(ImVec2(p0.x + 8.0f, p0.y + 6.0f), IM_COL32(150, 165, 190, 255), cap);
            break;
        }

        case NODE_ARROW_BUTTON: {
            static const ImGuiDir kDirs[4] = {ImGuiDir_Up, ImGuiDir_Down, ImGuiDir_Left, ImGuiDir_Right};
            int d = n.aux;
            if (d < 0 || d > 3) d = 0;
            ImGui::ArrowButton(("##arrow" + std::to_string(n.id)).c_str(), kDirs[d]);
            break;
        }

        case NODE_INVISIBLE_BTN: {
            ImVec2 sz(n.width > 20.0f ? n.width : 120.0f, n.height > 20.0f ? n.height : 40.0f);
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImGui::InvisibleButton(("##inv" + std::to_string(n.id)).c_str(), sz);
            if (!playMode_) EditHintBox(p0, ImVec2(p0.x + sz.x, p0.y + sz.y), "隐形按钮");
            break;
        }

        case NODE_COLOR_BUTTON: {
            ImVec2 sz(n.width > 10.0f ? n.width : 0.0f, n.height > 10.0f ? n.height : 0.0f);
            ImGui::ColorButton(("##cb" + std::to_string(n.id)).c_str(),
                               ImGui::ColorConvertU32ToFloat4(n.color),
                               ImGuiColorEditFlags_None, sz);
            break;
        }

        case NODE_CHECKBOX_FLAGS: {
            int bit = n.aux;
            if (bit < 0) bit = 0;
            if (bit > 30) bit = 30;
            if (ImGui::CheckboxFlags(labelId.c_str(), &n.intValue, 1 << bit)) TouchProject();
            break;
        }

        case NODE_MENU_BAR: {
            ImVec2 mstart = ImGui::GetCursorScreenPos();
            if (ImGui::BeginMenuBar()) {
                for (size_t i = 0; i < n.children.size(); ++i) RenderOneNode(n.children[i]);
                ImGui::EndMenuBar();
            }
            ImVec2 mend = ImGui::GetCursorScreenPos();
            if (mend.y > mstart.y) {
                pickRects_.push_back(PickRect{n.id, mstart, ImVec2(mend.x, mend.y)});
            } else {
                // 窗口没开 MenuBar 时这里画不出来，给个占位命中区，至少能选中
                pickRects_.push_back(PickRect{n.id, mstart,
                                              ImVec2(mstart.x + 140.0f,
                                                     mstart.y + ImGui::GetTextLineHeight() + 4.0f)});
                if (!playMode_)
                    EditHintBox(mstart, ImVec2(mstart.x + 140.0f,
                                               mstart.y + ImGui::GetTextLineHeight() + 4.0f),
                                "菜单栏（需放在窗口第一个位置）");
            }
            break;
        }

        case NODE_MENU: {
            ImVec2 mstart = ImGui::GetCursorScreenPos();
            if (ImGui::BeginMenu(n.label.empty() ? "菜单" : n.label.c_str())) {
                for (size_t i = 0; i < n.children.size(); ++i) RenderOneNode(n.children[i]);
                ImGui::EndMenu();
            }
            ImVec2 mend = ImGui::GetCursorScreenPos();
            if (mend.x > mstart.x || mend.y > mstart.y)
                pickRects_.push_back(PickRect{n.id, mstart,
                                              ImVec2(mstart.x + 120.0f, mstart.y + ImGui::GetTextLineHeight())});
            break;
        }

        case NODE_MENU_ITEM: {
            if (ImGui::MenuItem(n.label.empty() ? "菜单项" : n.label.c_str(), nullptr, &n.boolValue))
                TouchProject();
            break;
        }

        case NODE_INPUTTEXT_ML: {
            ImVec2 sz(n.width > 60.0f ? n.width : 0.0f, n.height > 30.0f ? n.height : 0.0f);
            ImGui::InputTextMultiline(labelId.c_str(), n.textBuf, sizeof(n.textBuf), sz);
            break;
        }

        case NODE_INPUTTEXT_HINT: {
            const char* hint = n.extra.empty() ? "请输入…" : n.extra.c_str();
            if (n.width > 60.0f) ImGui::SetNextItemWidth(n.width);
            ImGui::InputTextWithHint(labelId.c_str(), hint, n.textBuf, sizeof(n.textBuf));
            break;
        }

        case NODE_NUM2:
        case NODE_NUM3:
        case NODE_NUM4: {
            int cnt = (n.type == NODE_NUM2) ? 2 : (n.type == NODE_NUM3) ? 3 : 4;
            float sp = n.step > 0.0f ? n.step : 1.0f;
            int mode = n.aux;
            if (mode == 1) {
                if (cnt == 2)      ImGui::SliderFloat2(labelId.c_str(), n.vec, n.sliderMin, n.sliderMax);
                else if (cnt == 3) ImGui::SliderFloat3(labelId.c_str(), n.vec, n.sliderMin, n.sliderMax);
                else               ImGui::SliderFloat4(labelId.c_str(), n.vec, n.sliderMin, n.sliderMax);
            } else if (mode == 2) {
                if (cnt == 2)      ImGui::InputFloat2(labelId.c_str(), n.vec, "%.2f");
                else if (cnt == 3) ImGui::InputFloat3(labelId.c_str(), n.vec, "%.2f");
                else               ImGui::InputFloat4(labelId.c_str(), n.vec, "%.2f");
            } else {
                if (cnt == 2)      ImGui::DragFloat2(labelId.c_str(), n.vec, sp);
                else if (cnt == 3) ImGui::DragFloat3(labelId.c_str(), n.vec, sp);
                else               ImGui::DragFloat4(labelId.c_str(), n.vec, sp);
            }
            break;
        }

        case NODE_SLIDER_ANGLE: {
            float lo = n.sliderMin, hi = n.sliderMax;
            if (hi <= lo) { lo = -360.0f; hi = 360.0f; }
            ImGui::SliderAngle(labelId.c_str(), &n.sliderValue, lo, hi, "%.0f deg");
            break;
        }

        case NODE_CODE: {
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImGui::PushStyleColor(ImGuiCol_Text, ImVec4(0.62f, 0.70f, 0.82f, 1.0f));
            ImGui::PushTextWrapPos(0.0f);
            ImGui::TextUnformatted(n.extra.empty() ? "// 点属性面板写代码" : n.extra.c_str());
            ImGui::PopTextWrapPos();
            ImGui::PopStyleColor();
            if (!playMode_) {
                ImVec2 p1 = ImGui::GetItemRectMax();
                ImGui::GetWindowDrawList()->AddRect(ImVec2(p0.x - 3.0f, p0.y - 2.0f),
                                                    ImVec2(p1.x + 3.0f, p1.y + 2.0f),
                                                    IM_COL32(120, 140, 170, 150));
                (void)p0;
            }
            break;
        }

        case NODE_DUMMY: {
            ImVec2 sz(n.width > 10.0f ? n.width : 80.0f, n.height > 10.0f ? n.height : 24.0f);
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImGui::Dummy(sz);
            if (!playMode_) EditHintBox(p0, ImVec2(p0.x + sz.x, p0.y + sz.y), "占位块");
            break;
        }

        case NODE_NEWLINE: {
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImGui::NewLine();
            ImVec2 p1(p0.x + 70.0f, p0.y + ImGui::GetTextLineHeight());
            if (!playMode_) EditHintBox(p0, p1, "换行");
            pickRects_.push_back(PickRect{n.id, p0, p1});
            break;
        }

        case NODE_ALIGN_TEXT: {
            ImVec2 p0 = ImGui::GetCursorScreenPos();
            ImGui::AlignTextToFramePadding();
            ImVec2 p1(p0.x + 90.0f, p0.y + ImGui::GetTextLineHeight());
            if (!playMode_) EditHintBox(p0, p1, "对齐文本");
            pickRects_.push_back(PickRect{n.id, p0, p1});
            break;
        }

        default:
            break;
    }

    // 悬停提示（设置了才生效）
    if (!n.tip.empty() && ImGui::IsItemHovered()) ImGui::SetTooltip("%s", n.tip.c_str());

    // 普通控件：记录矩形用于点选（窗口在 Begin 里单独记录）
    if (n.type != NODE_WINDOW && n.type != NODE_TABLE && n.type != NODE_TREE &&
        n.type != NODE_TABBAR && n.type != NODE_CHILD && n.type != NODE_GROUP &&
        n.type != NODE_MENU_BAR && n.type != NODE_MENU &&
        n.type != NODE_NEWLINE && n.type != NODE_ALIGN_TEXT) {
        ImVec2 rmin = ImGui::GetItemRectMin();
        ImVec2 rmax = ImGui::GetItemRectMax();
        if (rmax.x > rmin.x && rmax.y > rmin.y) {
            pickRects_.push_back(PickRect{n.id, rmin, rmax});
        }
    }

    if (popVar > 0) ImGui::PopStyleVar(popVar);
    if (popCol > 0) ImGui::PopStyleColor(popCol);
    if (n.disabled) ImGui::EndDisabled();
    ImGui::PopID();
}

// 点控件时执行绑定的动作（试玩模式下才真跑，编辑模式下只给提示）
void Editor::RunNodeAction(Node& n) {
    if (n.actType == 0) return;
    if (n.actType == 1) {
        for (size_t i = 0; i < scenes_.size(); ++i) {
            if (scenes_[i].name == n.actArg && (int)i != activeScene_) {
                SwitchScene((int)i);
                status_ = "动作：切到场景「" + n.actArg + "」";
                statusTime_ = 2.0f;
                return;
            }
        }
        status_ = "动作：找不到场景「" + n.actArg + "」";
        statusTime_ = 2.0f;
        return;
    }
    if (n.actType == 2 || n.actType == 3) {
        float d = (n.actType == 2) ? 1.0f : -1.0f;
        for (size_t i = 0; i < vars_.size(); ++i) {
            if (vars_[i].name != n.actArg) continue;
            if (vars_[i].kind == VARD_INT) vars_[i].i += (int)d;
            else if (vars_[i].kind == VARD_FLOAT) vars_[i].f += d;
            
            else break;
            status_ = "动作：变量 " + n.actArg + " " + (d > 0 ? "+1" : "-1");
            statusTime_ = 2.0f;
            return;
        }
        status_ = "动作：找不到数值变量「" + n.actArg + "」";
        statusTime_ = 2.0f;
        return;
    }
    if (n.actType == 4) {
        for (size_t i = 0; i < roots_.size(); ++i) {
            if (roots_[i].label == n.actArg || roots_[i].varName == n.actArg) {
                roots_[i].boolValue = !roots_[i].boolValue;
                status_ = "动作：切换窗口「" + roots_[i].label + "」";
                statusTime_ = 2.0f;
                return;
            }
        }
        status_ = "动作：找不到目标窗口「" + n.actArg + "」";
        statusTime_ = 2.0f;
        return;
    }
    if (n.actType == 5) {
        status_ = n.actArg.empty() ? "提示：这里放提示文本" : ("提示：" + n.actArg);
        statusTime_ = 2.4f;
    }
}

// 把样式编辑器里的值应用到「预览上下文」
void Editor::ApplyPreviewStyle() {
    if (!previewCtx_) return;
    // 样式只改预览那个上下文；这里是从编辑器 UI 里调过来的，
    // 不切上下文会把编辑器自己的界面也改花
    ImGuiContext* cur = ImGui::GetCurrentContext();
    ImGui::SetCurrentContext(previewCtx_);
    ImGuiStyle& st = ImGui::GetStyle();
    st.WindowRounding = style_.windowRounding;
    st.FrameRounding = style_.frameRounding;
    st.ChildRounding = style_.childRounding;
    st.TabRounding = style_.tabRounding;
    st.PopupRounding = style_.popupRounding;
    st.ItemSpacing = ImVec2(style_.itemSpacingX, style_.itemSpacingY);
    st.WindowPadding = ImVec2(style_.windowPaddingX, style_.windowPaddingY);
    st.WindowBorderSize = 1.0f;
    st.ChildBorderSize = 1.0f;

    ImVec4* c = st.Colors;
    c[ImGuiCol_WindowBg] = style_.windowBg;
    c[ImGuiCol_ChildBg] = style_.childBg;
    c[ImGuiCol_Text] = style_.text;
    c[ImGuiCol_Border] = style_.border;
    c[ImGuiCol_Button] = style_.accent;
    c[ImGuiCol_ButtonHovered] = ImVec4(style_.accent.x * 1.12f, style_.accent.y * 1.12f,
                                      style_.accent.z * 1.12f, 1.0f);
    c[ImGuiCol_ButtonActive] = ImVec4(style_.accent.x * 0.85f, style_.accent.y * 0.85f,
                                      style_.accent.z * 0.85f, 1.0f);
    c[ImGuiCol_CheckMark] = style_.accent;
    c[ImGuiCol_SliderGrab] = style_.accent;
    c[ImGuiCol_SliderGrabActive] = style_.accent;
    c[ImGuiCol_Header] = ImVec4(style_.accent.x, style_.accent.y, style_.accent.z, 0.42f);
    c[ImGuiCol_HeaderHovered] = ImVec4(style_.accent.x, style_.accent.y, style_.accent.z, 0.62f);
    c[ImGuiCol_Tab] = ImVec4(style_.accent.x * 0.55f, style_.accent.y * 0.55f,
                             style_.accent.z * 0.55f, 1.0f);
    c[ImGuiCol_TabSelected] = style_.accent;

    ImGui::SetCurrentContext(cur);
}

// ============================ 对齐 / 布局 ============================
// 选中集里第一个（主选）当基准，其余向它看齐
static void CollectSelNodes(std::vector<Node>& roots, const std::vector<int>& ids,
                            std::vector<Node*>* out, int primary) {
    out->clear();
    Node* base = nullptr;
    for (size_t i = 0; i < ids.size(); ++i) {
        Node* n = FindNode(roots, ids[i]);
        if (!n) continue;
        if (n->id == primary) base = n;
        out->push_back(n);
    }
    if (base && !out->empty()) {   // 基准放最前面
        for (size_t i = 0; i < out->size(); ++i) {
            if ((*out)[i] == base) {
                Node* tmp = (*out)[0];
                (*out)[0] = base;
                (*out)[i] = tmp;
                break;
            }
        }
    }
}

void Editor::AlignSameWidth() {
    std::vector<Node*> sel;
    CollectSelNodes(roots_, selIds_, &sel, selectedId_);
    if (sel.size() < 2) return;
    PushUndo();
    float w = sel[0]->width;
    for (size_t i = 1; i < sel.size(); ++i) sel[i]->width = w;
    TouchProject();
    status_ = "已统一宽度 " + std::to_string((int)w) + "px";
    statusTime_ = 1.8f;
}

void Editor::AlignSameHeight() {
    std::vector<Node*> sel;
    CollectSelNodes(roots_, selIds_, &sel, selectedId_);
    if (sel.size() < 2) return;
    PushUndo();
    float h = sel[0]->height;
    for (size_t i = 1; i < sel.size(); ++i) sel[i]->height = h;
    TouchProject();
    status_ = "已统一高度 " + std::to_string((int)h) + "px";
    statusTime_ = 1.8f;
}

void Editor::AlignSameSize() {
    std::vector<Node*> sel;
    CollectSelNodes(roots_, selIds_, &sel, selectedId_);
    if (sel.size() < 2) return;
    PushUndo();
    float w = sel[0]->width, h = sel[0]->height;
    for (size_t i = 1; i < sel.size(); ++i) {
        sel[i]->width = w;
        sel[i]->height = h;
    }
    TouchProject();
    status_ = "已统一尺寸 " + std::to_string((int)w) + "×" + std::to_string((int)h);
    statusTime_ = 1.8f;
}

// 居中只对窗口有效：其余控件是流式布局，位置由 ImGui 自己排
void Editor::AlignCenterH() {
    std::vector<Node*> sel;
    CollectSelNodes(roots_, selIds_, &sel, selectedId_);
    if (sel.empty()) return;
    PushUndo();
    int moved = 0;
    float pw = wantPreviewW_ > 0 ? (float)wantPreviewW_ : (float)previewW_;
    for (size_t i = 0; i < sel.size(); ++i) {
        if (sel[i]->type != NODE_WINDOW) continue;
        sel[i]->posX = SnapValue((pw - sel[i]->width) * 0.5f);
        ++moved;
    }
    TouchProject();
    status_ = moved ? "已水平居中 " + std::to_string(moved) + " 个窗口"
                    : "水平居中只对窗口生效";
    statusTime_ = 2.0f;
}

void Editor::AlignCenterV() {
    std::vector<Node*> sel;
    CollectSelNodes(roots_, selIds_, &sel, selectedId_);
    if (sel.empty()) return;
    PushUndo();
    int moved = 0;
    float ph = wantPreviewH_ > 0 ? (float)wantPreviewH_ : (float)previewH_;
    for (size_t i = 0; i < sel.size(); ++i) {
        if (sel[i]->type != NODE_WINDOW) continue;
        sel[i]->posY = SnapValue((ph - sel[i]->height) * 0.5f);
        ++moved;
    }
    TouchProject();
    status_ = moved ? "已垂直居中 " + std::to_string(moved) + " 个窗口"
                    : "垂直居中只对窗口生效";
    statusTime_ = 2.0f;
}

// 等距分布：按纵坐标排序后重排，间距取「可用高度 / 个数」
void Editor::DistributeV() {
    std::vector<Node*> sel;
    CollectSelNodes(roots_, selIds_, &sel, selectedId_);
    if (sel.size() < 3) {
        status_ = "等距分布至少选 3 个窗口";
        statusTime_ = 2.0f;
        return;
    }
    std::vector<Node*> wins;
    for (size_t i = 0; i < sel.size(); ++i)
        if (sel[i]->type == NODE_WINDOW) wins.push_back(sel[i]);
    if (wins.size() < 3) {
        status_ = "等距分布至少选 3 个窗口";
        statusTime_ = 2.0f;
        return;
    }
    std::sort(wins.begin(), wins.end(), [](const Node* a, const Node* b) {
        return a->posY < b->posY;
    });
    PushUndo();
    float top = wins.front()->posY;
    float bottom = wins.back()->posY + wins.back()->height;
    float total = 0.0f;
    for (size_t i = 0; i < wins.size(); ++i) total += wins[i]->height;
    float gap = (bottom - top - total) / (float)(wins.size() - 1);
    float cur = top;
    for (size_t i = 0; i < wins.size(); ++i) {
        wins[i]->posY = SnapValue(cur);
        cur += wins[i]->height + gap;
    }
    TouchProject();
    status_ = "已等距分布 " + std::to_string(wins.size()) + " 个窗口";
    statusTime_ = 2.0f;
}

// ============================ 主题预设 ============================
// 内置五套：预设只改 style_，改完统一走 ApplyPreviewStyle，和手动调色完全同一条路径
static EditorStyle MakePreset(int idx) {
    EditorStyle s;
    switch (idx) {
        case 1:   // 浅色
            s.windowBg = ImVec4(0.94f, 0.94f, 0.95f, 1.0f);
            s.childBg = ImVec4(0.88f, 0.89f, 0.91f, 1.0f);
            s.text = ImVec4(0.12f, 0.13f, 0.16f, 1.0f);
            s.border = ImVec4(0.68f, 0.70f, 0.74f, 1.0f);
            s.accent = ImVec4(0.16f, 0.45f, 0.86f, 1.0f);
            break;
        case 2:   // 经典 ImGui
            s.windowRounding = 0.0f;
            s.frameRounding = 0.0f;
            s.childRounding = 0.0f;
            s.tabRounding = 0.0f;
            s.popupRounding = 0.0f;
            s.windowBg = ImVec4(0.06f, 0.06f, 0.06f, 0.94f);
            s.childBg = ImVec4(0.00f, 0.00f, 0.00f, 0.00f);
            s.text = ImVec4(1.00f, 1.00f, 1.00f, 1.0f);
            s.border = ImVec4(0.50f, 0.50f, 0.50f, 0.50f);
            s.accent = ImVec4(0.26f, 0.59f, 0.98f, 1.0f);
            break;
        case 3:   // 圆润
            s.windowRounding = 10.0f;
            s.frameRounding = 10.0f;
            s.childRounding = 8.0f;
            s.tabRounding = 9.0f;
            s.popupRounding = 10.0f;
            s.itemSpacingX = 10.0f;
            s.itemSpacingY = 9.0f;
            s.windowPaddingX = 12.0f;
            s.windowPaddingY = 12.0f;
            s.windowBg = ImVec4(0.11f, 0.10f, 0.14f, 1.0f);
            s.childBg = ImVec4(0.16f, 0.15f, 0.20f, 1.0f);
            s.text = ImVec4(0.94f, 0.93f, 0.98f, 1.0f);
            s.border = ImVec4(0.33f, 0.30f, 0.42f, 1.0f);
            s.accent = ImVec4(0.55f, 0.42f, 0.95f, 1.0f);
            break;
        case 4:   // 高对比
            s.windowRounding = 2.0f;
            s.frameRounding = 2.0f;
            s.childRounding = 2.0f;
            s.tabRounding = 2.0f;
            s.popupRounding = 2.0f;
            s.windowBg = ImVec4(0.00f, 0.00f, 0.00f, 1.0f);
            s.childBg = ImVec4(0.08f, 0.08f, 0.08f, 1.0f);
            s.text = ImVec4(1.00f, 1.00f, 1.00f, 1.0f);
            s.border = ImVec4(1.00f, 1.00f, 1.00f, 0.90f);
            s.accent = ImVec4(1.00f, 0.78f, 0.20f, 1.0f);
            break;
        default:  // 深色（默认）
            break;
    }
    return s;
}

void Editor::ApplyThemePreset(int idx) {
    if (idx < 0 || idx > 4) return;
    style_ = MakePreset(idx);
    ApplyPreviewStyle();
    TouchProject();
}

void Editor::SaveThemes() {
    if (workDir_.empty()) return;
    std::string path = workDir_ + "/themes.txt";
    std::ofstream f(path.c_str(), std::ios::trunc);
    if (!f) return;
    for (int i = 0; i < 3; ++i) {
        if (!themeSet_[i]) continue;
        const EditorStyle& s = themes_[i];
        f << "theme " << i << " "
          << s.windowRounding << " " << s.frameRounding << " " << s.childRounding << " "
          << s.tabRounding << " " << s.popupRounding << " "
          << s.itemSpacingX << " " << s.itemSpacingY << " "
          << s.windowPaddingX << " " << s.windowPaddingY << "\n";
        f << "col " << s.windowBg.x << " " << s.windowBg.y << " " << s.windowBg.z << " " << s.windowBg.w << " "
          << s.childBg.x << " " << s.childBg.y << " " << s.childBg.z << " " << s.childBg.w << " "
          << s.text.x << " " << s.text.y << " " << s.text.z << " " << s.text.w << " "
          << s.border.x << " " << s.border.y << " " << s.border.z << " " << s.border.w << " "
          << s.accent.x << " " << s.accent.y << " " << s.accent.z << " " << s.accent.w << "\n";
    }
}

void Editor::LoadThemes() {
    if (workDir_.empty()) return;
    std::string path = workDir_ + "/themes.txt";
    std::ifstream f(path.c_str());
    if (!f) return;
    std::string tag;
    while (f >> tag) {
        if (tag != "theme") break;
        int i = 0;
        if (!(f >> i) || i < 0 || i > 2) break;
        EditorStyle s;
        if (!(f >> s.windowRounding >> s.frameRounding >> s.childRounding >> s.tabRounding
                >> s.popupRounding >> s.itemSpacingX >> s.itemSpacingY
                >> s.windowPaddingX >> s.windowPaddingY)) break;
        std::string tag2;
        if (!(f >> tag2) || tag2 != "col") break;
        float* q = &s.windowBg.x;
        bool ok = true;
        for (int k = 0; k < 20; ++k) if (!(f >> q[k])) { ok = false; break; }
        if (!ok) break;
        themes_[i] = s;
        themeSet_[i] = true;
    }
}

// ============================ 素材 ============================
// 只读文件头拿尺寸：PNG 的 IHDR、JPEG 的 SOF 段，够用来在面板上标一个「大小」
static bool ReadImageSize(const std::string& path, int* w, int* h) {
    std::ifstream f(path.c_str(), std::ios::binary);
    if (!f.good()) return false;
    unsigned char head[32];
    f.read((char*)head, sizeof(head));
    std::streamsize got = f.gcount();
    if (got < 8) return false;

    if (head[0] == 0x89 && head[1] == 'P' && head[2] == 'N' && head[3] == 'G') {
        if (got < 24) return false;
        *w = (head[16] << 24) | (head[17] << 16) | (head[18] << 8) | head[19];
        *h = (head[20] << 24) | (head[21] << 16) | (head[22] << 8) | head[23];
        return (*w > 0 && *h > 0);
    }
    if (head[0] == 0xFF && head[1] == 0xD8) {   // JPEG：扫 SOFn 段
        f.seekg(2, std::ios::beg);
        while (f.good()) {
            int c = f.get();
            if (c != 0xFF) continue;
            int marker = f.get();
            if (marker < 0) break;
            if (marker == 0xD8 || marker == 0xD9 || (marker >= 0xD0 && marker <= 0xD7)) continue;
            int len = (f.get() << 8) | f.get();
            if (len < 2) break;
            bool sof = (marker >= 0xC0 && marker <= 0xCF) && marker != 0xC4 &&
                       marker != 0xC8 && marker != 0xCC;
            if (sof) {
                f.get();                                   // 精度
                int hh = (f.get() << 8) | f.get();
                int ww = (f.get() << 8) | f.get();
                *w = ww;
                *h = hh;
                return (ww > 0 && hh > 0);
            }
            f.seekg(len - 2, std::ios::cur);
        }
    }
    return false;
}

unsigned int Editor::GetAssetTexture(const std::string& name) {
    if (name.empty()) return 0;
    std::map<std::string, AssetTex>::iterator it = texCache_.find(name);
    if (it != texCache_.end()) return it->second.tex;   // 失败也缓存，别每帧重试

    AssetTex t;
    std::string full = assetsDir() + "/" + name;
    int w = 0, h = 0, comp = 0;
    unsigned char* data = stbi_load(full.c_str(), &w, &h, &comp, 4);
    if (data && w > 0 && h > 0) {
        GLuint id = 0;
        glGenTextures(1, &id);
        glBindTexture(GL_TEXTURE_2D, id);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, data);
        glBindTexture(GL_TEXTURE_2D, 0);
        t.tex = id;
        t.w = w;
        t.h = h;
    }
    if (data) stbi_image_free(data);
    texCache_[name] = t;
    return t.tex;
}

void Editor::ReleaseAssetTextures() {
    for (std::map<std::string, AssetTex>::iterator it = texCache_.begin(); it != texCache_.end(); ++it) {
        if (it->second.tex) {
            GLuint id = it->second.tex;
            glDeleteTextures(1, &id);
        }
    }
    texCache_.clear();
}

void Editor::ScanAssets() {
    assets_.clear();
    std::string dir = assetsDir();
    if (dir.empty()) return;
    DIR* d = opendir(dir.c_str());
    if (!d) return;
    struct dirent* e = nullptr;
    while ((e = readdir(d)) != nullptr) {
        std::string nm = e->d_name;
        if (nm == "." || nm == "..") continue;
        std::string full = dir + "/" + nm;
        struct stat st;
        if (stat(full.c_str(), &st) != 0) continue;
        if (!S_ISREG(st.st_mode)) continue;

        AssetInfo a;
        a.name = nm;
        a.size = (long)st.st_size;
        std::string low = nm;
        for (size_t i = 0; i < low.size(); ++i) low[i] = (char)tolower((unsigned char)low[i]);
        bool imgExt = (low.size() > 4) &&
                      (low.substr(low.size() - 4) == ".png" || low.substr(low.size() - 4) == ".jpg" ||
                       low.substr(low.size() - 5) == ".jpeg" || low.substr(low.size() - 4) == ".bmp");
        if (imgExt) {
            a.image = true;
            if (!ReadImageSize(full, &a.w, &a.h)) { a.w = 0; a.h = 0; }
        }
        assets_.push_back(a);
    }
    closedir(d);
    std::sort(assets_.begin(), assets_.end(),
              [](const AssetInfo& x, const AssetInfo& y) { return x.name < y.name; });
}

void Editor::DeleteAsset(const std::string& name) {
    std::string full = assetsDir() + "/" + name;
    if (remove(full.c_str()) != 0) {
        status_ = "删除失败：" + name;
        statusTime_ = 2.5f;
        return;
    }
    // 节点上挂着这个素材的一并摘掉，别导出指向不存在的文件
    std::function<void(std::vector<Node>&)> clear = [&](std::vector<Node>& list) {
        for (size_t i = 0; i < list.size(); ++i) {
            if (list[i].extra == name && (list[i].type == NODE_IMAGE || list[i].type == NODE_IMAGE_BUTTON))
                list[i].extra.clear();
            clear(list[i].children);
        }
    };
    clear(roots_);
    {
        std::map<std::string, AssetTex>::iterator it = texCache_.find(name);
        if (it != texCache_.end()) {
            if (it->second.tex) {
                GLuint id = it->second.tex;
                glDeleteTextures(1, &id);
            }
            texCache_.erase(it);
        }
    }
    ScanAssets();
    TouchProject();
    status_ = "已删除素材 " + name;
    statusTime_ = 2.0f;
}

int Editor::BindAssetToSelected(const std::string& name) {
    int hit = 0;
    std::vector<int> ids = selIds_;
    if (ids.empty() && selectedId_ >= 0) ids.push_back(selectedId_);
    for (size_t i = 0; i < ids.size(); ++i) {
        Node* n = FindNode(roots_, ids[i]);
        if (!n) continue;
        if (n->type != NODE_IMAGE && n->type != NODE_IMAGE_BUTTON) continue;
        n->extra = name;
        ++hit;
    }
    if (hit) {
        TouchProject();
        status_ = "已把 " + name + " 指给 " + std::to_string(hit) + " 个图片控件";
        statusTime_ = 2.0f;
    }
    return hit;
}

// ============================ 项目 ============================
// ============================ 变量表 ============================
const char* VarKindName(int kind) {
    switch (kind) {
        case VARD_BOOL:  return "bool";
        case VARD_INT:   return "int";
        case VARD_FLOAT: return "float";
        case VARD_TEXT:  return "text";
        case VARD_VEC2:  return "vec2";
        case VARD_VEC3:  return "vec3";
        case VARD_VEC4:  return "vec4";
        default:         return "float";
    }
}

int VarKindFromNodeType(int t) {
    switch (t) {
        case NODE_CHECKBOX:      return VARD_BOOL;
        case NODE_SLIDER:
        case NODE_DRAGFLOAT:
        case NODE_INPUTFLOAT:
        case NODE_PROGRESSBAR:
        case NODE_SLIDER_ANGLE:  return VARD_FLOAT;
        case NODE_COMBO:
        case NODE_LISTBOX:
        case NODE_INPUTINT:
        case NODE_SLIDERINT:
        case NODE_DRAGINT:
        case NODE_RADIO:
        case NODE_CHECKBOX_FLAGS: return VARD_INT;
        case NODE_INPUTTEXT:
        case NODE_INPUTTEXT_ML:
        case NODE_INPUTTEXT_HINT: return VARD_TEXT;
        case NODE_COLOREDIT3:     return VARD_VEC4;
        case NODE_NUM2:           return VARD_VEC2;
        case NODE_NUM3:           return VARD_VEC3;
        case NODE_NUM4:           return VARD_VEC4;
        default:                  return -1;
    }
}

bool VarKindCompatible(int declKind, int nodeKind) {
    if (nodeKind < 0) return false;
    if (declKind == nodeKind) return true;
    bool dn = (declKind == VARD_INT || declKind == VARD_FLOAT);
    bool nn = (nodeKind == VARD_INT || nodeKind == VARD_FLOAT);
    return dn && nn;   // 整数和浮点互相兼容
}

VarDecl* Editor::FindVar(const std::string& name) {
    if (name.empty()) return nullptr;
    for (size_t i = 0; i < vars_.size(); ++i) {
        if (vars_[i].name == name) return &vars_[i];
    }
    return nullptr;
}

int Editor::NewVar(int kind) {
    PushUndo();
    VarDecl v;
    v.kind = kind;
    int n = 1;
    std::string base = "var";
    bool dup = true;
    while (dup) {
        dup = false;
        std::string cand = base + std::to_string(n);
        for (size_t i = 0; i < vars_.size(); ++i) {
            if (vars_[i].name == cand) { ++n; dup = true; break; }
        }
    }
    v.name = base + std::to_string(n);
    vars_.push_back(v);
    TouchProject();
    return (int)vars_.size() - 1;
}

// 变量被删/改名后，节点上的绑定要跟着失效，否则导出会引用不存在的名字
void Editor::EnsureBoundVars() {
    for (size_t i = 0; i < vars_.size(); ++i) {
        if (vars_[i].name.empty()) vars_[i].name = "var" + std::to_string(i + 1);
    }
    // 变量被改名或删除后，节点上残留的绑定名会让导出指向不存在的变量，这里一并摘掉
    std::function<void(std::vector<Node>&)> fix = [&](std::vector<Node>& list) {
        for (size_t i = 0; i < list.size(); ++i) {
            if (!list[i].bindVarName.empty() && !FindVar(list[i].bindVarName))
                list[i].bindVarName.clear();
            fix(list[i].children);
        }
    };
    fix(roots_);
}

void Editor::SyncScene() {
    if (scenes_.empty()) {
        Scene sc;
        sc.name = "场景 1";
        sc.roots = roots_;
        scenes_.push_back(sc);
        activeScene_ = 0;
        return;
    }
    if (activeScene_ < 0 || activeScene_ >= (int)scenes_.size()) activeScene_ = 0;
    scenes_[activeScene_].roots = roots_;
}

void Editor::SwitchScene(int idx) {
    if (idx < 0 || idx >= (int)scenes_.size()) return;
    if (idx == activeScene_) return;
    SyncScene();
    PushUndo();
    activeScene_ = idx;
    roots_ = scenes_[idx].roots;
    selectedId_ = -1;
    selIds_.clear();
    bufOwner_ = -1;
    previewDirty_ = true;
    status_ = "切到「" + scenes_[idx].name + "」";
    statusTime_ = 1.8f;
}

void Editor::NewScene() {
    SyncScene();
    PushUndo();
    Scene sc;
    sc.name = "场景 " + std::to_string(scenes_.size() + 1);
    scenes_.push_back(sc);
    activeScene_ = (int)scenes_.size() - 1;
    roots_.clear();
    selectedId_ = -1;
    selIds_.clear();
    previewDirty_ = true;
    status_ = "新建「" + sc.name + "」";
    statusTime_ = 1.8f;
}

void Editor::DeleteScene(int idx) {
    if (idx < 0 || idx >= (int)scenes_.size()) return;
    if (scenes_.size() <= 1) {
        status_ = "至少保留一个场景";
        statusTime_ = 2.0f;
        return;
    }
    SyncScene();
    PushUndo();
    std::string gone = scenes_[idx].name;
    scenes_.erase(scenes_.begin() + idx);
    if (activeScene_ >= (int)scenes_.size()) activeScene_ = (int)scenes_.size() - 1;
    if (idx < activeScene_) --activeScene_;
    if (activeScene_ < 0) activeScene_ = 0;
    roots_ = scenes_[activeScene_].roots;
    selectedId_ = -1;
    selIds_.clear();
    previewDirty_ = true;
    status_ = "已删除「" + gone + "」";
    statusTime_ = 1.8f;
}

void Editor::NewProject() {
    roots_.clear();
    selectedId_ = -1;
    nextId_ = 1;

    Node win;
    win.id = nextId_++;
    win.type = NODE_WINDOW;
    win.label = "调试菜单";
    win.width = 320.0f;
    win.height = 320.0f;
    win.posX = 40.0f;
    win.posY = 40.0f;
    win.noCollapse = true;

    Node t;
    t.id = nextId_++;
    t.type = NODE_TEXT;
    t.label = "状态信息";
    win.children.push_back(t);

    Node b;
    b.id = nextId_++;
    b.type = NODE_BUTTON;
    b.label = "开火";
    b.width = 160.0f;
    b.height = 32.0f;
    win.children.push_back(b);

    Node cb;
    cb.id = nextId_++;
    cb.type = NODE_CHECKBOX;
    cb.label = "无限子弹";
    cb.varName = "infiniteAmmo";
    win.children.push_back(cb);

    Node sl;
    sl.id = nextId_++;
    sl.type = NODE_SLIDER;
    sl.label = "跳跃高度";
    sl.varName = "jumpHeight";
    sl.sliderMin = 0.0f;
    sl.sliderMax = 10.0f;
    sl.sliderValue = 5.0f;
    win.children.push_back(sl);

    Node cbx;
    cbx.id = nextId_++;
    cbx.type = NODE_COMBO;
    cbx.label = "自瞄部位";
    cbx.varName = "aimPart";
    cbx.comboItems = "头部,胸部,随机";
    win.children.push_back(cbx);

    roots_.push_back(win);

    // 新建工程 = 单场景，场景表重建
    scenes_.clear();
    Scene sc0;
    sc0.name = "场景 1";
    sc0.roots = roots_;
    scenes_.push_back(sc0);
    activeScene_ = 0;
    selIds_.clear();
    previewDirty_ = true;

    dirty_ = true;
    status_ = "已新建示例项目";
    statusTime_ = 2.0f;
}

// ============================ 撤销栈落盘 ============================
// 只存「最近 12 步」，格式和工程文件同源（复用 WriteNode / ReadNode）
void Editor::SaveUndoStack() {
    if (workDir_.empty()) return;
    EnsureDir(workDir_);
    std::string path = workDir_ + "/undo.stack";
    std::ofstream f(path.c_str(), std::ios::binary);
    if (!f.good()) return;
    int keep = (int)undoStack_.size();
    if (keep > 12) keep = 12;
    int start = (int)undoStack_.size() - keep;
    f << "UNDO 1\n";
    f << "count " << keep << "\n";
    for (int i = start; i < (int)undoStack_.size(); ++i) {
        const Snapshot& sn = undoStack_[i];
        f << "b " << sn.activeScene << " " << sn.selectedId << " " << sn.nextId << " "
          << sn.scenes.size() << "\n";
        for (size_t si = 0; si < sn.scenes.size(); ++si) {
            f << "scene " << EscapeField(sn.scenes[si].name) << "\n";
            f << "roots " << sn.scenes[si].roots.size() << "\n";
            for (size_t r = 0; r < sn.scenes[si].roots.size(); ++r) WriteNode(f, sn.scenes[si].roots[r]);
        }
        f << "vars " << sn.vars.size() << "\n";
        for (size_t v = 0; v < sn.vars.size(); ++v) {
            const VarDecl& d = sn.vars[v];
            f << "var " << d.kind << " " << (d.b ? 1 : 0) << " " << d.i << " " << d.f << " "
              << d.v[0] << " " << d.v[1] << " " << d.v[2] << " " << d.v[3] << " "
              << EscapeField(d.name) << " " << EscapeField(d.s) << "\n";
        }
    }
}

void Editor::LoadUndoStack() {
    if (workDir_.empty()) return;
    std::ifstream f((workDir_ + "/undo.stack").c_str(), std::ios::binary);
    if (!f.good()) return;
    std::string magic;
    int ver = 0;
    f >> magic >> ver;
    if (magic != "UNDO") return;
    std::string tag;
    int count = 0;
    f >> tag >> count;
    if (count < 0 || count > 60) return;
    undoStack_.clear();
    redoStack_.clear();
    for (int i = 0; i < count; ++i) {
        Snapshot sn;
        int sc = 0;
        f >> tag >> sn.activeScene >> sn.selectedId >> sn.nextId >> sc;
        for (int s2 = 0; s2 < sc; ++s2) {
            Scene scene;
            std::string nm;
            f >> tag;
            std::getline(f, nm);
            if (!nm.empty() && nm[0] == ' ') nm = nm.substr(1);
            scene.name = UnescapeField(nm);
            int rc = 0;
            f >> tag >> rc;
            for (int r = 0; r < rc; ++r) scene.roots.push_back(ReadNode(f));
            sn.scenes.push_back(scene);
        }
        int vc = 0;
        f >> tag >> vc;
        for (int v = 0; v < vc; ++v) {
            VarDecl d;
            std::string nm, sv;
            f >> tag >> d.kind >> d.b >> d.i >> d.f >> d.v[0] >> d.v[1] >> d.v[2] >> d.v[3];
            std::getline(f, nm);
            if (!nm.empty() && nm[0] == ' ') nm = nm.substr(1);
            d.name = UnescapeField(nm);
            std::getline(f, sv);
            if (!sv.empty() && sv[0] == ' ') sv = sv.substr(1);
            d.s = UnescapeField(sv);
            sn.vars.push_back(d);
        }
        if (!sn.scenes.empty() && sn.activeScene >= 0 && sn.activeScene < (int)sn.scenes.size())
            sn.roots = sn.scenes[sn.activeScene].roots;
        undoStack_.push_back(sn);
    }
}

bool Editor::SaveProject(std::string* err) {
    if (workDir_.empty()) {
        if (err) *err = "工作目录未设置";
        return false;
    }
    EnsureDir(workDir_);

    std::string path = workDir_ + "/project.imguiproj";
    std::ofstream f(path.c_str(), std::ios::binary);
    if (!f.good()) {
        if (err) *err = "无法写入 " + path;
        return false;
    }
    SyncScene();
    f << "IMGUI-EDITOR 2\n";
    f << "nextId " << nextId_ << "\n";
    f << "scenes " << scenes_.size() << "\n";
    for (size_t si = 0; si < scenes_.size(); ++si) {
        f << "scene " << EscapeField(scenes_[si].name) << "\n";
        f << "roots " << scenes_[si].roots.size() << "\n";
        for (size_t i = 0; i < scenes_[si].roots.size(); ++i) {
            WriteNode(f, scenes_[si].roots[i]);
        }
    }
    // 变量表放在节点后面：老版本读到 k 就 break，多余的行会被忽略，向后兼容
    f << "vars " << vars_.size() << "\n";
    for (size_t i = 0; i < vars_.size(); ++i) {
        const VarDecl& v = vars_[i];
        f << "var " << v.kind << " " << (v.b ? 1 : 0) << " " << v.i << " " << v.f
          << " " << v.v[0] << " " << v.v[1] << " " << v.v[2] << " " << v.v[3]
          << " " << EscapeField(v.name) << " " << EscapeField(v.s) << "\n";
    }
    f.close();
    SaveUndoStack();
    dirty_ = false;
    status_ = "已保存：" + path;
    statusTime_ = 3.0f;
    return true;
}

bool Editor::LoadProject(std::string* err) {
    if (workDir_.empty()) {
        if (err) *err = "工作目录未设置";
        return false;
    }
    std::string path = workDir_ + "/project.imguiproj";
    std::ifstream f(path.c_str(), std::ios::binary);
    if (!f.good()) {
        if (err) *err = "没有找到项目文件";
        return false;
    }
    std::string magic;
    int version = 0;
    f >> magic >> version;
    if (magic != "IMGUI-EDITOR") {
        if (err) *err = "项目文件格式不对";
        return false;
    }
    std::string tag;
    int nextId = 1, count = 0;
    f >> tag >> nextId;

    scenes_.clear();
    activeScene_ = 0;

    if (version >= 2) {
        int scCount = 0;
        f >> tag >> scCount;
        for (int si = 0; si < scCount && si < 64; ++si) {
            std::string kw;
            if (!(f >> kw) || kw != "scene") break;
            std::string line;
            std::getline(f, line);
            if (!line.empty() && line[0] == ' ') line = line.substr(1);
            Scene sc;
            sc.name = UnescapeField(line);
            if (sc.name.empty()) sc.name = "场景 " + std::to_string(si + 1);
            int rc = 0;
            if (!(f >> kw) || kw != "roots") break;
            if (!(f >> rc)) break;
            for (int k = 0; k < rc; ++k) sc.roots.push_back(ReadNode(f));
            scenes_.push_back(sc);
        }
        if (scenes_.empty()) scenes_.push_back(Scene());
        roots_ = scenes_[0].roots;
        activeScene_ = 0;
    } else {
        // 老工程（v1）：只有一个场景，读到就直接当场景 1
        f >> tag >> count;
        roots_.clear();
        for (int i = 0; i < count; ++i) {
            roots_.push_back(ReadNode(f));
        }
        Scene sc;
        sc.name = "场景 1";
        sc.roots = roots_;
        scenes_.push_back(sc);
        activeScene_ = 0;
    }
    nextId_ = nextId;
    if (nextId_ < 2) nextId_ = 100;

    // 变量表（老工程没有这一段，读到 EOF 就算了）
    vars_.clear();
    std::string vtag;
    while (f >> vtag) {
        if (vtag != "vars") continue;
        int vcount = 0;
        if (!(f >> vcount)) break;
        std::string line;
        std::getline(f, line);
        for (int i = 0; i < vcount; ++i) {
            if (!std::getline(f, line)) break;
            std::istringstream ls(line);
            std::string kw;
            ls >> kw;
            if (kw != "var") continue;
            VarDecl v;
            int b = 0;
            ls >> v.kind >> b >> v.i >> v.f >> v.v[0] >> v.v[1] >> v.v[2] >> v.v[3];
            v.b = (b != 0);
            std::string rest;
            std::getline(ls, rest);
            if (!rest.empty() && rest[0] == ' ') rest = rest.substr(1);
            size_t sp = rest.find(' ');
            std::string nm = sp == std::string::npos ? rest : rest.substr(0, sp);
            std::string tx = sp == std::string::npos ? "" : rest.substr(sp + 1);
            v.name = UnescapeField(nm);
            v.s = UnescapeField(tx);
            if (v.kind < 0 || v.kind > VARD_VEC4) v.kind = VARD_FLOAT;
            if (!v.name.empty()) vars_.push_back(v);
        }
        break;
    }

    selectedId_ = -1;
    LoadUndoStack();          // 上次退出前的撤销历史一并恢复
    dirty_ = false;
    status_ = "已加载：" + path;
    statusTime_ = 3.0f;
    return true;
}
