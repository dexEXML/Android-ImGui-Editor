// main.cpp —— NativeActivity 入口：EGL + ImGui 主上下文 + 编辑器主循环
#include "editor.h"
#include "diag.h"

#include "imgui.h"
#include "imgui_impl_android.h"
#include "imgui_impl_opengl3.h"

#include <android/log.h>
#include <android_native_app_glue.h>
#include <jni.h>
#include <EGL/egl.h>
#include <GLES3/gl3.h>

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>
#include <unistd.h>

#define LOG_TAG "ImGuiEditor"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

static EGLDisplay g_EglDisplay = EGL_NO_DISPLAY;
static EGLSurface g_EglSurface = EGL_NO_SURFACE;
static EGLContext g_EglContext = EGL_NO_CONTEXT;
static struct android_app* g_App = nullptr;
static bool g_Initialized = false;

static Editor g_Editor;

// ======================= Java 输入桥：系统输入法 → native =======================
// Java 壳 EditorActivity 里放了一个透明的 EditText 当输入代理。这里缓存 JavaVM、
// Activity 的全局引用和方法 id。所有调用都发生在渲染线程（不是 UI 线程），
// Java 方法内部自己 runOnUiThread，所以是安全的。
static JavaVM* g_VM = nullptr;
static JNIEnv* g_JNIEnv = nullptr;
static jobject g_JActivity = nullptr;
static bool g_JReady = false;

bool JavaInputAvailable() { return g_JReady; }

void JavaInputOpen(const char* initial, bool isIdentifier) {
    if (!g_JReady) return;
    JNIEnv* env = g_JNIEnv;
    jstring s = env->NewStringUTF(initial ? initial : "");
    jclass cls = env->GetObjectClass(g_JActivity);
    jmethodID mid = env->GetMethodID(cls, "bridgeOpen", "(Ljava/lang/String;Z)V");
    if (mid)
        env->CallVoidMethod(g_JActivity, mid, s,
                            (jboolean)(isIdentifier ? JNI_TRUE : JNI_FALSE));
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(s);
}

std::string JavaInputPaste() {
    std::string out;
    if (!g_JReady) return out;
    JNIEnv* env = g_JNIEnv;
    jclass cls = env->GetObjectClass(g_JActivity);
    jmethodID mid = env->GetMethodID(cls, "bridgePaste", "()Ljava/lang/String;");
    if (mid) {
        jstring s = (jstring)env->CallObjectMethod(g_JActivity, mid);
        if (s) {
            const char* p = env->GetStringUTFChars(s, nullptr);
            if (p) {
                out.assign(p);
                env->ReleaseStringUTFChars(s, p);
            }
            env->DeleteLocalRef(s);
        }
    }
    env->DeleteLocalRef(cls);
    return out;
}

void JavaInputCopy(const char* text) {
    if (!g_JReady) return;
    JNIEnv* env = g_JNIEnv;
    jstring s = env->NewStringUTF(text ? text : "");
    jclass cls = env->GetObjectClass(g_JActivity);
    jmethodID mid = env->GetMethodID(cls, "bridgeCopy", "(Ljava/lang/String;)V");
    if (mid) env->CallVoidMethod(g_JActivity, mid, s);
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(s);
}

void JavaInputSetText(const char* text) {
    if (!g_JReady) return;
    JNIEnv* env = g_JNIEnv;
    jstring s = env->NewStringUTF(text ? text : "");
    jclass cls = env->GetObjectClass(g_JActivity);
    jmethodID mid = env->GetMethodID(cls, "bridgeSetText", "(Ljava/lang/String;)V");
    if (mid) env->CallVoidMethod(g_JActivity, mid, s);
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(s);
}

void JavaInputClose(bool commit) {
    if (!g_JReady) return;
    JNIEnv* env = g_JNIEnv;
    jclass cls = env->GetObjectClass(g_JActivity);
    jmethodID mid = env->GetMethodID(cls, "bridgeClose", "(Z)V");
    if (mid) env->CallVoidMethod(g_JActivity, mid, (jboolean)(commit ? JNI_TRUE : JNI_FALSE));
    env->DeleteLocalRef(cls);
}

bool JavaInputTakeCommit() {
    if (!g_JReady) return false;
    JNIEnv* env = g_JNIEnv;
    jclass cls = env->GetObjectClass(g_JActivity);
    jmethodID mid = env->GetMethodID(cls, "bridgeTakeCommit", "()Z");
    bool v = mid && env->CallBooleanMethod(g_JActivity, mid) == JNI_TRUE;
    env->DeleteLocalRef(cls);
    return v;
}

std::string JavaInputLive() {
    std::string out;
    if (!g_JReady) return out;
    JNIEnv* env = g_JNIEnv;
    jclass cls = env->GetObjectClass(g_JActivity);
    jmethodID mid = env->GetMethodID(cls, "bridgeGetLive", "()Ljava/lang/String;");
    if (mid) {
        jstring s = (jstring)env->CallObjectMethod(g_JActivity, mid);
        if (s) {
            const char* p = env->GetStringUTFChars(s, nullptr);
            if (p) {
                out.assign(p);
                env->ReleaseStringUTFChars(s, p);
            }
            env->DeleteLocalRef(s);
        }
    }
    env->DeleteLocalRef(cls);
    return out;
}

// ---- 代码编辑器覆盖层（整屏 EditText） ----
void JavaCodeOpen(const char* text) {
    if (!g_JReady) return;
    JNIEnv* env = g_JNIEnv;
    jstring s = env->NewStringUTF(text ? text : "");
    jclass cls = env->GetObjectClass(g_JActivity);
    jmethodID mid = env->GetMethodID(cls, "bridgeCodeOpen", "(Ljava/lang/String;)V");
    if (mid) env->CallVoidMethod(g_JActivity, mid, s);
    env->DeleteLocalRef(cls);
    env->DeleteLocalRef(s);
}

bool JavaCodeTakeDone() {
    if (!g_JReady) return false;
    JNIEnv* env = g_JNIEnv;
    jclass cls = env->GetObjectClass(g_JActivity);
    jmethodID mid = env->GetMethodID(cls, "bridgeCodeDone", "()Z");
    bool v = mid && env->CallBooleanMethod(g_JActivity, mid) == JNI_TRUE;
    env->DeleteLocalRef(cls);
    return v;
}

