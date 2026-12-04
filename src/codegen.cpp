// codegen.cpp —— 从节点树生成 ImGui C++ 代码（与预览完全同源）
#include "editor.h"

#include <cstdio>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>

namespace codegen {
namespace {

enum VarKind { VK_NONE = 0, VK_BOOL, VK_FLOAT, VK_INT, VK_TEXT, VK_VEC2, VK_VEC3, VK_VEC4 };

struct Var {
    const Node* node;
    std::string name;
    int kind;
    const VarDecl* decl = nullptr;   // 绑定了用户变量时指向它（初值 / 名字都来自这里）
};

// ------------------------- 小工具 -------------------------
std::string Num(float v) {
    char buf[32];
    if (v == (float)(int)v) {
        snprintf(buf, sizeof(buf), "%d.0", (int)v);
    } else {
        snprintf(buf, sizeof(buf), "%.2f", v);
    }
    return std::string(buf);
}

std::string Rgb3(ImU32 argb) {
    int r = (argb >> IM_COL32_R_SHIFT) & 0xFF;
    int g = (argb >> IM_COL32_G_SHIFT) & 0xFF;
    int b = (argb >> IM_COL32_B_SHIFT) & 0xFF;
    return Num(r / 255.0f) + "f, " + Num(g / 255.0f) + "f, " + Num(b / 255.0f) + "f";
}

std::string Esc(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        char c = s[i];
        if (c == '\\') out += "\\\\";
        else if (c == '"') out += "\\\"";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') continue;
        else if (c == '\t') out += "\\t";
        else out += c;
    }
    return out;
}

std::string Sanitize(const std::string& raw) {
    std::string s;
    for (size_t i = 0; i < raw.size(); ++i) {
        char c = raw[i];
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                  (c >= '0' && c <= '9') || c == '_';
        s += ok ? c : '_';
    }
    size_t start = 0;
    while (start < s.size() && s[start] == '_') start++;
    s = s.substr(start);
    if (s.empty()) return std::string();
    if (s[0] >= '0' && s[0] <= '9') s = "v_" + s;
    return s;
}

std::vector<std::string> SplitItems(const Node& n) {
    std::vector<std::string> out;
    std::string cur;
    for (size_t i = 0; i < n.comboItems.size(); ++i) {
        if (n.comboItems[i] == ',') {
            if (!cur.empty()) out.push_back(cur);
            cur.clear();
        } else {
            cur += n.comboItems[i];
        }
    }
    if (!cur.empty()) out.push_back(cur);
    if (out.empty()) {
        out.push_back("选项1");
        out.push_back("选项2");
    }
    return out;
}

int BufferSize(const Node& n) {
    (void)n;
    return 192;
}

int KindOf(int type) {
    switch (type) {
        case NODE_CHECKBOX: return VK_BOOL;
        case NODE_MENU_ITEM: return VK_BOOL;
        case NODE_SELECTABLE: return VK_BOOL;
        case NODE_SLIDER: return VK_FLOAT;
        case NODE_DRAGFLOAT: return VK_FLOAT;
        case NODE_PROGRESSBAR: return VK_FLOAT;
        case NODE_INPUTFLOAT: return VK_FLOAT;
        case NODE_SLIDER_ANGLE: return VK_FLOAT;
        case NODE_INPUTTEXT: return VK_TEXT;
        case NODE_INPUTTEXT_ML: return VK_TEXT;
        case NODE_INPUTTEXT_HINT: return VK_TEXT;
        case NODE_COMBO: return VK_INT;
        case NODE_LISTBOX: return VK_INT;
        case NODE_INPUTINT: return VK_INT;
        case NODE_SLIDERINT: return VK_INT;
        case NODE_DRAGINT: return VK_INT;
        case NODE_RADIO: return VK_INT;
        case NODE_CHECKBOX_FLAGS: return VK_INT;
        case NODE_COLOREDIT3: return VK_VEC4;
        case NODE_NUM2: return VK_VEC2;
        case NODE_NUM3: return VK_VEC3;
        case NODE_NUM4: return VK_VEC4;
        default: return VK_NONE;
    }
}

// 自动声明的变量按控件类型给前缀，导出后一眼能看出这个 bool 是哪个复选框
const char* TypePrefix(int type) {
    switch (type) {
        case NODE_WINDOW:          return "win_";
        case NODE_BUTTON:          return "btn_";
        case NODE_CHECKBOX:        return "chk_";
        case NODE_CHECKBOX_FLAGS:  return "flags_";
        case NODE_SELECTABLE:      return "sel_";
        case NODE_MENU_ITEM:       return "item_";
        case NODE_SLIDER:          return "sld_";
        case NODE_SLIDERINT:       return "sldi_";
        case NODE_SLIDER_ANGLE:    return "ang_";
        case NODE_DRAGFLOAT:       return "drag_";
        case NODE_DRAGINT:         return "dragi_";
        case NODE_INPUTINT:        return "int_";
        case NODE_INPUTFLOAT:      return "flt_";
        case NODE_PROGRESSBAR:     return "prog_";
        case NODE_INPUTTEXT:       return "txt_";
        case NODE_INPUTTEXT_ML:    return "ml_";
        case NODE_INPUTTEXT_HINT:  return "hint_";
        case NODE_COMBO:           return "combo_";
        case NODE_LISTBOX:         return "list_";
        case NODE_RADIO:           return "radio_";
        case NODE_COLOREDIT3:      return "col_";
        case NODE_NUM2:            return "vec2_";
        case NODE_NUM3:            return "vec3_";
        case NODE_NUM4:            return "vec4_";
        default:                   return "var_";
    }
}

const VarDecl* FindDecl(const std::vector<VarDecl>* decls, const std::string& name) {
    if (!decls || name.empty()) return nullptr;
    for (size_t i = 0; i < decls->size(); ++i) {
        if ((*decls)[i].name == name) return &(*decls)[i];
    }
    return nullptr;
}

// VarDecl 的 kind → 导出用类型
int KindFromDecl(int d) {
    switch (d) {
        case VARD_BOOL:  return VK_BOOL;
        case VARD_INT:   return VK_INT;
        case VARD_FLOAT: return VK_FLOAT;
        case VARD_TEXT:  return VK_TEXT;
        case VARD_VEC2:  return VK_VEC2;
        case VARD_VEC3:  return VK_VEC3;
        case VARD_VEC4:  return VK_VEC4;
        default:         return VK_NONE;
    }
}

void CollectVars(const std::vector<Node>& list, std::vector<Var>& out, int* counter,
                 const std::vector<VarDecl>* decls = nullptr) {
    for (size_t i = 0; i < list.size(); ++i) {
        const Node& n = list[i];
        int kind = KindOf(n.type);
        const VarDecl* decl = FindDecl(decls, n.bindVarName);
        // 绑定了变量：类型和名字都听变量的，避免「控件要 float、变量是 int」这种错配
        if (decl) {
            int dk = KindFromDecl(decl->kind);
            bool ok = (kind == VK_NONE) ? true : true;
            (void)ok;
            // bool / 整浮点互换允许，其余不兼容就退回自动生成
            bool compatible = (dk == kind) ||
                              ((dk == VK_INT || dk == VK_FLOAT) &&
                               (kind == VK_INT || kind == VK_FLOAT));
            if (kind == VK_NONE && n.type == NODE_WINDOW) compatible = (dk == VK_BOOL);
            if (compatible) kind = dk; else decl = nullptr;
        }
        if (n.type == NODE_WINDOW && n.closable && !decl) kind = VK_BOOL;   // 窗口的「是否打开」
        if (n.type == NODE_WINDOW && n.closable && decl) kind = VK_BOOL;
        if (kind != VK_NONE) {
            std::string base;
            if (decl) {
                base = Sanitize(decl->name);
                if (base.empty()) base = "var_" + std::to_string(n.id);
            } else if (n.type == NODE_WINDOW) {
                base = "winOpen_" + std::to_string(n.id);
            } else {
                base = Sanitize(n.varName);
                if (base.empty()) base = TypePrefix(n.type) + std::to_string(n.id);
            }
            std::string name = base;
            bool dup = true;
            while (dup) {
                dup = false;
                for (size_t k = 0; k < out.size(); ++k) {
                    if (out[k].name == name) {
                        name = base + "_" + std::to_string(++(*counter));
                        dup = true;
                        break;
                    }
                }
            }
            Var v;
            v.node = &n;
            v.name = name;
            v.kind = kind;
            v.decl = decl;
            out.push_back(v);
        }
        CollectVars(n.children, out, counter, decls);
    }
}

std::string VarNameOf(const std::vector<Var>& vars, const Node& n) {
    for (size_t i = 0; i < vars.size(); ++i) {
        if (vars[i].node == &n) return vars[i].name;
    }
    return "var_x";
}

void AppendPad(std::string& out, int indent) {
    for (int i = 0; i < indent; ++i) out += "    ";
}

void AppendComboArrays(std::string& out, const std::vector<Var>& vars) {
    bool any = false;
    for (size_t i = 0; i < vars.size(); ++i) {
        if (vars[i].kind != VK_INT) continue;
        int t = vars[i].node->type;
        if (t != NODE_COMBO && t != NODE_LISTBOX) continue;
        any = true;
        out += "static const char* const kItems_" + vars[i].name + "[] = { ";
        std::vector<std::string> items = SplitItems(*vars[i].node);
        for (size_t k = 0; k < items.size(); ++k) {
            if (k) out += ", ";
            out += "\"" + Esc(items[k]) + "\"";
        }
        out += " };\n";
    }
    if (any) out += "\n";
}

void AppendStruct(std::string& out, const std::vector<Var>& vars, const std::string& name,
                  const std::string& indent) {
    out += indent + "struct " + name + " {\n";
    if (vars.empty()) {
        out += indent + "    bool placeholder = false; // 当前没有需要保存状态的控件\n";
    }
    std::vector<std::string> emitted;
    for (size_t i = 0; i < vars.size(); ++i) {
        const Var& v = vars[i];
        const Node& n = *v.node;
        // 多个控件可以绑同一个变量，结构体成员只声明一次
        bool dupName = false;
        for (size_t k = 0; k < emitted.size(); ++k)
            if (emitted[k] == v.name) { dupName = true; break; }
        if (dupName) continue;
        emitted.push_back(v.name);
        switch (v.kind) {
            case VK_BOOL: {
                bool init = v.decl ? v.decl->b : n.boolValue;
                if (n.type == NODE_WINDOW && !v.decl) init = true;   // 窗口默认是打开的
                out += indent + "    bool " + v.name + " = " + (init ? "true" : "false") + ";\n";
                break;
            }
            case VK_FLOAT: {
                float init = n.sliderValue;
                if (v.decl) init = (v.decl->kind == VARD_INT) ? (float)v.decl->i : v.decl->f;
                out += indent + "    float " + v.name + " = " + Num(init) + "f;\n";
                break;
            }
            case VK_INT: {
                int init = n.comboIndex;
                if (n.type == NODE_INPUTINT || n.type == NODE_SLIDERINT || n.type == NODE_DRAGINT)
                    init = n.intValue;
                if (v.decl) init = (v.decl->kind == VARD_FLOAT) ? (int)v.decl->f : v.decl->i;
                out += indent + "    int " + v.name + " = " + std::to_string(init) + ";\n";
                break;
            }
            case VK_TEXT: {
                std::string init = v.decl ? v.decl->s : std::string();
                out += indent + "    char " + v.name + "[" + std::to_string(BufferSize(n)) + "] = \"" +
                       Esc(init) + "\";\n";
                break;
            }
            case VK_VEC2: {
                const float* q = v.decl ? v.decl->v : n.vec;
                out += indent + "    float " + v.name + "[2] = { " + Num(q[0]) + "f, " +
                       Num(q[1]) + "f };\n";
                break;
            }
            case VK_VEC3:
                if (v.decl) {
                    const float* q = v.decl->v;
                    out += indent + "    float " + v.name + "[3] = { " + Num(q[0]) + "f, " +
                           Num(q[1]) + "f, " + Num(q[2]) + "f };\n";
                } else if (n.type == NODE_COLOREDIT3) {
                    out += indent + "    float " + v.name + "[3] = { " + Rgb3(n.color) + " };\n";
                } else {
                    out += indent + "    float " + v.name + "[3] = { " + Num(n.vec[0]) + "f, " +
                           Num(n.vec[1]) + "f, " + Num(n.vec[2]) + "f };\n";
                }
                break;
            case VK_VEC4:
                if (v.decl) {
                    const float* q = v.decl->v;
                    out += indent + "    float " + v.name + "[4] = { " + Num(q[0]) + "f, " +
                           Num(q[1]) + "f, " + Num(q[2]) + "f, " + Num(q[3]) + "f };\n";
                } else if (n.type == NODE_COLOREDIT3) {
                    out += indent + "    float " + v.name + "[4] = { " + Rgb3(n.color) +
                           ", 1.00f };\n";
                } else {
                    out += indent + "    float " + v.name + "[4] = { " + Num(n.vec[0]) + "f, " +
                           Num(n.vec[1]) + "f, " + Num(n.vec[2]) + "f, " + Num(n.vec[3]) + "f };\n";
                }
                break;
            default:
                break;
        }
    }
    out += indent + "};\n\n";
}

std::string WindowFlags(const Node& n) {
    std::string f;
    auto add = [&](const char* flag) {
        if (!f.empty()) f += " | ";
        f += flag;
    };
    if (n.noTitleBar) add("ImGuiWindowFlags_NoTitleBar");
    if (n.noResize) add("ImGuiWindowFlags_NoResize");
    if (n.noCollapse) add("ImGuiWindowFlags_NoCollapse");
    if (n.noMove) add("ImGuiWindowFlags_NoMove");
    if (n.noScrollbar) add("ImGuiWindowFlags_NoScrollbar");
    if (n.autoResize) add("ImGuiWindowFlags_AlwaysAutoResize");
    if (!n.children.empty() && n.children[0].type == NODE_MENU_BAR) add("ImGuiWindowFlags_MenuBar");
    return f;
}

// ---- 组合控件：导出一个独立函数，节点树里只留调用 ----
std::string CompFuncName(const Node& n) {
    std::string f = Sanitize(n.extra);
    if (f.empty()) f = "Widget" + std::to_string(n.id);
    return f;
}

void CollectComposites(const std::vector<Node>& list, std::vector<const Node*>& out) {
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i].type == NODE_COMPOSITE) out.push_back(&list[i]);
        CollectComposites(list[i].children, out);
    }
}

