#include "i18n.h"
#include "editor.h"

#include <cstring>

static bool g_en = false;

void SetUiEnglish(bool en) { g_en = en; }
bool UiEnglish() { return g_en; }

namespace {
struct Pair {
    const char* zh;
    const char* en;
};

// 只收「界面壳」上的文案：按钮、标签、面板标题、提示
const Pair kTable[] = {
    {"文件", "File"},
    {"插入", "Insert"},
    {"资源", "Assets"},
    {"视图", "View"},
    {"编辑", "Edit"},
    {"多选模式", "Multi-select"},
    {"界面模板", "Templates"},
    {"变量监视", "Watch"},
    {"性能统计", "Stats"},
    {"复制日志", "Copy log"},
    {"画布", "Canvas"},
    {"新建", "New"},
    {"保存", "Save"},
    {"加载", "Load"},
    {"导出 C++", "Export C++"},
    {"撤销", "Undo"},
    {"重做", "Redo"},
    {"• 试玩中", "• Playing"},
    {"• 编辑中", "• Editing"},
    {"预览", "Preview"},
    {"已保存", "Saved"},
    {"未保存改动", "Unsaved"},
    {"输入法 · 系统", "IME · System"},
    {"输入法 · 内置", "IME · Built-in"},
    {"样式", "Style"},
    {"字体", "Font"},
    {"导入", "Import"},
    {"素材", "Assets"},
    {"模板", "Templates"},
    {"动画", "Anim"},
    {"动画 ✓", "Anim ✓"},
    {"动画演示", "Animation demo"},
    {"封装", "Wrap"},
    {"封装为组合控件", "Wrap as composite"},
    {"解散组合", "Unwrap"},
    {"垂直", "Vertical"},
    {"水平", "Horizontal"},
    {"网格", "Grid"},
    {"统计", "Stats"},
    {"统计 ✓", "Stats ✓"},
    {"控件", "Widgets"},
    {"容器", "Containers"},
    {"帧率", "FPS"},
    {"最大嵌套", "Max depth"},
    {"多选", "Multi"},
    {"场景", "Scenes"},
    {"日志", "Log"},
    {"组件", "Widgets"},
    {"层级", "Tree"},
    {"搜索组件…", "Search widgets…"},
    {"清除筛选", "Clear"},
    {"点一下加到画布", "Tap to add"},
    {"选中容器 → 加进容器里", "Select a container first"},
    {"没有匹配的组件", "No widget matches"},
    {"真实 ImGui 渲染", "Real ImGui render"},
    {"试玩", "Play"},
    {"编辑", "Edit"},
    {"检查器", "Inspector"},
    {"检查器 ✓", "Inspector ✓"},
    {"监视", "Watch"},
    {"监视 ✓", "Watch ✓"},
    {"复位", "Reset"},
    {"未选中控件", "Nothing selected"},
    {"已选", "Selected"},
    {"批量复制", "Duplicate all"},
    {"批量删除", "Delete all"},
    {"退出多选", "Exit multi"},
    {"对齐与布局", "Align & layout"},
    {"等宽", "Same W"},
    {"等高", "Same H"},
    {"同尺寸", "Same size"},
    {"水平居中", "Center H"},
    {"垂直居中", "Center V"},
    {"等距分布", "Distribute"},
    {"网格对齐", "Grid snap"},
    {"网格", "Grid"},
    {"居中", "Center"},
    {"复制", "Copy"},
    {"删除", "Delete"},
    {"上移", "Up"},
    {"下移", "Down"},
    {"标签", "Label"},
    {"变量名", "Var name"},
    {"变量表", "Variables"},
    {"变量", "Vars"},
    {"变量监视", "Var watch"},
    {"场景管理", "Scenes"},
    {"素材管理", "Assets"},
    {"导入图片", "Import image"},
    {"＋ 导入图片", "+ Image"},
    {"跟随界面", "Follow"},
    {"应用到画布", "Apply"},
    {"应用并试玩", "Apply & Play"},
    {"C++ 代码", "C++ Code"},
    {"刷新", "Refresh"},
    {"指给选中", "Assign"},
    {"完成", "Done"},
    {"取消", "Cancel"},
    {"清空", "Clear"},
    {"文字", "Text"},
    {"恢复默认（深色）", "Reset (dark)"},
    {"主题预设", "Theme presets"},
    {"深色", "Dark"},
    {"浅色", "Light"},
    {"经典", "Classic"},
    {"圆润", "Soft"},
    {"高对比", "Contrast"},
    {"圆角", "Rounding"},
    {"间距", "Spacing"},
    {"配色", "Colors"},
    {"窗口底色", "Window bg"},
    {"子区域底色", "Child bg"},
    {"边框", "Border"},
    {"强调色", "Accent"},
    {"状态变量名 · 只保留字母数字下划线", "State var · letters/digits/_"},
    {"绑定后在变量表里统一改初值", "Initial value lives in the variable table"},
    {"批量绑定变量（只绑类型相符的）", "Bind a variable (type-matched only)"},
    {"选一个变量…", "Pick a variable…"},
    {"至少保留一个场景", "Keep at least one scene"},
    {"＋ 新建空白场景", "+ Empty scene"},
    {"改名", "Rename"},
    {"当前", "current"},
    {"应用", "Apply"},
    {"存入", "Store"},
    {"我的样式（存在工程目录，换机不带）", "My presets (stored in project dir)"},
    {"不绑定 · 自动命名", "(auto name)"},
    {"（不绑定 · 自动命名）", "(auto name)"},
};

// 节点库英文名，顺序必须和 enum NodeType 一致
const char* kNodeNamesEn[NODE_TYPE_COUNT] = {
    "Window", "Text", "ColoredText", "Bullet", "Button", "Checkbox",
    "Slider", "InputText", "Combo", "ColorEdit3", "Separator", "Spacing",
    "SameLine", "Header", "Indent", "DragFloat", "InputInt", "Radio",
    "Table", "Tree", "TabBar", "ProgressBar", "TextWrapped", "InputFloat",
    "SliderInt", "DragInt", "Selectable", "ListBox", "PlotLines", "Child",
    "Group", "TextDisabled", "LabelText", "Image", "ImageButton", "ArrowButton",
    "InvisibleButton", "ColorButton", "CheckboxFlags", "MenuBar", "Menu", "MenuItem",
    "InputTextML", "InputTextHint", "Num2", "Num3", "Num4", "SliderAngle",
    "Code", "Dummy", "NewLine", "AlignText", "Composite",
};
}  // namespace

// 把词表里中英两份文案全拼起来：字体图集按它烘字形，新词条不用手工补白名单
std::string AllUiChars() {
    std::string out;
    for (size_t i = 0; i < sizeof(kTable) / sizeof(kTable[0]); ++i) {
        out += kTable[i].zh;
        out += kTable[i].en;
    }
    for (int t = 0; t < NODE_TYPE_COUNT; ++t) {
        out += kNodeTypes[t].name;
        out += kNodeTypes[t].api;
        out += kNodeNamesEn[t];
    }
    return out;
}

const char* T(const char* zh) {
    if (!zh) return "";
    if (!g_en) return zh;
    for (size_t i = 0; i < sizeof(kTable) / sizeof(kTable[0]); ++i) {
        if (std::strcmp(kTable[i].zh, zh) == 0) return kTable[i].en;
    }
    return zh;   // 查不到就保持中文，绝不出现空字符串
}

const char* NodeName(int nodeType) {
    if (!g_en) {
        if (nodeType < 0 || nodeType >= NODE_TYPE_COUNT) return "?";
        return kNodeTypes[nodeType].name;
    }
    if (nodeType < 0 || nodeType >= NODE_TYPE_COUNT) return "?";
    return kNodeNamesEn[nodeType];
}