std::string JavaCodeText() {
    std::string out;
    if (!g_JReady) return out;
    JNIEnv* env = g_JNIEnv;
    jclass cls = env->GetObjectClass(g_JActivity);
    jmethodID mid = env->GetMethodID(cls, "bridgeCodeText", "()Ljava/lang/String;");
    if (mid) {
        jstring s = (jstring)env->CallObjectMethod(g_JActivity, mid);
        if (s) {
            const char* p = env->GetStringUTFChars(s, nullptr);
            if (p) {
                out.assign(p);
                env->ReleaseStringUTFChars(s, p);
            }
            env->DeleteLocalRef(s);
        }
    }
    env->DeleteLocalRef(cls);
    return out;
}

void JavaCodeHide() {
    if (!g_JReady) return;
    JNIEnv* env = g_JNIEnv;
    jclass cls = env->GetObjectClass(g_JActivity);
    jmethodID mid = env->GetMethodID(cls, "bridgeCodeHide", "()V");
    if (mid) env->CallVoidMethod(g_JActivity, mid);
    env->DeleteLocalRef(cls);
}

// 初始化：绑定 JavaVM、Activity，并验证方法存在（不存在说明装的是旧包）
static void InitJavaBridge(struct android_app* app) {
    if (g_JReady) return;
    if (!app || !app->activity || !app->activity->clazz || !app->activity->vm) {
        LOGE("Java 输入桥：没有 activity，跳过");
        return;
    }
    g_VM = app->activity->vm;
    JNIEnv* env = nullptr;
    if (g_VM->AttachCurrentThread(&env, nullptr) != JNI_OK) {
        LOGE("Java 输入桥：AttachCurrentThread 失败");
        return;
    }
    g_JNIEnv = env;

    jclass cls = env->GetObjectClass(app->activity->clazz);
    // 方法签名随便挑一个探测即可，四个都查一遍更保险
    jmethodID mOpen = env->GetMethodID(cls, "bridgeOpen", "(Ljava/lang/String;Z)V");
    jmethodID mClose = env->GetMethodID(cls, "bridgeClose", "(Z)V");
    jmethodID mGet = env->GetMethodID(cls, "bridgeGetLive", "()Ljava/lang/String;");
    jmethodID mTake = env->GetMethodID(cls, "bridgeTakeCommit", "()Z");
    jmethodID mPaste = env->GetMethodID(cls, "bridgePaste", "()Ljava/lang/String;");
    jmethodID mCopy = env->GetMethodID(cls, "bridgeCopy", "(Ljava/lang/String;)V");
    jmethodID mSet = env->GetMethodID(cls, "bridgeSetText", "(Ljava/lang/String;)V");
    (void)mPaste; (void)mCopy; (void)mSet;
    env->DeleteLocalRef(cls);

    if (mOpen && mClose && mGet && mTake) {
        g_JActivity = env->NewGlobalRef(app->activity->clazz);
        g_JReady = true;
        LOGI("系统输入桥就绪（可以用手机输入法打中文）");
    } else {
        LOGE("Java 输入桥：方法缺失，回落内置键盘");
    }
}

static float g_savedFontPx = 26.0f;
static float g_savedUiScale = 1.0f;

// ======================= 字形覆盖：只烘「真的会显示的字符」 =======================
// ImGui 1.91.5 是静态字形图集，没有运行时补字形的能力。只挂
// GetGlyphRangesChineseSimplifiedCommon()（2500 个常用字）时，用户一打「喆」「犇」「昇」
// 就是方块或问号。做法：常用字打底 + 把项目里实际出现的字全部显式烘进去；
// 一旦发现缺字，攒一小会儿再重建一次图集（重建是全量的，能不重建就不重建）。
static std::string g_glyphExtra;              // 常用字之外还要烘的字
static std::string g_customFontPath;          // 用户自选的字体文件，空 = 系统字体
static std::string g_activeFontPath;          // 真正加载成功的那个（给 UI 看）
static unsigned char g_glyphCovered[8192];    // 65536 个 BMP 码点的覆盖位图
static bool g_fontDirty = false;
static double g_fontDirtyAt = 0.0;
static int g_fontRebuilds = 0;
static std::string g_fontUnsupported;   // 字体文件里根本没有这些字形（跟「没请求」不是一回事）
static bool g_customFontHasCJK = true;  // 自选字体到底有没有汉字

static void MarkGlyphCovered(uint32_t cp) {
    if (cp < 65536) g_glyphCovered[cp >> 3] |= (unsigned char)(1u << (cp & 7));
}
static bool GlyphIsCovered(uint32_t cp) {
    if (cp >= 65536) return false;
    return ((g_glyphCovered[cp >> 3] >> (cp & 7)) & 1) != 0;
}
static size_t Utf8Decode(const std::string& s, size_t i, uint32_t* cp) {
    if (i >= s.size()) { *cp = 0; return i; }
    unsigned char c = (unsigned char)s[i];
    if (c < 0x80) { *cp = c; return i + 1; }
    int n = 1;
    uint32_t v = c;
    if ((c >> 5) == 0x06) { n = 2; v = c & 0x1F; }
    else if ((c >> 4) == 0x0E) { n = 3; v = c & 0x0F; }
    else if ((c >> 3) == 0x1E) { n = 4; v = c & 0x07; }
    else { *cp = c; return i + 1; }
    for (int k = 1; k < n && i + (size_t)k < s.size(); ++k)
        v = (v << 6) | ((unsigned char)s[i + k] & 0x3F);
    *cp = v;
    return i + n;
}

static int CountCovered() {
    int n = 0;
    for (int i = 0; i < 8192; ++i) {
        unsigned char b = g_glyphCovered[i];
        while (b) { n += (b & 1); b >>= 1; }
    }
    return n;
}

// ============================ 中文字体 ============================
static void RebuildFont();
static void SaveFontPref(const std::string& path);   // 定义在后面（自选字体那一段）