// 把节点绑定的交互动作翻成代码。写不出确定代码的情况保留注释，不硬编
static void EmitAction(std::string& out, const Node& n, const std::string& p,
                       const std::vector<Var>& vars, const std::string& stateVar) {
    if (n.actType == 0) return;
    const Var* target = nullptr;
    for (size_t i = 0; i < vars.size(); ++i)
        if (vars[i].name == n.actArg) { target = &vars[i]; break; }

    if (n.actType == 1) {
        out += p + "// 动作：切到场景 \"" + Esc(n.actArg) + "\"（换成你自己的页面切换）\n";
        return;
    }
    if (n.actType == 2 || n.actType == 3) {
        if (!target) {
            out += p + "// 动作：变量 \"" + Esc(n.actArg) + "\" 不存在，未生成代码\n";
            return;
        }
        std::string op = (n.actType == 2) ? " += " : " -= ";
        std::string one = (target->kind == 1) ? "1" : "1.0f";   // VARD_INT=1
        out += p + stateVar + "." + target->name + op + one + ";\n";
        return;
    }
    if (n.actType == 4) {
        if (!target) {
            out += p + "// 动作：目标窗口可见性靠状态变量控制，先把 \"" + Esc(n.actArg) +
                   "\" 加进状态结构体\n";
            return;
        }
        out += p + stateVar + "." + target->name + " = !" + stateVar + "." + target->name + ";\n";
        return;
    }
    if (n.actType == 5) {
        out += p + "// 动作：提示 \"" + Esc(n.actArg) + "\"（导出程序里接你的 toast / 状态栏）\n";
    }
}

