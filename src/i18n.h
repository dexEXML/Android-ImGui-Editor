// i18n.h —— 界面语言：中文 / English
// 设计取向：只翻「外围界面」（工具栏、面板标题、按钮），节点库名与导出代码保持原样；
// 查不到的词条直接回落中文，宁可半中半英也不要出现空白按钮。
#pragma once

void SetUiEnglish(bool en);
bool UiEnglish();
const char* T(const char* zh);            // 中文 → 当前语言
const char* NodeName(int nodeType);       // 节点类型显示名（随语言切换）
#include <string>
std::string AllUiChars();                 // 词表 + 节点名的全部字符（字体图集用）