void LoadEditorFont(ImGuiIO& io, int fontPx) {
    static const char* kCandidates[] = {
        "/system/fonts/NotoSansCJKsc-Regular.otf",
        "/system/fonts/NotoSansSC-Regular.otf",
        "/system/fonts/NotoSansSC-VF.otf",
        "/system/fonts/NotoSansCJK-Regular.ttc",
        "/system/fonts/DroidSansFallback.ttf",
        "/system/fonts/NotoSansCJKjp-Regular.otf",
        "/system/fonts/NotoSerifCJK-Regular.ttc",
    };
    const int count = (int)(sizeof(kCandidates) / sizeof(kCandidates[0]));

    ImFontConfig cfg;
    // 中文用 1 倍超采样：2 倍会让图集膨胀 4 倍，手机上可能撑爆 GL_MAX_TEXTURE_SIZE
    cfg.OversampleH = 1;
    cfg.OversampleV = 1;
    cfg.PixelSnapH = true;
    cfg.FontNo = 0;
    cfg.GlyphOffset = ImVec2(0, 0);

    // 常用字 + 项目里的字，合起来才是这一版真正要烘的字集
    ImFontGlyphRangesBuilder builder;
    builder.AddRanges(io.Fonts->GetGlyphRangesDefault());
    builder.AddRanges(io.Fonts->GetGlyphRangesChineseSimplifiedCommon());
    if (!g_glyphExtra.empty()) builder.AddText(g_glyphExtra.c_str());
    static ImVector<ImWchar> s_ranges;
    builder.BuildRanges(&s_ranges);

    ImFont* font = nullptr;

    // 1) 用户自选的字体优先
    if (!g_customFontPath.empty() && access(g_customFontPath.c_str(), R_OK) == 0) {
        font = io.Fonts->AddFontFromFileTTF(g_customFontPath.c_str(), (float)fontPx, &cfg,
                                           s_ranges.Data);
        if (font) {
            g_activeFontPath = g_customFontPath;
            LOGI("自选字体已加载：%s @ %dpx", g_customFontPath.c_str(), fontPx);
        } else {
            LOGE("自选字体解析失败，回落系统字体：%s", g_customFontPath.c_str());
        }
    }

    // 2) 系统字体候选链
    if (!font) {
        for (int i = 0; i < count; ++i) {
            if (access(kCandidates[i], R_OK) != 0) continue;
            font = io.Fonts->AddFontFromFileTTF(kCandidates[i], (float)fontPx, &cfg, s_ranges.Data);
            if (font) {
                g_activeFontPath = kCandidates[i];
                LOGI("字体已加载：%s @ %dpx", kCandidates[i], fontPx);
                break;
            }
        }
    }

    // 3) 都没有：内置字体（没有中文，屏幕上会是方块，但至少不黑）
    if (!font) {
        ImFontConfig def;
        def.SizePixels = (float)fontPx;
        io.Fonts->AddFontDefault(&def);
        g_activeFontPath.clear();
        LOGI("系统中文字体未找到，回落默认字体（中文可能显示为方块）");
    }

    // 重新算覆盖位图：种子是常用字范围 + 额外字
    memset(g_glyphCovered, 0, sizeof(g_glyphCovered));
    {
        const ImWchar* r = io.Fonts->GetGlyphRangesDefault();
        for (int i = 0; r && r[i] != 0; i += 2) {
            unsigned a = r[i], b = r[i + 1] ? r[i + 1] : r[i];
            for (uint32_t c = a; c <= b && c < 65536; ++c) MarkGlyphCovered(c);
        }
        r = io.Fonts->GetGlyphRangesChineseSimplifiedCommon();
        for (int i = 0; r && r[i] != 0; i += 2) {
            unsigned a = r[i], b = r[i + 1] ? r[i + 1] : r[i];
            for (uint32_t c = a; c <= b && c < 65536; ++c) MarkGlyphCovered(c);
        }
    }
    for (size_t i = 0; i < g_glyphExtra.size(); ) {
        uint32_t cp = 0;
        i = Utf8Decode(g_glyphExtra, i, &cp);
        MarkGlyphCovered(cp);
    }
}

// 图集建好以后，用真实字体对象核一遍：请求了字形 ≠ 字体里有这个字形。
// 选了英文字体来看中文，就会在这里被发现
static void ValidateGlyphs(ImGuiIO& io) {
    g_fontUnsupported.clear();
    if (io.Fonts->Fonts.empty()) { g_customFontHasCJK = true; return; }
    ImFont* f = io.Fonts->Fonts[0];
    for (size_t i = 0; i < g_glyphExtra.size(); ) {
        uint32_t cp = 0;
        size_t nxt = Utf8Decode(g_glyphExtra, i, &cp);
        const ImFontGlyph* gl = (cp < 65536) ? f->FindGlyph((ImWchar)cp) : nullptr;
        if (!gl || gl->AdvanceX <= 0.0f) {
            std::string one = g_glyphExtra.substr(i, nxt - i);
            if (g_fontUnsupported.find(one) == std::string::npos) g_fontUnsupported += one;
        }
        i = nxt;
    }

    // 哨兵字：自选字体连这些都画不出来，就当它不支持中文，直接换回系统字体
    static const char* kProbe = "中文测试标签按钮确定取消设置";
    int have = 0, total = 0;
    if (!g_customFontPath.empty()) {
        for (size_t i = 0; i < strlen(kProbe); ) {
            uint32_t cp = 0;
            i = Utf8Decode(std::string(kProbe), i, &cp);
            const ImFontGlyph* gl = (cp < 65536) ? f->FindGlyph((ImWchar)cp) : nullptr;
            ++total;
            if (gl && gl->AdvanceX > 0.0f) ++have;
        }
        g_customFontHasCJK = (total > 0) && (have * 2 > total);
    } else {
        g_customFontHasCJK = true;
    }
}

// 构建字形图集，并保证图集不超过 2048（手机上 4096x4096 的 RGBA 纹理是 64MB，
// 部分机型直接分配失败 → 所有文字消失，看起来就像「白屏/黑屏」）
static void BuildFontSafely(ImGuiIO& io, int fontPx) {
    for (int attempt = 0; attempt < 4; ++attempt) {
        io.Fonts->Clear();
        LoadEditorFont(io, fontPx);
        if (!io.Fonts->Build()) {
            LOGE("字体图集构建失败（%dpx），降字号重试", fontPx);
            fontPx = fontPx * 2 / 3;
            continue;
        }
        LOGI("字体图集 %dx%d（字号 %dpx，覆盖 %d 字）", io.Fonts->TexWidth, io.Fonts->TexHeight,
             fontPx, CountCovered());
        ValidateGlyphs(io);
        if (io.Fonts->TexWidth <= 2048 && io.Fonts->TexHeight <= 2048) return;
        LOGI("图集超过 2048，缩小字号重试");
        fontPx = fontPx * 2 / 3;
        if (fontPx < 16) return;
    }
    // 最后兜底：宁可回到只有 ASCII + 常用字，也不能一个字都画不出来
    io.Fonts->Clear();
    ImFontConfig def;
    def.SizePixels = (float)g_savedFontPx;
    io.Fonts->AddFontDefault(&def);
    io.Fonts->Build();
    LOGE("字形图集全部尝试失败，回落内置字体");
}