void EmitNode(std::string& out, const Node& n, int indent, const std::vector<Var>& vars,
              const std::string& stateVar);

// 按容器设的排列方式输出子项：0=垂直 1=水平(SameLine) 2=网格(每行 cols 个)
void EmitChildren(std::string& out, const Node& n, int indent, const std::vector<Var>& vars,
                  const std::string& stateVar) {
    std::string p;
    for (int i = 0; i < indent; ++i) p += "    ";
    int cols = n.cols > 0 ? n.cols : 2;
    for (size_t i = 0; i < n.children.size(); ++i) {
        const Node& c = n.children[i];
        if (c.anchor >= 1 && c.anchor <= 9) {
            // 锚点：靠 ImGui::GetWindowSize() 现算，跟着窗口缩放走
            int ax = (c.anchor - 1) % 3, ay = (c.anchor - 1) / 3;
            std::string xExpr = "0.0f", yExpr = "0.0f";
            if (ax == 0) xExpr = Num(c.posX) + "f";
            else if (ax == 1)
                xExpr = "(ImGui::GetWindowSize().x - " + Num(c.width) + "f) * 0.5f + " + Num(c.posX) + "f";
            else
                xExpr = "ImGui::GetWindowSize().x - " + Num(c.width) + "f - " + Num(c.posX) + "f";
            if (ay == 0) yExpr = Num(c.posY) + "f";
            else if (ay == 1)
                yExpr = "(ImGui::GetWindowSize().y - " + Num(c.height) + "f) * 0.5f + " + Num(c.posY) + "f";
            else
                yExpr = "ImGui::GetWindowSize().y - " + Num(c.height) + "f - " + Num(c.posY) + "f";
            out += p + "ImGui::SetCursorPos(ImVec2(" + xExpr + ", " + yExpr + "));\n";
        } else if (n.layout == 1 && i > 0) {
            out += p + "ImGui::SameLine();\n";
        } else if (n.layout == 2 && i > 0 && (int)i % cols != 0) {
            out += p + "ImGui::SameLine();\n";
        }
        EmitNode(out, c, indent, vars, stateVar);
    }
}