// 建图集 + 自选字体不含中文就自动回退
static void BuildFontWithGuard(ImGuiIO& io, int fontPx) {
    BuildFontSafely(io, fontPx);
    if (!g_customFontPath.empty() && !g_customFontHasCJK) {
        LOGE("自选字体不含中文字形，回退系统字体：%s", g_customFontPath.c_str());
        g_customFontPath.clear();
        SaveFontPref("");
        BuildFontSafely(io, fontPx);
        g_Editor.NotifyFontChanged("这个字体没有中文字形，已换回系统字体");
    }
}

// 重建图集并重新上传纹理。调用点在 NewFrame 之前，所以字体的旧指针不会有人再用
static void RebuildFont() {
    if (!g_Initialized) return;
    ImGuiIO& io = ImGui::GetIO();
    BuildFontWithGuard(io, (int)g_savedFontPx);
    ImGui_ImplOpenGL3_CreateFontsTexture();
    ++g_fontRebuilds;
    LOGI("字形图集已重建 #%d：%dx%d TexID=%llu", g_fontRebuilds, io.Fonts->TexWidth,
         io.Fonts->TexHeight, (unsigned long long)(intptr_t)io.Fonts->TexID);
}

// ======================= 对 UI 暴露的字体状态 / 操作 =======================
std::string FontStatusLine() {
    ImGuiIO& io = ImGui::GetIO();
    char buf[512];
    std::string font = g_activeFontPath.empty() ? std::string("(未加载)") + "内置字体"
                     : (!g_customFontPath.empty() && g_activeFontPath == g_customFontPath
                        ? "自选：" + g_activeFontPath
                        : "系统：" + g_activeFontPath);
    snprintf(buf, sizeof(buf),
             "字体：%s\n字号 %dpx · 图集 %dx%d · 已烘 %d 个字符 · 重建 %d 次",
             font.c_str(), (int)g_savedFontPx, io.Fonts->TexWidth, io.Fonts->TexHeight,
             CountCovered(), g_fontRebuilds);
    std::string out = buf;
    if (!g_fontUnsupported.empty()) {
        int n = 0;
        std::string sample;
        for (size_t i = 0; i < g_fontUnsupported.size(); ) {
            uint32_t cp = 0;
            size_t nxt = Utf8Decode(g_fontUnsupported, i, &cp);
            ++n;
            if (n <= 12) sample += g_fontUnsupported.substr(i, nxt - i);
            i = nxt;
        }
        out += "\n字体文件里缺 " + std::to_string(n) + " 个字形（这几个会变方块）：" + sample;
    }
    return out;
}

int FontMissingCount(const std::string& text) {
    int n = 0;
    for (size_t i = 0; i < text.size(); ) {
        uint32_t cp = 0;
        size_t nxt = Utf8Decode(text, i, &cp);
        if (!GlyphIsCovered(cp) && cp != '\n' && cp != '\r' && cp != '\t') ++n;
        i = nxt;
    }
    return n;
}

std::string FontMissingSample(const std::string& text, int maxCount) {
    std::string out;
    int n = 0;
    for (size_t i = 0; i < text.size() && n < maxCount; ) {
        uint32_t cp = 0;
        size_t nxt = Utf8Decode(text, i, &cp);
        if (!GlyphIsCovered(cp) && cp != '\n' && cp != '\r' && cp != '\t') {
            if (out.find(text.substr(i, nxt - i)) == std::string::npos)
                out += text.substr(i, nxt - i);
            ++n;
        }
        i = nxt;
    }
    return out;
}

void RequestFontRebuild() {
    g_fontDirty = true;
    g_fontDirtyAt = ImGui::GetTime() - 0.6;   // 立刻到期
}

// 把一段文本里缺的字并进「额外字集」，攒够 0.6 秒没新缺字再重建一次图集。
// 逐字打 10 个生僻字只重建 1 次，而不是 10 次。
static void NoteMissingGlyphs(const std::string& text) {
    bool changed = false;
    for (size_t i = 0; i < text.size(); ) {
        uint32_t cp = 0;
        size_t nxt = Utf8Decode(text, i, &cp);
        if (!GlyphIsCovered(cp) && cp != '\n' && cp != '\r' && cp != '\t' && cp != 0x20) {
            std::string one = text.substr(i, nxt - i);
            if (g_glyphExtra.find(one) == std::string::npos) {
                g_glyphExtra += one;
                changed = true;
            }
        }
        i = nxt;
    }
    if (changed) {
        g_fontDirty = true;
        g_fontDirtyAt = ImGui::GetTime();
    }
}

// ======================= 自选字体：路径持久化 + 文件选择器 =======================
static std::string FontPrefPath() {
    std::string dir = g_Editor.workDir();
    if (dir.empty()) return std::string();
    return dir + "/fontpath.txt";
}

static std::string LoadFontPref() {
    std::string p = FontPrefPath();
    if (p.empty()) return std::string();
    std::ifstream f(p.c_str());
    std::string line;
    if (!std::getline(f, line)) return std::string();
    while (!line.empty() && (line[line.size() - 1] == '\r' || line[line.size() - 1] == '\n' ||
                             line[line.size() - 1] == ' '))
        line.resize(line.size() - 1);
    if (line.empty() || access(line.c_str(), R_OK) != 0) return std::string();
    return line;
}

static void SaveFontPref(const std::string& path) {
    std::string p = FontPrefPath();
    if (p.empty()) return;
    std::ofstream f(p.c_str(), std::ios::trunc);
    if (f) f << path;
}

std::string CurrentCustomFontPath() {
    return g_customFontPath;
}

void OpenFontPicker() {
    if (!g_JReady) {
        LOGI("没有 Java 壳，不能打开系统文件选择器");
        return;
    }
    JNIEnv* env = g_JNIEnv;
    jclass cls = env->GetObjectClass(g_JActivity);
    jmethodID mid = env->GetMethodID(cls, "bridgePickFont", "()V");
    if (mid) env->CallVoidMethod(g_JActivity, mid);
    env->DeleteLocalRef(cls);
}