void EmitNode(std::string& out, const Node& n, int indent, const std::vector<Var>& vars,
              const std::string& stateVar) {
    std::string p;
    for (int i = 0; i < indent; ++i) p += "    ";

    std::string labelId = Esc(n.label) + "##" + std::to_string(n.id);
    std::string sr = stateVar + ".";

    if (n.disabled) out += p + "ImGui::BeginDisabled();\n";
    int popCol = 0, popVar = 0;
    if (n.styleFlags & 1) {
        out += p + "ImGui::PushStyleColor(ImGuiCol_Text, IM_COL32(" +
               std::to_string((int)((n.styleTextColor >> IM_COL32_R_SHIFT) & 0xFF)) + ", " +
               std::to_string((int)((n.styleTextColor >> IM_COL32_G_SHIFT) & 0xFF)) + ", " +
               std::to_string((int)((n.styleTextColor >> IM_COL32_B_SHIFT) & 0xFF)) + ", " +
               std::to_string((int)((n.styleTextColor >> IM_COL32_A_SHIFT) & 0xFF)) + "));\n";
        ++popCol;
    }
    if (n.styleFlags & 4) {
        out += p + "ImGui::PushStyleVar(ImGuiStyleVar_FramePadding, ImVec2(" +
               Num(n.stylePadX) + "f, " + Num(n.stylePadY) + "f));\n";
        ++popVar;
    }
    if (n.styleFlags & 8) {
        out += p + "ImGui::PushStyleVar(ImGuiStyleVar_FrameRounding, " + Num(n.styleRounding) +
               "f);\n";
        ++popVar;
    }

    switch (n.type) {
        case NODE_WINDOW: {
            if (!n.autoResize) {
                out += p + "ImGui::SetNextWindowSize(ImVec2(" + Num(n.width) + "f, " + Num(n.height) +
                       "f), ImGuiCond_FirstUseEver);\n";
            }
            if (n.alpha < 1.0f) {
                out += p + "ImGui::SetNextWindowBgAlpha(" + Num(n.alpha) + "f);\n";
            }
            std::string flags = WindowFlags(n);
            out += p + "ImGui::Begin(\"" + Esc(n.label) + "###" + std::to_string(n.id) + "\", ";
            if (n.closable) out += "&" + sr + VarNameOf(vars, n);
            else            out += "nullptr";
            if (!flags.empty()) out += ", " + flags;
            out += ");\n";
            EmitChildren(out, n, indent + 1, vars, stateVar);
            out += p + "ImGui::End();\n";
            break;
        }
        case NODE_TEXT:
            out += p + "ImGui::TextUnformatted(\"" + Esc(n.label) + "\");\n";
            break;

        case NODE_TEXT_COLORED:
            out += p + "ImGui::TextColored(ImVec4(" + Rgb3(n.color) + ", 1.00f), \"" +
                   Esc(n.label) + "\");\n";
            break;

        case NODE_BULLET:
            out += p + "ImGui::BulletText(\"" + Esc(n.label) + "\");\n";
            break;

        case NODE_BUTTON:
            out += p + "if (ImGui::Button(\"" + labelId + "\", ImVec2(" + Num(n.width) + "f, " +
                   Num(n.height) + "f))) {\n";
            if (n.actType == 0) out += p + "    // TODO: 点击逻辑写在这里\n";
            else EmitAction(out, n, p + "    ", vars, stateVar);
            out += p + "}\n";
            break;

        case NODE_CHECKBOX:
            if (n.actType == 0) {
                out += p + "ImGui::Checkbox(\"" + labelId + "\", &" + sr +
                       VarNameOf(vars, n) + ");\n";
            } else {
                out += p + "if (ImGui::Checkbox(\"" + labelId + "\", &" + sr +
                       VarNameOf(vars, n) + ")) {\n";
                EmitAction(out, n, p + "    ", vars, stateVar);
                out += p + "}\n";
            }
            break;

        case NODE_SLIDER:
            out += p + "ImGui::SliderFloat(\"" + labelId + "\", &" + sr + VarNameOf(vars, n) +
                   ", " + Num(n.sliderMin) + "f, " + Num(n.sliderMax) + "f);\n";
            break;

        case NODE_INPUTTEXT: {
            std::string name = VarNameOf(vars, n);
            if (n.width > 60.0f)
                out += p + "ImGui::SetNextItemWidth(" + Num(n.width) + "f);\n";
            out += p + "ImGui::InputText(\"" + labelId + "\", " + sr + name + ", IM_ARRAYSIZE(" +
                   sr + name + "));\n";
            break;
        }

        case NODE_COMBO: {
            std::string name = VarNameOf(vars, n);
            out += p + "ImGui::Combo(\"" + labelId + "\", &" + sr + name + ", kItems_" + name +
                   ", IM_ARRAYSIZE(kItems_" + name + "));\n";
            break;
        }

        case NODE_COLOREDIT3: {
            std::string name = VarNameOf(vars, n);
            const char* api = "ImGui::ColorEdit3";
            if (n.aux == 1) api = "ImGui::ColorEdit4";
            else if (n.aux == 2) api = "ImGui::ColorPicker3";
            else if (n.aux == 3) api = "ImGui::ColorPicker4";
            out += p + std::string(api) + "(\"" + labelId + "\", " + sr + name + ");\n";
            break;
        }

        case NODE_SEPARATOR:
            out += p + "ImGui::Separator();\n";
            break;

        case NODE_SPACING:
            out += p + "ImGui::Spacing();\n";
            break;

        case NODE_SAME_LINE:
            out += p + "ImGui::SameLine();\n";
            break;

        case NODE_HEADER:
            out += p + "if (ImGui::CollapsingHeader(\"" + labelId + "\")) {\n";
            EmitChildren(out, n, indent + 1, vars, stateVar);
            out += p + "}\n";
            break;

        case NODE_INDENT:
            out += p + "ImGui::Indent();\n";
            EmitChildren(out, n, indent + 1, vars, stateVar);
            out += p + "ImGui::Unindent();\n";
            break;

        case NODE_DRAGFLOAT: {
            float sp = n.step > 0.0f ? n.step : 1.0f;
            out += p + "ImGui::DragFloat(\"" + labelId + "\", &" + sr + VarNameOf(vars, n) + ", " +
                   Num(sp) + "f, " + Num(n.sliderMin) + "f, " + Num(n.sliderMax) + "f);\n";
            break;
        }

        case NODE_INPUTINT: {
            int sp = (int)(n.step > 0.0f ? n.step : 1.0f);
            out += p + "ImGui::InputInt(\"" + labelId + "\", &" + sr + VarNameOf(vars, n) + ", " +
                   std::to_string(sp) + ");\n";
            break;
        }

        case NODE_RADIO: {
            std::vector<std::string> items = SplitItems(n);
            std::string name = VarNameOf(vars, n);
            for (size_t i = 0; i < items.size(); ++i) {
                if (i > 0) out += p + "ImGui::SameLine();\n";
                out += p + "ImGui::RadioButton(\"" + Esc(items[i]) + "\", &" + sr + name + ", " +
                       std::to_string(i) + ");\n";
            }
            break;
        }

        case NODE_TABLE: {
            int cols = n.cols < 1 ? 1 : (n.cols > 16 ? 16 : n.cols);
            out += p + "if (ImGui::BeginTable(\"tbl##" + std::to_string(n.id) + "\", " +
                   std::to_string(cols) + ")) {\n";
            for (size_t i = 0; i < n.children.size(); ++i) {
                out += p + "    ImGui::TableNextColumn();\n";
                EmitNode(out, n.children[i], indent + 2, vars, stateVar);
            }
            out += p + "    ImGui::EndTable();\n";
            out += p + "}\n";
            break;
        }

        case NODE_TREE:
            out += p + "if (ImGui::TreeNode(\"" + labelId + "\")) {\n";
            EmitChildren(out, n, indent + 1, vars, stateVar);
            out += p + "    ImGui::TreePop();\n";
            out += p + "}\n";
            break;

        case NODE_TABBAR: {
            out += p + "if (ImGui::BeginTabBar(\"tabs##" + std::to_string(n.id) + "\")) {\n";
            for (size_t i = 0; i < n.children.size(); ++i) {
                const Node& child = n.children[i];
                out += p + "    if (ImGui::BeginTabItem(\"" + Esc(child.label) + "###tab" +
                       std::to_string(child.id) + "\")) {\n";
                if (kNodeTypes[child.type].container) {
                    for (size_t k = 0; k < child.children.size(); ++k) {
                        EmitNode(out, child.children[k], indent + 3, vars, stateVar);
                    }
                } else {
                    EmitNode(out, child, indent + 3, vars, stateVar);
                }
                out += p + "        ImGui::EndTabItem();\n";
                out += p + "    }\n";
            }
            out += p + "    ImGui::EndTabBar();\n";
            out += p + "}\n";
            break;
        }

        case NODE_PROGRESSBAR:
            out += p + "ImGui::ProgressBar(" + sr + VarNameOf(vars, n) + ", ImVec2(" +
                   Num(n.width) + "f, 0.0f), nullptr);\n";
            break;

        case NODE_TEXTWRAP:
            out += p + "ImGui::PushTextWrapPos(0.0f);\n";
            out += p + "ImGui::TextUnformatted(\"" + Esc(n.label) + "\");\n";
            out += p + "ImGui::PopTextWrapPos();\n";
            break;

        case NODE_INPUTFLOAT: {
            float sp = n.step > 0.0f ? n.step : 0.1f;
            out += p + "ImGui::InputFloat(\"" + labelId + "\", &" + sr + VarNameOf(vars, n) + ", " +
                   Num(sp) + "f);\n";
            break;
        }

        case NODE_SLIDERINT: {
            int lo = (int)n.sliderMin, hi = (int)n.sliderMax;
            if (hi <= lo) hi = lo + 100;
            out += p + "ImGui::SliderInt(\"" + labelId + "\", &" + sr + VarNameOf(vars, n) + ", " +
                   std::to_string(lo) + ", " + std::to_string(hi) + ");\n";
            break;
        }

        case NODE_DRAGINT: {
            int lo = (int)n.sliderMin, hi = (int)n.sliderMax;
            if (hi <= lo) hi = lo + 100;
            float sp = n.step > 0.0f ? n.step : 1.0f;
            out += p + "ImGui::DragInt(\"" + labelId + "\", &" + sr + VarNameOf(vars, n) + ", " +
                   Num(sp) + "f, " + std::to_string(lo) + ", " + std::to_string(hi) + ");\n";
            break;
        }

        case NODE_SELECTABLE:
            out += p + "ImGui::Selectable(\"" + labelId + "\", &" + sr + VarNameOf(vars, n) + ");\n";
            break;

        case NODE_LISTBOX: {
            std::string name = VarNameOf(vars, n);
            out += p + "if (ImGui::BeginListBox(\"" + labelId + "\", ImVec2(" + Num(n.width) + "f, " +
                   Num(n.height) + "f))) {\n";
            out += p + "    for (int i = 0; i < IM_ARRAYSIZE(kItems_" + name + "); ++i)\n";
            out += p + "        if (ImGui::Selectable(kItems_" + name + "[i], " + sr + name +
                   " == i)) " + sr + name + " = i;\n";
            out += p + "    ImGui::EndListBox();\n";
            out += p + "}\n";
            break;
        }

        case NODE_PLOTLINES: {
            int count = n.cols;
            if (count < 6) count = 6;
            if (count > 64) count = 64;
            std::string id = std::to_string(n.id);
            out += p + "{\n";
            out += p + "    static float kPlot_" + id + "[" + std::to_string(count) + "] = { ";
            for (int i = 0; i < count; ++i) {
                float v = 0.5f + 0.45f * sinf((float)i * 0.32f);
                if (i) out += ", ";
                char buf[32];
                snprintf(buf, sizeof(buf), "%.3f", (double)v);
                out += buf;
            }
            out += " };\n";
            out += p + "    " + (n.aux == 1 ? "ImGui::PlotHistogram" : "ImGui::PlotLines") +
                   "(\"" + labelId + "\", kPlot_" + id + ", " +
                   std::to_string(count) + ", 0, nullptr, 0.0f, 1.0f, ImVec2(" + Num(n.width) + "f, " +
                   Num(n.height) + "f));\n";
            out += p + "}\n";
            break;
        }

        case NODE_CHILD: {
            bool dim = (n.alpha < 1.0f);
            if (dim) {
                out += p + "ImGui::PushStyleColor(ImGuiCol_ChildBg, ImVec4(" +
                       Num(0.08f) + "f, " + Num(0.09f) + "f, " + Num(0.11f) + "f, " +
                       Num(n.alpha) + "f));\n";
            }
            out += p + "ImGui::BeginChild(\"child##" + std::to_string(n.id) + "\", ImVec2(" +
                   Num(n.width) + "f, " + Num(n.height) + "f), ImGuiChildFlags_Borders);\n";
            EmitChildren(out, n, indent + 1, vars, stateVar);
            out += p + "ImGui::EndChild();\n";
            if (dim) out += p + "ImGui::PopStyleColor();\n";
            break;
        }

        case NODE_COMPOSITE:
            // 组合控件导出成独立函数，这里只留一行调用
            if (stateVar == "s") out += p + "Draw" + CompFuncName(n) + "(s);\n";
            else                 out += p + "Draw" + CompFuncName(n) + "();\n";
            break;

        case NODE_GROUP:
            out += p + "ImGui::BeginGroup();\n";
            EmitChildren(out, n, indent + 1, vars, stateVar);
            out += p + "ImGui::EndGroup();\n";
            break;

        case NODE_TEXT_DISABLED:
            out += p + "ImGui::TextDisabled(\"" + Esc(n.label) + "\");\n";
            break;

        case NODE_LABEL_TEXT: {
            std::string val = n.extra.empty() ? n.label : n.extra;
            out += p + "ImGui::LabelText(\"" + Esc(n.label) + "\", \"%s\", \"" + Esc(val) + "\");\n";
            break;
        }

        case NODE_IMAGE:
            if (!n.extra.empty())
                out += p + "// 素材：assets/" + Esc(n.extra) + "（用你自己的加载器转成纹理）\n";
            out += p + "// tex 换成你自己的 OpenGL 纹理 id\n";
            out += p + "ImGui::Image((ImTextureID)(intptr_t)tex, ImVec2(" + Num(n.width) + "f, " +
                   Num(n.height) + "f));\n";
            break;

        case NODE_IMAGE_BUTTON:
            if (!n.extra.empty())
                out += p + "// 素材：assets/" + Esc(n.extra) + "（用你自己的加载器转成纹理）\n";
            out += p + "// tex 换成你自己的 OpenGL 纹理 id\n";
            out += p + "if (ImGui::ImageButton(\"imgbtn##" + std::to_string(n.id) +
                   "\", (ImTextureID)(intptr_t)tex, ImVec2(" + Num(n.width) + "f, " + Num(n.height) +
                   "f))) { /* 点击逻辑 */ }\n";
            break;

        case NODE_ARROW_BUTTON: {
            static const char* dirs[4] = {"ImGuiDir_Up", "ImGuiDir_Down", "ImGuiDir_Left", "ImGuiDir_Right"};
            int d = n.aux;
            if (d < 0 || d > 3) d = 0;
            out += p + "ImGui::ArrowButton(\"##arrow" + std::to_string(n.id) + "\", " +
                   dirs[d] + ");\n";
            break;
        }

        case NODE_INVISIBLE_BTN:
            out += p + "if (ImGui::InvisibleButton(\"inv##" + std::to_string(n.id) + "\", ImVec2(" +
                   Num(n.width) + "f, " + Num(n.height) + "f))) { /* 点这片区域算点中 */ }\n";
            break;

        case NODE_COLOR_BUTTON:
            out += p + "ImGui::ColorButton(\"cb##" + std::to_string(n.id) + "\", ImVec4(" +
                   Rgb3(n.color) + ", 1.00f), ImGuiColorEditFlags_None, ImVec2(" + Num(n.width) +
                   "f, " + Num(n.height) + "f));\n";
            break;

        case NODE_CHECKBOX_FLAGS: {
            int bit = n.aux;
            if (bit < 0) bit = 0;
            if (bit > 30) bit = 30;
            out += p + "ImGui::CheckboxFlags(\"" + labelId + "\", &" + sr + VarNameOf(vars, n) +
                   ", 1 << " + std::to_string(bit) + ");\n";
            break;
        }

        case NODE_MENU_BAR:
            out += p + "if (ImGui::BeginMenuBar()) {\n";
            for (size_t i = 0; i < n.children.size(); ++i)
                EmitNode(out, n.children[i], indent + 1, vars, stateVar);
            out += p + "    ImGui::EndMenuBar();\n";
            out += p + "}\n";
            break;

        case NODE_MENU:
            out += p + "if (ImGui::BeginMenu(\"" + Esc(n.label.empty() ? "菜单" : n.label) + "\")) {\n";
            for (size_t i = 0; i < n.children.size(); ++i)
                EmitNode(out, n.children[i], indent + 1, vars, stateVar);
            out += p + "    ImGui::EndMenu();\n";
            out += p + "}\n";
            break;

        case NODE_MENU_ITEM:
            out += p + "if (ImGui::MenuItem(\"" + Esc(n.label.empty() ? "菜单项" : n.label) +
                   "\", nullptr, &" + sr + VarNameOf(vars, n) + ")) { /* 点中逻辑 */ }\n";
            break;

        case NODE_INPUTTEXT_ML:
            out += p + "ImGui::InputTextMultiline(\"" + labelId + "\", " + sr + VarNameOf(vars, n) +
                   ", IM_ARRAYSIZE(" + sr + VarNameOf(vars, n) + "), ImVec2(" + Num(n.width) + "f, " +
                   Num(n.height) + "f));\n";
            break;

        case NODE_INPUTTEXT_HINT: {
            std::string hint = n.extra.empty() ? "请输入…" : n.extra;
            if (n.width > 60.0f)
                out += p + "ImGui::SetNextItemWidth(" + Num(n.width) + "f);\n";
            out += p + "ImGui::InputTextWithHint(\"" + labelId + "\", \"" + Esc(hint) + "\", " +
                   sr + VarNameOf(vars, n) + ", IM_ARRAYSIZE(" + sr + VarNameOf(vars, n) + "));\n";
            break;
        }

        case NODE_NUM2:
        case NODE_NUM3:
        case NODE_NUM4: {
            int cnt = (n.type == NODE_NUM2) ? 2 : (n.type == NODE_NUM3) ? 3 : 4;
            std::string api = (n.aux == 1) ? "ImGui::SliderFloat" : (n.aux == 2) ? "ImGui::InputFloat"
                                                                                 : "ImGui::DragFloat";
            api += std::to_string(cnt);
            std::string args = "\"" + labelId + "\", " + sr + VarNameOf(vars, n);
            if (n.aux == 1) {
                args += ", " + Num(n.sliderMin) + "f, " + Num(n.sliderMax) + "f";
            } else if (n.aux == 2) {
                args += ", \"%.2f\"";
            } else {
                args += ", " + Num(n.step > 0.0f ? n.step : 1.0f) + "f";
            }
            out += p + api + "(" + args + ");\n";
            break;
        }

        case NODE_SLIDER_ANGLE: {
            float lo = n.sliderMin, hi = n.sliderMax;
            if (hi <= lo) { lo = -360.0f; hi = 360.0f; }
            out += p + "ImGui::SliderAngle(\"" + labelId + "\", &" + sr + VarNameOf(vars, n) + ", " +
                   Num(lo) + "f, " + Num(hi) + "f, \"%.0f deg\");\n";
            break;
        }

        case NODE_CODE: {
            if (n.extra.empty()) {
                out += p + "// （代码行为空）\n";
            } else {
                size_t start = 0;
                while (start <= n.extra.size()) {
                    size_t nl = n.extra.find('\n', start);
                    std::string line = (nl == std::string::npos) ? n.extra.substr(start)
                                                                : n.extra.substr(start, nl - start);
                    if (!line.empty()) out += p + line + "\n";
                    if (nl == std::string::npos) break;
                    start = nl + 1;
                }
            }
            break;
        }

        case NODE_DUMMY:
            out += p + "ImGui::Dummy(ImVec2(" + Num(n.width) + "f, " + Num(n.height) + "f));\n";
            break;

        case NODE_NEWLINE:
            out += p + "ImGui::NewLine();\n";
            break;

        case NODE_ALIGN_TEXT:
            out += p + "ImGui::AlignTextToFramePadding();\n";
            break;

        default:
            break;
    }

    if (popVar > 0) out += p + "ImGui::PopStyleVar(" + std::to_string(popVar) + ");\n";
    if (popCol > 0) out += p + "ImGui::PopStyleColor(" + std::to_string(popCol) + ");\n";
    if (n.disabled) out += p + "ImGui::EndDisabled();\n";
    if (!n.tip.empty()) out += p + "ImGui::SetItemTooltip(\"" + Esc(n.tip) + "\");\n";
}