// 注意：这个函数会在 ImGui 画 UI 的过程中被点出来，
// 绝对不能当场重建图集（会把正在用的字体对象清掉），只挂标志交给主循环
void ClearCustomFont() {
    g_customFontPath.clear();
    SaveFontPref("");
    g_fontDirty = true;   // 不清 g_glyphExtra：清掉会让内置键盘候选字重新变成方块
    g_fontDirtyAt = ImGui::GetTime() - 0.6;
}

// 主循环里调：文件选择器回来以后把路径交给字体构建，并落盘
// ================= 图片素材选择（资源管理用）=================
static std::string g_pickedImage;

void OpenImagePicker() {
    if (!g_JReady) {
        LOGI("没有 Java 壳，不能打开图片选择器");
        return;
    }
    JNIEnv* env = g_JNIEnv;
    jclass cls = env->GetObjectClass(g_JActivity);
    jmethodID mid = env->GetMethodID(cls, "bridgePickImage", "()V");
    if (mid) env->CallVoidMethod(g_JActivity, mid);
    env->DeleteLocalRef(cls);
}

std::string TakePickedImage() {
    if (g_pickedImage.empty()) return std::string();
    std::string s = g_pickedImage;
    g_pickedImage.clear();
    return s;
}

void PollImagePicker() {
    if (!g_JReady) return;
    static int s_tick = 0;
    if (++s_tick % 15 != 0) return;
    JNIEnv* env = g_JNIEnv;
    jclass cls = env->GetObjectClass(g_JActivity);
    jmethodID mid = env->GetMethodID(cls, "bridgeTakeImagePath", "()Ljava/lang/String;");
    if (mid) {
        jstring s = (jstring)env->CallObjectMethod(g_JActivity, mid);
        if (s) {
            const char* p = env->GetStringUTFChars(s, nullptr);
            std::string path = p ? p : "";
            if (p) env->ReleaseStringUTFChars(s, p);
            env->DeleteLocalRef(s);
            if (!path.empty()) {
                g_pickedImage = path;
                LOGI("图片素材已拷贝：%s", path.c_str());
            }
        }
    }
    env->DeleteLocalRef(cls);
}

void PollFontPicker() {
    if (!g_JReady) return;
    static int s_tick = 0;
    if (++s_tick % 15 != 0) return;   // 每 15 帧问一次就行
    JNIEnv* env = g_JNIEnv;
    jclass cls = env->GetObjectClass(g_JActivity);
    jmethodID mid = env->GetMethodID(cls, "bridgeTakeFontPath", "()Ljava/lang/String;");
    if (mid) {
        jstring s = (jstring)env->CallObjectMethod(g_JActivity, mid);
        if (s) {
            const char* p = env->GetStringUTFChars(s, nullptr);
            std::string path = p ? p : "";
            if (p) env->ReleaseStringUTFChars(s, p);
            env->DeleteLocalRef(s);
            if (!path.empty()) {
                g_customFontPath = path;
                SaveFontPref(path);
                g_glyphExtra.clear();
                RebuildFont();
                g_Editor.NotifyFontChanged("已切换到自选字体");
                LOGI("自选字体应用：%s", path.c_str());
            }
            // 取消选择不做任何提示（状态栏里那句「没选文件，字体不变」纯属噪音）
        }
    }
    env->DeleteLocalRef(cls);
}

// 主循环里调：项目文本变了就重扫一遍，缺字攒一攒再重建
void CheckGlyphCoverage() {
    if (!g_Initialized) return;
    static std::string s_last;
    std::string wanted;
    g_Editor.CollectTextChars(wanted);
    if (wanted != s_last) {
        s_last = wanted;
        NoteMissingGlyphs(wanted);
    }
    if (g_fontDirty && ImGui::GetTime() - g_fontDirtyAt > 0.6) {
        g_fontDirty = false;
        RebuildFont();
    }
}

// ============================ 编辑器暗色主题 ============================
static void ApplyEditorStyle(float uiScale) {
    ImGui::StyleColorsDark();
    ImGuiStyle& st = ImGui::GetStyle();

    st.WindowRounding = 5.0f;
    st.ChildRounding = 5.0f;
    st.FrameRounding = 5.0f;
    st.GrabRounding = 5.0f;
    st.PopupRounding = 5.0f;
    st.ScrollbarRounding = 5.0f;
    st.TabRounding = 5.0f;

    st.WindowPadding = ImVec2(10.0f, 10.0f);
    st.FramePadding = ImVec2(9.0f, 6.0f);
    st.ItemSpacing = ImVec2(8.0f, 8.0f);
    st.ItemInnerSpacing = ImVec2(6.0f, 6.0f);
    // 诊断期把背景提亮一档、加上边框：原来 0.07 的底色和纯黑肉眼没区别，
    // 界面真画出来了也像是「黑屏」
    st.WindowBorderSize = 1.0f;
    st.ChildBorderSize = 1.0f;

    ImVec4* c = st.Colors;
    c[ImGuiCol_Text] = ImVec4(0.91f, 0.92f, 0.93f, 1.00f);
    c[ImGuiCol_TextDisabled] = ImVec4(0.50f, 0.53f, 0.58f, 1.00f);
    c[ImGuiCol_WindowBg] = ImVec4(0.11f, 0.12f, 0.14f, 1.00f);
    c[ImGuiCol_ChildBg] = ImVec4(0.14f, 0.155f, 0.18f, 1.00f);
    c[ImGuiCol_PopupBg] = ImVec4(0.14f, 0.155f, 0.18f, 0.98f);
    c[ImGuiCol_Border] = ImVec4(0.26f, 0.29f, 0.34f, 1.00f);
    c[ImGuiCol_BorderShadow] = ImVec4(0, 0, 0, 0);

    c[ImGuiCol_FrameBg] = ImVec4(0.14f, 0.16f, 0.20f, 1.00f);
    c[ImGuiCol_FrameBgHovered] = ImVec4(0.19f, 0.22f, 0.28f, 1.00f);
    c[ImGuiCol_FrameBgActive] = ImVec4(0.22f, 0.26f, 0.33f, 1.00f);

    c[ImGuiCol_TitleBg] = ImVec4(0.09f, 0.10f, 0.12f, 1.00f);
    c[ImGuiCol_TitleBgActive] = ImVec4(0.12f, 0.13f, 0.16f, 1.00f);

    c[ImGuiCol_Button] = ImVec4(0.15f, 0.17f, 0.21f, 1.00f);
    c[ImGuiCol_ButtonHovered] = ImVec4(0.22f, 0.26f, 0.33f, 1.00f);
    c[ImGuiCol_ButtonActive] = ImVec4(0.30f, 0.55f, 0.96f, 1.00f);

    c[ImGuiCol_Header] = ImVec4(0.30f, 0.55f, 0.96f, 0.35f);
    c[ImGuiCol_HeaderHovered] = ImVec4(0.30f, 0.55f, 0.96f, 0.50f);
    c[ImGuiCol_HeaderActive] = ImVec4(0.30f, 0.55f, 0.96f, 0.65f);

    c[ImGuiCol_CheckMark] = ImVec4(0.30f, 0.55f, 0.96f, 1.00f);
    c[ImGuiCol_SliderGrab] = ImVec4(0.30f, 0.55f, 0.96f, 1.00f);
    c[ImGuiCol_SliderGrabActive] = ImVec4(0.40f, 0.65f, 0.99f, 1.00f);

    c[ImGuiCol_Separator] = ImVec4(0.20f, 0.22f, 0.26f, 1.00f);
    c[ImGuiCol_ScrollbarBg] = ImVec4(0.07f, 0.07f, 0.08f, 1.00f);
    c[ImGuiCol_ScrollbarGrab] = ImVec4(0.25f, 0.28f, 0.34f, 1.00f);

    st.ScaleAllSizes(uiScale);
}