bool HasRootWindow(const std::vector<Node>& roots) {
    for (size_t i = 0; i < roots.size(); ++i) {
        if (roots[i].type == NODE_WINDOW) return true;
    }
    return false;
}

bool HasImageDeep(const std::vector<Node>& list) {
    for (size_t i = 0; i < list.size(); ++i) {
        if (list[i].type == NODE_IMAGE || list[i].type == NODE_IMAGE_BUTTON) return true;
        if (HasImageDeep(list[i].children)) return true;
    }
    return false;
}

// 组合控件的函数声明 + 定义。先全量声明再定义，组合里套组合也不会顺序报错
void EmitCompositeBlock(std::string& out, const std::vector<const Node*>& comps,
                        const std::vector<Var>& vars, bool module) {
    if (comps.empty()) return;
    for (size_t i = 0; i < comps.size(); ++i) {
        const Node& n = *comps[i];
        if (module) out += "void Draw" + CompFuncName(n) + "(State& s);\n";
        else        out += "static void Draw" + CompFuncName(n) + "();\n";
    }
    out += "\n";
    for (size_t i = 0; i < comps.size(); ++i) {
        const Node& n = *comps[i];
        if (module) out += "void Draw" + CompFuncName(n) + "(State& s) {\n";
        else        out += "static void Draw" + CompFuncName(n) + "() {\n";
        EmitChildren(out, n, 1, vars, module ? "s" : "g");
        out += "}\n\n";
    }
}

void AppendDrawBody(std::string& out, const std::vector<Node>& roots, const std::vector<Var>& vars,
                    const std::string& stateVar) {
    if (HasImageDeep(roots)) {
        out += "    // 图片控件用的纹理：换成你自己 load 出来的 OpenGL 纹理 id\n";
        out += "    ImTextureID tex = (ImTextureID)(intptr_t)0;\n";
    }
    if (!HasRootWindow(roots)) {
        out += "    // 顶层没有窗口控件，自动包一层，保证界面可见\n";
        out += "    ImGui::Begin(\"ImGui 菜单\");\n";
        for (size_t i = 0; i < roots.size(); ++i) {
            EmitNode(out, roots[i], 2, vars, stateVar);
        }
        out += "    ImGui::End();\n";
    } else {
        for (size_t i = 0; i < roots.size(); ++i) {
            EmitNode(out, roots[i], 1, vars, stateVar);
        }
    }
}

std::string BuildDemoMain() {
    std::string s;
    s += "\n// ------------------------- 程序入口（示例骨架） -------------------------\n";
    s += "static void glfw_error_callback(int error, const char* description) {\n";
    s += "    fprintf(stderr, \"GLFW Error %d: %s\\n\", error, description);\n";
    s += "}\n\n";
    s += "int main(int, char**) {\n";
    s += "    glfwSetErrorCallback(glfw_error_callback);\n";
    s += "    if (!glfwInit()) return 1;\n\n";
    s += "    const char* glsl_version = \"#version 130\";\n";
    s += "    glfwWindowHint(GLFW_CONTEXT_VERSION_MAJOR, 3);\n";
    s += "    glfwWindowHint(GLFW_CONTEXT_VERSION_MINOR, 0);\n";
    s += "    GLFWwindow* window = glfwCreateWindow(960, 640, \"ImGui Menu Demo\", nullptr, nullptr);\n";
    s += "    if (window == nullptr) return 1;\n";
    s += "    glfwMakeContextCurrent(window);\n";
    s += "    glfwSwapInterval(1);\n\n";
    s += "    IMGUI_CHECKVERSION();\n";
    s += "    ImGui::CreateContext();\n";
    s += "    ImGui::StyleColorsDark();\n";
    s += "    ImGui_ImplGlfw_InitForOpenGL(window, true);\n";
    s += "    ImGui_ImplOpenGL3_Init(glsl_version);\n\n";
    s += "    while (!glfwWindowShouldClose(window)) {\n";
    s += "        glfwPollEvents();\n";
    s += "        ImGui_ImplOpenGL3_NewFrame();\n";
    s += "        ImGui_ImplGlfw_NewFrame();\n";
    s += "        ImGui::NewFrame();\n\n";
    s += "        DrawMenu();\n\n";
    s += "        ImGui::Render();\n";
    s += "        int display_w = 0, display_h = 0;\n";
    s += "        glfwGetFramebufferSize(window, &display_w, &display_h);\n";
    s += "        glViewport(0, 0, display_w, display_h);\n";
    s += "        glClearColor(0.11f, 0.11f, 0.12f, 1.0f);\n";
    s += "        glClear(GL_COLOR_BUFFER_BIT);\n";
    s += "        ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());\n";
    s += "        glfwSwapBuffers(window);\n";
    s += "    }\n\n";
    s += "    ImGui_ImplOpenGL3_Shutdown();\n";
    s += "    ImGui_ImplGlfw_Shutdown();\n";
    s += "    ImGui::DestroyContext();\n\n";
    s += "    glfwDestroyWindow(window);\n";
    s += "    glfwTerminate();\n";
    s += "    return 0;\n";
    s += "}\n";
    return s;
}

}  // namespace