// ============================ EGL ============================
static bool InitEGL(struct android_app* app) {
    if (app->window == nullptr) {
        LOGE("InitEGL: window 为空");
        return false;
    }

    g_EglDisplay = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (g_EglDisplay == EGL_NO_DISPLAY) {
        LOGE("eglGetDisplay 失败");
        return false;
    }
    if (eglInitialize(g_EglDisplay, 0, 0) != EGL_TRUE) {
        LOGE("eglInitialize 失败");
        return false;
    }

    // 显式要求 ES3 配置：否则可能拿到 ES2-only 的 config，再创建 version=3 的
    // context 直接失败，表现就是一直黑屏（没有任何画面、也不崩溃）
    EGLint es3_attrs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RENDERABLE_TYPE, 0x0040, /* EGL_OPENGL_ES3_BIT_KHR */
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
        EGL_DEPTH_SIZE, 0,
        EGL_NONE
    };
    EGLint any_attrs[] = {
        EGL_SURFACE_TYPE, EGL_WINDOW_BIT,
        EGL_RED_SIZE, 8, EGL_GREEN_SIZE, 8, EGL_BLUE_SIZE, 8,
        EGL_DEPTH_SIZE, 0,
        EGL_NONE
    };

    EGLint num_configs = 0;
    if (eglChooseConfig(g_EglDisplay, es3_attrs, nullptr, 0, &num_configs) != EGL_TRUE ||
        num_configs == 0) {
        LOGI("没有 ES3 配置，回退到不限定 RENDERABLE_TYPE");
        memcpy(es3_attrs, any_attrs, sizeof(any_attrs));
        if (eglChooseConfig(g_EglDisplay, es3_attrs, nullptr, 0, &num_configs) != EGL_TRUE ||
            num_configs == 0) {
            LOGE("eglChooseConfig 失败");
            return false;
        }
    }

    EGLConfig egl_config;
    if (eglChooseConfig(g_EglDisplay, es3_attrs, &egl_config, 1, &num_configs) != EGL_TRUE) {
        LOGE("eglChooseConfig(取配置) 失败");
        return false;
    }

    EGLint egl_format = 0;
    eglGetConfigAttrib(g_EglDisplay, egl_config, EGL_NATIVE_VISUAL_ID, &egl_format);
    ANativeWindow_setBuffersGeometry(app->window, 0, 0, egl_format);

    const EGLint ctx_attributes[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
    g_EglContext = eglCreateContext(g_EglDisplay, egl_config, EGL_NO_CONTEXT, ctx_attributes);
    if (g_EglContext == EGL_NO_CONTEXT) {
        LOGE("eglCreateContext(ES3) 失败，0x%04x", eglGetError());
        // 极端情况下退回 ES2 context，ImGui 的 GL3 后端也能跑（只是少了部分特性）
        const EGLint ctx2_attributes[] = {EGL_CONTEXT_CLIENT_VERSION, 2, EGL_NONE};
        g_EglContext = eglCreateContext(g_EglDisplay, egl_config, EGL_NO_CONTEXT, ctx2_attributes);
        if (g_EglContext == EGL_NO_CONTEXT) {
            LOGE("eglCreateContext(ES2) 也失败，0x%04x", eglGetError());
            return false;
        }
        LOGI("已退回到 ES2 context");
    }

    g_EglSurface = eglCreateWindowSurface(g_EglDisplay, egl_config, app->window, nullptr);
    if (g_EglSurface == EGL_NO_SURFACE) {
        LOGE("eglCreateWindowSurface 失败，0x%04x", eglGetError());
        return false;
    }

    if (eglMakeCurrent(g_EglDisplay, g_EglSurface, g_EglSurface, g_EglContext) != EGL_TRUE) {
        LOGE("eglMakeCurrent 失败，0x%04x", eglGetError());
        return false;
    }

    eglSwapInterval(g_EglDisplay, 1);   // 垂直同步：避免主循环空转吃满 CPU

    LOGI("GL: %s | %s | %s", (const char*)glGetString(GL_VENDOR),
         (const char*)glGetString(GL_RENDERER), (const char*)glGetString(GL_VERSION));
    return true;
}