// ------------------------- 导出前自检 -------------------------
// 需要保存状态的控件个数（导出时会自动声明成结构体成员）
int StateVarCount(const std::vector<Node>& roots) {
    int n = 0;
    for (size_t i = 0; i < roots.size(); ++i) {
        const Node& x = roots[i];
        if (KindOf(x.type) != VK_NONE || (x.type == NODE_WINDOW && x.closable)) n++;
        n += StateVarCount(x.children);
    }
    return n;
}

std::vector<std::string> Validate(const std::vector<Node>& roots,
                                  const std::vector<VarDecl>* decls) {
    std::vector<std::string> issues;
    if (roots.empty()) {
        issues.push_back("画布是空的，导出的代码不会绘制任何内容。");
        return issues;
    }

    std::vector<const Node*> all;
    struct Walk {
        static void Run(const std::vector<Node>& list, std::vector<const Node*>& out) {
            for (size_t i = 0; i < list.size(); ++i) {
                out.push_back(&list[i]);
                Run(list[i].children, out);
            }
        }
    };
    Walk::Run(roots, all);

    std::vector<std::string> names;
    std::vector<std::string> compNames;
    for (size_t i = 0; i < all.size(); ++i) {
        const Node& n = *all[i];
        if (n.label.empty() && KindOf(n.type) == VK_NONE && n.type != NODE_SEPARATOR &&
            n.type != NODE_SPACING && n.type != NODE_SAME_LINE &&
            // 这两个容器的 label 不画出来（标签页名 / 菜单名在子节点上）
            n.type != NODE_TABBAR && n.type != NODE_MENU_BAR) {
            issues.push_back(std::string("「") + kNodeTypes[n.type].name + "」的标签为空。");
        }
        if (n.type == NODE_SLIDER && n.sliderMin >= n.sliderMax) {
            issues.push_back("滑动条「" + n.label + "」最小值不小于最大值，拖不动。");
        }
        if (n.type == NODE_COMBO && SplitItems(n).size() < 2) {
            issues.push_back("下拉框「" + n.label + "」至少需要 2 个选项。");
        }
        if (n.type == NODE_COMPOSITE) {
            if (n.children.empty())
                issues.push_back("组合控件「" + n.label + "」是空的，导出会得到一个空函数。");
            std::string fn = "Draw" + CompFuncName(n);
            for (size_t k = 0; k < compNames.size(); ++k)
                if (compNames[k] == fn) {
                    issues.push_back("组合控件函数名「" + fn + "」重复，改一个函数名再导出。");
                    break;
                }
            compNames.push_back(fn);
        }
        if (!n.bindVarName.empty()) {
            const VarDecl* d = FindDecl(decls, n.bindVarName);
            if (!d) {
                issues.push_back("「" + (n.label.empty() ? n.bindVarName : n.label) +
                                 "」绑定的变量 " + n.bindVarName +
                                 " 不在变量表里，导出时会自动补一个同类型变量。");
            } else {
                int want = KindOf(n.type);
                int got = KindFromDecl(d->kind);
                if (want != VK_NONE && !(want == got) &&
                    !((want == VK_INT || want == VK_FLOAT) && (got == VK_INT || got == VK_FLOAT)) &&
                    !(n.type == NODE_WINDOW && got == VK_BOOL)) {
                    issues.push_back("「" + (n.label.empty() ? n.bindVarName : n.label) +
                                     "」控件类型和变量 " + n.bindVarName + " 的类型不匹配。");
                }
            }
        }
        if (KindOf(n.type) != VK_NONE) {
            std::string base = Sanitize(n.varName);
            if (base.empty()) base = TypePrefix(n.type) + std::to_string(n.id);
            for (size_t k = 0; k < names.size(); ++k) {
                if (names[k] == base) {
                    issues.push_back("变量名「" + base + "」重复，导出时会自动加后缀。");
                    break;
                }
            }
            names.push_back(base);
        }
    }
    return issues;
}

// ------------------------- 样式代码 -------------------------
std::string StyleCode(const EditorStyle& st) {
    std::string out;
    out += "ImGuiStyle& style = ImGui::GetStyle();\n";
    out += "style.WindowRounding = " + Num(st.windowRounding) + "f;\n";
    out += "style.FrameRounding  = " + Num(st.frameRounding) + "f;\n";
    out += "style.ChildRounding  = " + Num(st.childRounding) + "f;\n";
    out += "style.TabRounding    = " + Num(st.tabRounding) + "f;\n";
    out += "style.PopupRounding  = " + Num(st.popupRounding) + "f;\n";
    out += "style.ItemSpacing    = ImVec2(" + Num(st.itemSpacingX) + "f, " + Num(st.itemSpacingY) + "f);\n";
    out += "style.WindowPadding  = ImVec2(" + Num(st.windowPaddingX) + "f, " + Num(st.windowPaddingY) + "f);\n";
    out += "style.Colors[ImGuiCol_WindowBg] = ImVec4(" + Num(st.windowBg.x) + "f, " + Num(st.windowBg.y) + "f, " + Num(st.windowBg.z) + "f, 1.00f);\n";
    out += "style.Colors[ImGuiCol_ChildBg]  = ImVec4(" + Num(st.childBg.x) + "f, " + Num(st.childBg.y) + "f, " + Num(st.childBg.z) + "f, 1.00f);\n";
    out += "style.Colors[ImGuiCol_Text]     = ImVec4(" + Num(st.text.x) + "f, " + Num(st.text.y) + "f, " + Num(st.text.z) + "f, 1.00f);\n";
    out += "style.Colors[ImGuiCol_Border]   = ImVec4(" + Num(st.border.x) + "f, " + Num(st.border.y) + "f, " + Num(st.border.z) + "f, 1.00f);\n";
    out += "style.Colors[ImGuiCol_Button]   = ImVec4(" + Num(st.accent.x) + "f, " + Num(st.accent.y) + "f, " + Num(st.accent.z) + "f, 1.00f);\n";
    out += "style.Colors[ImGuiCol_CheckMark] = style.Colors[ImGuiCol_Button];\n";
    return out;
}

// 独立成函数的版本：外部工程里想改主题就改这一处
static std::string ThemeFunction(const EditorStyle& st, const char* indent, bool isStatic = true) {
    std::string p = indent ? indent : "";
    std::string out;
    out += p + "// 主题：编辑器里调好的 ImGuiStyle，套一次即可\n";
    out += p + (isStatic ? "static void ApplyTheme()\n" : "void ApplyTheme()\n");
    out += p + "{\n";
    std::string body = StyleCode(st);
    size_t start = 0;
    while (start < body.size()) {
        size_t nl = body.find('\n', start);
        std::string line = (nl == std::string::npos) ? body.substr(start) : body.substr(start, nl - start);
        if (!line.empty()) out += p + "    " + line + "\n";
        if (nl == std::string::npos) break;
        start = nl + 1;
    }
    out += p + "}\n";
    return out;
}

// 把多行样式代码按 indent 缩进后拼进去
static void AppendStyled(std::string& out, const EditorStyle* st, int indent) {
    if (!st) return;
    std::string p;
    for (int i = 0; i < indent; ++i) p += "    ";
    std::string code = StyleCode(*st);
    // 按行加前缀
    size_t start = 0;
    std::vector<std::string> lines;
    while (start < code.size()) {
        size_t nl = code.find('\n', start);
        if (nl == std::string::npos) { lines.push_back(code.substr(start)); break; }
        lines.push_back(code.substr(start, nl - start));
        start = nl + 1;
    }
    for (size_t i = 0; i < lines.size(); ++i) {
        out += p + lines[i] + "\n";
    }
}

// ------------------------- 片段 -------------------------
std::string Snippet(const std::vector<Node>& roots, const EditorStyle* st,
                    const std::vector<VarDecl>* decls) {
    std::vector<Var> vars;
    int counter = 1;
    CollectVars(roots, vars, &counter, decls);

    std::string out;
    out += "// ============================================================\n";
    out += "// ImGui 菜单代码片段（由 ImGui 原生可视化编辑器生成）\n";
    out += "// 依赖库：Dear ImGui\n";
    out += "// ============================================================\n";
    out += "#include <imgui.h>\n";
    out += "#include <cstdint>   // Image/ImageButton 里的纹理 id 强转要用\n\n";
    AppendComboArrays(out, vars);
    AppendStruct(out, vars, "MenuState", "");
    out += "static MenuState g;\n\n";
    {
        std::vector<const Node*> comps;
        CollectComposites(roots, comps);
        EmitCompositeBlock(out, comps, vars, false);
    }
    if (st) {
        out += ThemeFunction(*st, "");
        out += "\n";
    }
    out += "void DrawMenu() {\n";
    if (st) {
        out += "    // 样式只套一次\n";
        out += "    static bool themed = false;\n";
        out += "    if (!themed) { themed = true; ApplyTheme(); }\n\n";
    }
    AppendDrawBody(out, roots, vars, "g");
    out += "}\n";
    return out;
}

// ------------------------- 完整示例 -------------------------
std::string FullDemo(const std::vector<Node>& roots, const EditorStyle* st,
                     const std::vector<VarDecl>* decls) {
    std::vector<Var> vars;
    int counter = 1;
    CollectVars(roots, vars, &counter, decls);

    std::string out;
    out += "// ============================================================\n";
    out += "// ImGui 菜单完整示例（由 ImGui 原生可视化编辑器生成）\n";
    out += "// 依赖：Dear ImGui + imgui_impl_glfw + imgui_impl_opengl3 + GLFW3\n";
    out += "// g++ imgui_menu_demo.cpp imgui.cpp imgui_draw.cpp imgui_widgets.cpp \\\n";
    out += "//     imgui_tables.cpp backends/imgui_impl_glfw.cpp \\\n";
    out += "//     backends/imgui_impl_opengl3.cpp -lglfw -lGL -ldl -o demo\n";
    out += "// ============================================================\n";
    out += "#include <stdio.h>\n";
    out += "#include \"imgui.h\"\n";
    out += "#include \"imgui_impl_glfw.h\"\n";
    out += "#include \"imgui_impl_opengl3.h\"\n";
    out += "#include <GLFW/glfw3.h>\n";
    out += "#include <GL/gl.h>\n";
    out += "#include <cstdint>\n\n";
    AppendComboArrays(out, vars);
    AppendStruct(out, vars, "MenuState", "");
    out += "static MenuState g;\n\n";
    {
        std::vector<const Node*> comps;
        CollectComposites(roots, comps);
        EmitCompositeBlock(out, comps, vars, false);
    }
    if (st) {
        out += ThemeFunction(*st, "");
        out += "\n";
    }
    out += "void DrawMenu() {\n";
    if (st) {
        out += "    // 样式只套一次\n";
        out += "    static bool themed = false;\n";
        out += "    if (!themed) { themed = true; ApplyTheme(); }\n\n";
    }
    AppendDrawBody(out, roots, vars, "g");
    out += "}\n";
    out += BuildDemoMain();
    return out;
}

// ------------------------- 模块化 -------------------------
std::string ModuleHeader(const std::vector<Node>& roots, const std::vector<VarDecl>* decls,
                         const EditorStyle* st) {
    std::vector<Var> vars;
    int counter = 1;
    CollectVars(roots, vars, &counter, decls);

    std::string out;
    out += "// ============================================================\n";
    out += "// imgui_menu.h（由 ImGui 原生可视化编辑器生成）\n";
    out += "// 用法：与 imgui_menu.cpp 一起加入工程，每帧调用 ImGuiMenu::Draw(ImGuiMenu::g_state)\n";
    out += "// ============================================================\n";
    out += "#pragma once\n";
    out += "#include <imgui.h>\n";
    out += "#include <cstdint>\n\n";
    out += "namespace ImGuiMenu {\n\n";
    AppendStruct(out, vars, "State", "    ");
    {
        std::vector<const Node*> comps;
        CollectComposites(roots, comps);
        for (size_t i = 0; i < comps.size(); ++i)
            out += "void Draw" + CompFuncName(*comps[i]) + "(State& s);\n";
    }
    out += "void Draw(State& s);\n";
    if (st) out += "\n// 套用编辑器里调好的主题（实现在 .cpp 里）\nvoid ApplyTheme();\n";
    out += "\n";
    out += "extern State g_state;\n\n";
    out += "} // namespace ImGuiMenu\n";
    return out;
}

std::string ModuleSource(const std::vector<Node>& roots, const std::vector<VarDecl>* decls,
                         const EditorStyle* st) {
    std::vector<Var> vars;
    int counter = 1;
    CollectVars(roots, vars, &counter, decls);

    std::string out;
    out += "// ============================================================\n";
    out += "// imgui_menu.cpp（由 ImGui 原生可视化编辑器生成）\n";
    out += "// ============================================================\n";
    out += "#include \"imgui_menu.h\"\n\n";
    out += "namespace ImGuiMenu {\n\n";
    AppendComboArrays(out, vars);
    out += "State g_state;\n\n";
    {
        std::vector<const Node*> comps;
        CollectComposites(roots, comps);
        EmitCompositeBlock(out, comps, vars, true);
    }
    if (st) {
        out += ThemeFunction(*st, "", false);
        out += "\n";
    }
    out += "void Draw(State& s) {\n";
    if (st) {
        out += "    static bool themed = false;\n";
        out += "    if (!themed) { themed = true; ApplyTheme(); }\n";
    }
    AppendDrawBody(out, roots, vars, "s");
    out += "}\n\n";
    out += "} // namespace ImGuiMenu\n";
    return out;
}

}  // namespace codegen