// ============================ 初始化 / 销毁 ============================
static void Init(struct android_app* app) {
    if (g_Initialized) return;
    g_App = app;
    DiagTrace("Init: begin");
    InitJavaBridge(app);
    DiagTrace("Init: java bridge ok");
    ANativeWindow_acquire(app->window);

    DiagTrace("Init: EGL 初始化开始（%dx%d）", ANativeWindow_getWidth(app->window),
              ANativeWindow_getHeight(app->window));
    if (!InitEGL(app)) {
        DiagTrace("Init: EGL 初始化失败");
        // 失败时把半成品 EGL 对象清掉，方便主循环重试（否则第二次 Init 会踩到脏状态）
        if (g_EglDisplay != EGL_NO_DISPLAY) {
            eglMakeCurrent(g_EglDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
            if (g_EglContext != EGL_NO_CONTEXT) eglDestroyContext(g_EglDisplay, g_EglContext);
            if (g_EglSurface != EGL_NO_SURFACE) eglDestroySurface(g_EglDisplay, g_EglSurface);
            eglTerminate(g_EglDisplay);
        }
        g_EglDisplay = EGL_NO_DISPLAY;
        g_EglContext = EGL_NO_CONTEXT;
        g_EglSurface = EGL_NO_SURFACE;
        ANativeWindow_release(app->window);
        LOGE("EGL 初始化失败");
        return;
    }

    // 立刻刷一屏背景色：证明「进程活着 + GL 通了」。
    // 后面构建中文字形图集可能要 1~3 秒，这段时间屏幕不能是纯黑的，
    // 否则和「根本没启动起来」分不清。
    {
        int w0 = ANativeWindow_getWidth(app->window);
        int h0 = ANativeWindow_getHeight(app->window);
        if (w0 > 0 && h0 > 0) {
            glViewport(0, 0, w0, h0);
            glClearColor(0.07f, 0.09f, 0.12f, 1.0f);
            glClear(GL_COLOR_BUFFER_BIT);
            eglSwapBuffers(g_EglDisplay, g_EglSurface);
        }
    }

    DiagTrace("Init: EGL ok");
    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    DiagTrace("Init: ImGui context created");
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.LogFilename = nullptr;

    // 字号按屏幕短边推算；横竖屏不同，重建时会重新算
    int w = ANativeWindow_getWidth(app->window);
    int h = ANativeWindow_getHeight(app->window);
    LOGI("窗口尺寸 %dx%d", w, h);
    int shortSide = std::min(w, h);
    if (shortSide < 400) shortSide = 400;
    // 分母 34（原来 26）：字号小一点，中文图集也小一点，首次建图集更快、更不容易超纹理上限
    int fontPx = shortSide / 34;
    if (fontPx < 18) fontPx = 18;
    if (fontPx > 40) fontPx = 40;
    float uiScale = (float)fontPx / 26.0f;
    if (uiScale < 0.8f) uiScale = 0.8f;

    g_savedFontPx = (float)fontPx;
    g_savedUiScale = uiScale;

    // 工作目录必须先定：自选字体的偏好文件就放在里面，建字形之前要读出来
    std::string base;
    if (app->activity->externalDataPath) base = app->activity->externalDataPath;
    else base = app->activity->internalDataPath ? app->activity->internalDataPath : ".";
    g_Editor.SetWorkDir(base + "/ImGuiEditor");
    g_customFontPath = LoadFontPref();
    if (!g_customFontPath.empty()) LOGI("上次选的自选字体：%s", g_customFontPath.c_str());

    ApplyEditorStyle(uiScale);

    // 首次建图集就把「内置键盘候选字 + 界面固定文案」一起烘进去，
    // 否则启动后第一次扫描会判成缺字，白重建一次
    {
        std::string pre;
        g_Editor.CollectTextChars(pre);
        g_glyphExtra = pre;
    }

    // 构建字形图集：日志里能看到尺寸，失败/超限会自降字号重试
    // （图集超过 GL_MAX_TEXTURE_SIZE 时字体会全丢，屏幕上就只剩背景）
    DiagTrace("Init: 构建字形图集（%dpx，预烘 %d 字符）", fontPx, (int)g_glyphExtra.size());
    BuildFontWithGuard(io, fontPx);
    DiagTrace("Init: 字形图集完成 %dx%d", io.Fonts->TexWidth, io.Fonts->TexHeight);

    // 兜底：万一 android 后端没填，先给一个合法值，避免主循环被 DisplaySize 判断卡死
    io.DisplaySize = ImVec2((float)w, (float)h);

    DiagTrace("Init: ImGui_ImplAndroid_Init ...");
    if (!ImGui_ImplAndroid_Init(app->window)) LOGE("Android 后端初始化失败");
    DiagTrace("Init: ImGui_ImplOpenGL3_Init ...");
    if (!ImGui_ImplOpenGL3_Init("#version 300 es"))
        LOGE("OpenGL3 后端初始化失败（shader 大概率没编出来）");
    DiagTrace("Init: GL 后端就绪，Editor::InitGL ...");

    g_Editor.InitGL(fontPx, uiScale);
    DiagTrace("Init: Editor::InitGL 完成");
    g_Editor.SetPreviewSize(640, 400);

    std::string err;
    if (!g_Editor.LoadProject(&err)) {
        g_Editor.NewProject();
    }

    g_Initialized = true;
    DiagTrace("Init: 完成，工作目录 %s", g_Editor.workDir().c_str());
}

static void Shutdown() {
    if (!g_Initialized) return;
    g_Initialized = false;

    g_Editor.ShutdownGL();

    ImGui_ImplOpenGL3_Shutdown();
    ImGui_ImplAndroid_Shutdown();
    ImGui::DestroyContext();

    if (g_EglDisplay != EGL_NO_DISPLAY) {
        eglMakeCurrent(g_EglDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        if (g_EglContext != EGL_NO_CONTEXT) eglDestroyContext(g_EglDisplay, g_EglContext);
        if (g_EglSurface != EGL_NO_SURFACE) eglDestroySurface(g_EglDisplay, g_EglSurface);
        eglTerminate(g_EglDisplay);
    }
    g_EglDisplay = EGL_NO_DISPLAY;
    g_EglContext = EGL_NO_CONTEXT;
    g_EglSurface = EGL_NO_SURFACE;

    if (g_App && g_App->window) ANativeWindow_release(g_App->window);
    g_App = nullptr;
}

// ============================ 事件 ============================
static void handleAppCmd(struct android_app* app, int32_t appCmd) {
    switch (appCmd) {
        case APP_CMD_INIT_WINDOW:
            Init(app);
            break;
        case APP_CMD_TERM_WINDOW:
            Shutdown();
            break;
        case APP_CMD_GAINED_FOCUS:
        case APP_CMD_LOST_FOCUS:
        case APP_CMD_PAUSE:
        case APP_CMD_RESUME:
        default:
            break;
    }
}

static int32_t handleInputEvent(struct android_app* app, AInputEvent* inputEvent) {
    (void)app;
    if (!g_Initialized) return 0;
    return ImGui_ImplAndroid_HandleInputEvent(inputEvent);
}

// ============================ 主循环 ============================
static void MainLoopStep() {
    static int s_frame = 0;
    ++s_frame;

    if (!g_Initialized || g_EglDisplay == EGL_NO_DISPLAY) {
        if (s_frame <= 8)
            LOGI("跳过渲染：init=%d egl_ok=%d", (int)g_Initialized,
                 (int)(g_EglDisplay != EGL_NO_DISPLAY));
        return;
    }

    int winW = g_App && g_App->window ? ANativeWindow_getWidth(g_App->window) : 0;
    int winH = g_App && g_App->window ? ANativeWindow_getHeight(g_App->window) : 0;

    // 顺序不能反：ImGui_ImplAndroid_NewFrame() 负责把 io.DisplaySize 设成窗口尺寸。
    // 之前是「先判断 DisplaySize 再 NewFrame」，首帧 DisplaySize 还是 0，
    // 于是每帧都 return，永远走不到 NewFrame，画面一直是黑的。
    ImGui_ImplOpenGL3_NewFrame();
    ImGui_ImplAndroid_NewFrame();

    ImGuiIO& io = ImGui::GetIO();
    if (io.DisplaySize.x <= 0 || io.DisplaySize.y <= 0) {
        io.DisplaySize = ImVec2((float)(winW > 0 ? winW : 1080),
                                (float)(winH > 0 ? winH : 2400));
        if (s_frame <= 8) LOGI("DisplaySize 无效，用兜底值 %.0f x %.0f", io.DisplaySize.x, io.DisplaySize.y);
    }

    // 字体纹理探针：TexID == 0 表示 ImGui 渲染时拿不到字形纹理，
    // 结果是所有 draw 采样到黑色 → 整屏全黑（但不崩溃、日志也正常）
    static int s_fontRepair = 0;
    if (io.Fonts->TexID == 0 && s_fontRepair < 3) {
        ++s_fontRepair;
        LOGI("字体纹理为空（第%d次），尝试重建", s_fontRepair);
        ImGui_ImplOpenGL3_CreateFontsTexture();
        LOGI("重建后 TexID=%llu", (unsigned long long)(intptr_t)io.Fonts->TexID);
    }
    if (s_frame <= 3) {
        LOGI("帧%d DisplaySize=%.0fx%.0f TexID=%llu GLerr=0x%04x", s_frame, io.DisplaySize.x,
             io.DisplaySize.y, (unsigned long long)(intptr_t)io.Fonts->TexID, glGetError());
    }

    // 字体相关都必须在 NewFrame 之前做完：重建图集会 Clear() 整个 atlas，
    // NewFrame 之后再动就是悬空指针
    PollFontPicker();
    PollImagePicker();
    CheckGlyphCoverage();

    ImGui::NewFrame();

    float dt = io.DeltaTime;
    if (dt <= 0.0f || dt > 0.5f) dt = 1.0f / 60.0f;

    // 先渲染真实 ImGui 预览（独立上下文 → FBO），再构建编辑器界面
    g_Editor.Draw(dt);

    ImGui::Render();

    glBindFramebuffer(GL_FRAMEBUFFER, 0);
    glViewport(0, 0, (int)io.DisplaySize.x, (int)io.DisplaySize.y);
    glClearColor(0.10f, 0.11f, 0.13f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    ImGui_ImplOpenGL3_RenderDrawData(ImGui::GetDrawData());

    if (eglSwapBuffers(g_EglDisplay, g_EglSurface) != EGL_TRUE) {
        static int s_swapFail = 0;
        if (s_swapFail < 5) LOGE("eglSwapBuffers 失败 0x%04x", eglGetError());
        ++s_swapFail;
    }

    if (s_frame == 2)
        LOGI("开始正常渲染，DrawCmdLists=%d", ImGui::GetDrawData() ? ImGui::GetDrawData()->CmdListsCount : -1);
}

void android_main(struct android_app* app) {
    DiagInit(app);
    DiagInstallCrashHandler();

    app->onAppCmd = handleAppCmd;
    app->onInputEvent = handleInputEvent;
    DiagTrace("android_main: 进入主循环");

    while (true) {
        int out_events = 0;
        struct android_poll_source* out_data = nullptr;

        // 已初始化 → 超时 0（swapBuffers 受 vsync 限制，不会空转吃满 CPU）
        // 还没初始化但窗口已经存在 → 也用 0，好让下面的兜底重试跑起来
        // 其它情况 → 阻塞等事件
        int timeout = (g_Initialized || app->window != nullptr) ? 0 : -1;

        // 最多一次处理 8 个事件就跳出去渲染：
        // 事件风暴时（连续 APP_CMD_*）不加这个上限，这个 while 会一直 ≥0，
        // 主循环被饿死 → 进程活着但一帧都不画 → 屏幕全黑
        int guard = 0;
        while (guard++ < 8 &&
               ALooper_pollOnce(timeout, nullptr, &out_events, (void**)&out_data) >= 0) {
            if (out_data != nullptr) out_data->process(app, out_data);
            if (app->destroyRequested != 0) {
                Shutdown();
                return;
            }
        }

        if (app->destroyRequested != 0) {
            Shutdown();
            return;
        }

        // 兜底：窗口已就绪但还没初始化（比如 INIT_WINDOW 回调丢了、EGL 初始化失败过一次）
        if (!g_Initialized && app->window != nullptr) {
            static int s_retry = 0;
            if (s_retry < 5) {
                ++s_retry;
                DiagTrace("尝试初始化（第 %d 次）", s_retry);
                try {
                    Init(app);
                } catch (const std::exception& e) {
                    DiagTrace("Init 抛异常：%s", e.what());
                } catch (...) {
                    DiagTrace("Init 抛异常（未知类型）");
                }
            } else {
                usleep(20000);   // 彻底失败就降频，别把 CPU 占满
            }
        }

        if (g_Initialized) {
            static bool s_firstFrame = true;
            if (s_firstFrame) { DiagTrace("即将渲染第一帧"); }
            try {
                MainLoopStep();
            } catch (const std::exception& e) {
                DiagTrace("MainLoopStep 抛异常：%s", e.what());
            } catch (...) {
                DiagTrace("MainLoopStep 抛异常（未知类型）");
            }
            if (s_firstFrame) { s_firstFrame = false; DiagTrace("第一帧渲染完成"); }
        } else {
            MainLoopStep();
        }
    }
}
