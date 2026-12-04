// EditorActivity.java —— NativeActivity 的 Java 壳，只干一件事：
// 提供一个真实存在的 EditText 当“输入代理”，把系统输入法（含中文）接到 native。
//
// 关键点：
//  1. 普通文本（标签 / 下拉选项）用 TYPE_CLASS_TEXT + AUTO_CORRECT —— 联想词、纠错、粘贴全开；
//     变量名用 NO_SUGGESTIONS —— 防止输入法把标识符“纠正”成别的词。
//  2. 横屏必须禁全屏编辑（IME_FLAG_NO_EXTRACT_UI + IME_FLAG_NO_FULLSCREEN），否则键盘一弹
//     整个界面会被输入法的全屏编辑框顶掉。
//  3. 输入代理放在右上角：输入法的候选词条会贴着它显示，不会跟左上角那排按钮打架。

package com.imgui.nativeeditor;

import android.app.NativeActivity;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Context;
import android.content.Intent;
import android.graphics.Color;
import android.os.Build;
import android.net.Uri;
import android.os.Bundle;
import android.text.Editable;
import android.text.InputType;
import android.text.TextWatcher;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.view.ViewTreeObserver;
import android.view.Window;
import android.view.WindowManager;
import android.view.inputmethod.EditorInfo;
import android.view.inputmethod.InputMethodManager;
import android.widget.EditText;
import android.widget.FrameLayout;
import android.widget.TextView;

import java.io.File;
import java.io.FileOutputStream;
import java.io.InputStream;

public class EditorActivity extends NativeActivity {

    private EditText proxy;
    private InputMethodManager imm;
    private ClipboardManager clip;

    // UI 线程写、native 渲染线程读 —— 只传不可变值，volatile 足够
    private volatile String live = "";
    private volatile boolean wantCommit = false;
    private volatile boolean ready = false;

    // 代码编辑器：整屏覆盖层（真 EditText，等宽字体，多行），只在点「编辑代码」时出现
    private FrameLayout codeBox;
    private EditText codeEdit;
    private volatile boolean codeDone = false;
    private volatile String codeText = "";

    // 自选字体：文件选择器是异步的，native 每 15 帧来问一次
    private static final int REQ_FONT = 7001;
    private static final int REQ_IMAGE = 7002;
    private volatile String fontPickedPath = "";
    private volatile boolean fontPickDone = false;
    private volatile String imagePickedPath = "";
    private volatile boolean imagePickDone = false;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);

        // 启动痕迹：证明 Java 层进来了（native 的日志在 files/boot.log）
        // 两个文件一起看，就能分清「死在 Java 之前」还是「死在 native 里」
        try {
            File dir = getExternalFilesDir(null);
            if (dir == null) dir = getFilesDir();
            File f = new File(dir, "java.log");
            FileOutputStream fos = new FileOutputStream(f, false);
            // 页大小用反射取（android.jar 是 API16 桩包，没有 android.system.Os）
            long pageSize = 0;
            try {
                Class<?> osCls = Class.forName("android.system.Os");
                Class<?> osConst = Class.forName("android.system.OsConstants");
                int scPageSize = osConst.getField("_SC_PAGESIZE").getInt(null);
                pageSize = (Long) osCls.getMethod("sysconf", int.class).invoke(null, scPageSize);
            } catch (Throwable ignore) { }
            String info = "onCreate sdk=" + Build.VERSION.SDK_INT
                    + " release=" + Build.VERSION.RELEASE
                    + " model=" + Build.MODEL
                    + " pageSize=" + pageSize
                    + "\n";
            fos.write(info.getBytes("UTF-8"));
            fos.close();
        } catch (Throwable ignore) { }

        imm = (InputMethodManager) getSystemService(Context.INPUT_METHOD_SERVICE);
        clip = (ClipboardManager) getSystemService(Context.CLIPBOARD_SERVICE);

        proxy = new EditText(this);
        proxy.setSingleLine(true);
        proxy.setBackgroundColor(Color.TRANSPARENT);
        proxy.setTextColor(Color.TRANSPARENT);
        proxy.setCursorVisible(false);
        proxy.setTextSize(1.0f);
        // 「完成」键 = 提交；两个 NO_ 开头的 flag 用来压住横屏的全屏编辑模式
        proxy.setImeOptions(EditorInfo.IME_ACTION_DONE
                | EditorInfo.IME_FLAG_NO_EXTRACT_UI
                | EditorInfo.IME_FLAG_NO_FULLSCREEN);
        proxy.setInputType(InputType.TYPE_CLASS_TEXT);
        proxy.setFocusable(true);
        proxy.setFocusableInTouchMode(true);

        proxy.addTextChangedListener(new TextWatcher() {
            public void beforeTextChanged(CharSequence s, int start, int count, int after) { }
            public void onTextChanged(CharSequence s, int start, int before, int count) {
                live = s == null ? "" : s.toString();
            }
            public void afterTextChanged(Editable s) { }
        });

        // 输入法键盘上的「完成/回车」也算提交
        proxy.setOnEditorActionListener(new TextView.OnEditorActionListener() {
            public boolean onEditorAction(TextView v, int actionId, KeyEvent event) {
                if (event == null || event.getAction() == KeyEvent.ACTION_DOWN) {
                    wantCommit = true;
                }
                return true;
            }
        });

        // 右上角：候选词条贴着这里出现，左侧给 ImGui 的操作条让位
        FrameLayout.LayoutParams lp = new FrameLayout.LayoutParams(2, 2);
        lp.gravity = Gravity.TOP | Gravity.END;
        lp.topMargin = 4;
        lp.rightMargin = 4;
        try {
            ((ViewGroup) getWindow().getDecorView()).addView(proxy, lp);
            ready = true;
        } catch (Throwable t) {
            // 挂不上就当没有输入代理，native 侧自动回落内置键盘，绝不因为输入崩掉 App
            ready = false;
            android.util.Log.e("ImGuiEditor", "输入代理挂载失败：" + t);
        }

        buildCodeBox();

        goImmersive();
        installImmersiveKeeper();
    }

    // ================= 沉浸模式（隐藏状态栏 + 导航栏，像游戏那样）=================
    // 这里故意用数字常量而不是 View.SYSTEM_UI_FLAG_*：
    // 工程用的 android.jar 是 API 16，IMMERSIVE_STICKY 这些常量在里面还没有，
    // 而它们都是编译期内联的 int，写字面量照样能用。
    private void goImmersive() {
        try {
            Window w = getWindow();
            w.addFlags(WindowManager.LayoutParams.FLAG_FULLSCREEN
                     | WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);

            // API 30+ 的新接口：旧 flag 还能用，但先在新的上关一遍更保险。
            // 全部走反射 —— 编译期不认识 WindowInsetsController 这个类。
            if (Build.VERSION.SDK_INT >= 30) {
                try {
                    w.getClass().getMethod("setDecorFitsSystemWindows", boolean.class).invoke(w, false);
                } catch (Throwable ignored) { }
                try {
                    Object c = w.getClass().getMethod("getInsetsController").invoke(w);
                    if (c != null) {
                        Class<?> cls = c.getClass();
                        cls.getMethod("hide", int.class).invoke(c, 0x00000007);   // statusBars|navigationBars|captionBar
                        cls.getMethod("setSystemBarsBehavior", int.class).invoke(c, 2);  // 上滑临时唤出
                    }
                } catch (Throwable ignored) { }
            }

            View decor = w.getDecorView();
            decor.setSystemUiVisibility(
                      0x00001000   // IMMERSIVE_STICKY：滑动边缘只会临时显示，自动缩回去
                    | 0x00000004   // FULLSCREEN
                    | 0x00000002   // HIDE_NAVIGATION
                    | 0x00000100   // LAYOUT_STABLE
                    | 0x00000400   // LAYOUT_FULLSCREEN
                    | 0x00000200); // LAYOUT_HIDE_NAVIGATION
        } catch (Throwable ignored) { }
    }

    // 有些设备在键盘起落、分屏、手势条切换后不会自己回到沉浸模式，
    // 这里挂一个全局布局监听：只要发现系统栏露出来，延时一点再压回去。
    private boolean immersivePending = false;
    private long lastImmersivePoke = 0L;

    private boolean systemBarsVisible() {
        try {
            View decor = getWindow().getDecorView();
            if (Build.VERSION.SDK_INT >= 23) {
                Object insets = View.class.getMethod("getRootWindowInsets").invoke(decor);
                if (insets != null) {
                    // navigationBars = 0x2，statusBars = 0x1
                    Object vis = insets.getClass().getMethod("isVisible", int.class)
                                       .invoke(insets, 0x00000003);
                    if (vis instanceof Boolean && ((Boolean) vis).booleanValue()) return true;
                }
            }
        } catch (Throwable ignored) { }
        // 兜底：看 HIDE_NAVIGATION 这个 flag 有没有被系统清掉
        try {
            return (getWindow().getDecorView().getSystemUiVisibility() & 0x00000002) == 0;
        } catch (Throwable t) {
            return false;
        }
    }

    private void installImmersiveKeeper() {
        try {
            final View decor = getWindow().getDecorView();
            decor.getViewTreeObserver().addOnGlobalLayoutListener(
                new ViewTreeObserver.OnGlobalLayoutListener() {
                    public void onGlobalLayout() {
                        if (immersivePending) return;
                        long now = android.os.SystemClock.uptimeMillis();
                        if (now - lastImmersivePoke < 800L) return;   // 别和 IME 动画抢，也防某些 ROM 反复上报
                        if (!systemBarsVisible()) return;
                        immersivePending = true;
                        lastImmersivePoke = now;
                        decor.postDelayed(new Runnable() {
                            public void run() {
                                immersivePending = false;
                                goImmersive();
                            }
                        }, 150);
                    }
                });
        } catch (Throwable t) {
            android.util.Log.e("ImGuiEditor", "沉浸守卫挂载失败：" + t);
        }
    }

    @Override
    protected void onResume() {
        super.onResume();
        goImmersive();
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (hasFocus) goImmersive();   // 从后台回来 / 键盘收起后系统栏会冒出来，这里再按回去
    }

    @Override
    protected void onDestroy() {
        ready = false;
        super.onDestroy();
    }

    // ================= 供 native 调用（native 线程，方法内自己转 UI 线程） =================

    // ================== 代码编辑器：整屏覆盖层 ==================
    // 为什么不用那个 2×2 的透明代理：代码要看着打，光标、换行、缩进都得看得见。
    // 覆盖层 = 不透明深色底 + 等宽 EditText + 右上角「完成」按钮。
    private void buildCodeBox() {
        try {
            codeBox = new FrameLayout(this);
            codeBox.setBackgroundColor(0xF21A1D23);
            codeBox.setVisibility(View.GONE);

            codeEdit = new EditText(this);
            codeEdit.setSingleLine(false);
            codeEdit.setGravity(Gravity.TOP | Gravity.START);
            codeEdit.setTextColor(0xFFE6E6E8);
            codeEdit.setTextSize(android.util.TypedValue.COMPLEX_UNIT_SP, 13.0f);
            codeEdit.setTypeface(android.graphics.Typeface.MONOSPACE);
            codeEdit.setBackgroundColor(0x00000000);
            codeEdit.setPadding(28, 56, 28, 28);
            // 代码不要自动换行，横向滚动（缩进层级才不会糊成一片）
            codeEdit.setHorizontallyScrolling(true);
            // 多行 + 不联想：代码里的符号被输入法“纠正”过就很难受了
            codeEdit.setInputType(InputType.TYPE_CLASS_TEXT
                    | InputType.TYPE_TEXT_FLAG_MULTI_LINE
                    | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
                    | InputType.TYPE_TEXT_VARIATION_VISIBLE_PASSWORD);
            codeEdit.setImeOptions(EditorInfo.IME_FLAG_NO_EXTRACT_UI
                    | EditorInfo.IME_FLAG_NO_FULLSCREEN);
            FrameLayout.LayoutParams elp = new FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT);
            codeBox.addView(codeEdit, elp);

            TextView done = new TextView(this);
            done.setText("完成");
            done.setTextColor(0xFFFFFFFF);
            done.setTextSize(android.util.TypedValue.COMPLEX_UNIT_SP, 15.0f);
            done.setGravity(Gravity.CENTER);
            done.setBackgroundColor(0xFF2E6FB7);
            done.setPadding(36, 16, 36, 16);
            FrameLayout.LayoutParams blp = new FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.WRAP_CONTENT, ViewGroup.LayoutParams.WRAP_CONTENT);
            blp.gravity = Gravity.TOP | Gravity.END;
            blp.topMargin = 18;
            blp.rightMargin = 18;
            codeBox.addView(done, blp);
            done.setOnClickListener(new View.OnClickListener() {
                public void onClick(View v) { finishCodeEdit(); }
            });

            FrameLayout.LayoutParams clp = new FrameLayout.LayoutParams(
                    ViewGroup.LayoutParams.MATCH_PARENT, ViewGroup.LayoutParams.MATCH_PARENT);
            ((ViewGroup) getWindow().getDecorView()).addView(codeBox, clp);
        } catch (Throwable t) {
            android.util.Log.e("ImGuiEditor", "代码层挂载失败：" + t);
            codeBox = null;
        }
    }

    /** 收起覆盖层并把文本交给 native（native 下一次轮询取走） */
    private void finishCodeEdit() {
        if (codeEdit != null) codeText = codeEdit.getText().toString();
        codeDone = true;
        if (codeEdit != null) {
            if (imm != null) imm.hideSoftInputFromWindow(codeEdit.getWindowToken(), 0);
            codeEdit.clearFocus();
        }
        if (codeBox != null) codeBox.setVisibility(View.GONE);
        goImmersive();
        if (codeBox != null) {
            codeBox.postDelayed(new Runnable() {
                public void run() { goImmersive(); }
            }, 350);
        }
    }

    public void bridgeCodeOpen(final String text) {
        runOnUiThread(new Runnable() {
            public void run() {
                if (codeBox == null) return;
                codeDone = false;
                codeText = text == null ? "" : text;
                codeEdit.setText(codeText);
                try {
                    codeEdit.setSelection(codeEdit.getText().length());
                } catch (Throwable ignored) { }
                codeBox.setVisibility(View.VISIBLE);
                codeBox.bringToFront();
                codeEdit.requestFocus();
                showKeyboard(0);
            }
        });
    }

    /** native 轮询：true = 用户点了「完成」，取一次就清掉 */
    public boolean bridgeCodeDone() {
        if (!codeDone) return false;
        codeDone = false;
        return true;
    }

    public String bridgeCodeText() {
        return codeText == null ? "" : codeText;
    }

    /** native 主动收起（比如想放弃编辑） */
    public void bridgeCodeHide() {
        runOnUiThread(new Runnable() {
            public void run() {
                codeDone = false;
                if (codeEdit != null) {
                    if (imm != null) imm.hideSoftInputFromWindow(codeEdit.getWindowToken(), 0);
                    codeEdit.clearFocus();
                }
                if (codeBox != null) codeBox.setVisibility(View.GONE);
                goImmersive();
            }
        });
    }

    public boolean bridgeReady() {
        return ready;
    }

    /**
     * @param initial      初始文本
     * @param isIdentifier true = 变量名（关联想关纠错）；false = 普通文本（联想 + 纠错全开）
     */
    public void bridgeOpen(final String initial, final boolean isIdentifier) {
        runOnUiThread(new Runnable() {
            public void run() {
                if (!ready) return;
                wantCommit = false;

                // 先定类型再灌文本：setInputType 会让输入法重建一次，
                // 顺序反了偶尔会出现候选词不刷新
                if (isIdentifier) {
                    proxy.setInputType(InputType.TYPE_CLASS_TEXT
                            | InputType.TYPE_TEXT_FLAG_NO_SUGGESTIONS
                            | InputType.TYPE_TEXT_VARIATION_NORMAL);
                } else {
                    proxy.setInputType(InputType.TYPE_CLASS_TEXT
                            | InputType.TYPE_TEXT_FLAG_AUTO_CORRECT
                            | InputType.TYPE_TEXT_VARIATION_NORMAL);
                }

                live = initial == null ? "" : initial;
                proxy.setText(live);
                try {
                    proxy.setSelection(proxy.getText().length());
                } catch (Throwable ignored) { }
                proxy.requestFocus();
                showKeyboard(0);
            }
        });
    }

    public void bridgeClose(final boolean commit) {
        runOnUiThread(new Runnable() {
            public void run() {
                if (commit) wantCommit = true;
                if (imm != null) {
                    imm.hideSoftInputFromWindow(proxy.getWindowToken(), 0);
                }
                proxy.clearFocus();
                // 关键：输入法收起时系统会把导航栏放回来，部分 ROM 不会自己再隐，
                // 这里按 IME 动画节奏补两次沉浸模式（立刻 + 350ms 后）
                goImmersive();
                proxy.postDelayed(new Runnable() {
                    public void run() { goImmersive(); }
                }, 350);
            }
        });
    }

    // 由 ImGui 的「粘贴」按钮调用：读系统剪贴板，返回文本
    public String bridgePaste() {
        if (clip == null) return "";
        try {
            if (!clip.hasPrimaryClip()) return "";
            ClipData d = clip.getPrimaryClip();
            if (d == null || d.getItemCount() == 0) return "";
            CharSequence t = d.getItemAt(0).coerceToText(this);
            return t == null ? "" : t.toString();
        } catch (Throwable e) {
            // Android 10+ 没有输入焦点时会抛 SecurityException，当空处理
            return "";
        }
    }

    // 由 ImGui 的「复制」按钮调用
    public void bridgeCopy(final String s) {
        runOnUiThread(new Runnable() {
            public void run() {
                try {
                    if (clip != null) {
                        clip.setPrimaryClip(ClipData.newPlainText("ImGuiEditor", s == null ? "" : s));
                    }
                } catch (Throwable ignored) { }
            }
        });
    }

    // 粘贴后把合并好的文本写回输入框，避免光标位置和 live 不一致
    public void bridgeSetText(final String s) {
        runOnUiThread(new Runnable() {
            public void run() {
                if (!ready) return;
                proxy.setText(s == null ? "" : s);
                try {
                    proxy.setSelection(proxy.getText().length());
                } catch (Throwable ignored) { }
            }
        });
    }

    public String bridgeGetLive() {
        return live;
    }

    public boolean bridgeTakeCommit() {
        boolean v = wantCommit;
        wantCommit = false;
        return v;
    }

    // ================= 自选字体（系统文件选择器）=================

    public void bridgePickFont() {
        runOnUiThread(new Runnable() {
            public void run() {
                fontPickDone = false;
                fontPickedPath = "";
                try {
                    Intent i = new Intent(Intent.ACTION_GET_CONTENT);
                    i.addCategory(Intent.CATEGORY_OPENABLE);
                    i.setType("*/*");
                    startActivityForResult(i, REQ_FONT);
                } catch (Throwable t) {
                    android.util.Log.e("ImGuiEditor", "打开文件选择器失败：" + t);
                    fontPickedPath = "";
                    fontPickDone = true;
                }
            }
        });
    }

    // ================= 图片素材（资源管理）=================

    public void bridgePickImage() {
        runOnUiThread(new Runnable() {
            public void run() {
                imagePickDone = false;
                imagePickedPath = "";
                try {
                    Intent i = new Intent(Intent.ACTION_GET_CONTENT);
                    i.addCategory(Intent.CATEGORY_OPENABLE);
                    i.setType("image/*");
                    startActivityForResult(i, REQ_IMAGE);
                } catch (Throwable t) {
                    android.util.Log.e("ImGuiEditor", "打开图片选择器失败：" + t);
                    imagePickedPath = "";
                    imagePickDone = true;
                }
            }
        });
    }

    public String bridgeTakeImagePath() {
        if (!imagePickDone) return "";
        String s = imagePickedPath;
        imagePickedPath = "";
        imagePickDone = false;
        return s == null ? "" : s;
    }

    // 拿系统给的原始文件名，重名就加 _2 _3
    private String queryDisplayName(Uri uri) {
        String name = null;
        try {
            android.database.Cursor c = getContentResolver().query(uri, null, null, null, null);
            if (c != null) {
                int idx = c.getColumnIndex(android.provider.OpenableColumns.DISPLAY_NAME);
                if (c.moveToFirst() && idx >= 0) name = c.getString(idx);
                c.close();
            }
        } catch (Throwable ignored) { }
        if (name == null || name.length() == 0) name = uri.getLastPathSegment();
        if (name == null || name.length() == 0) name = "image.png";
        int slash = name.lastIndexOf('/');
        if (slash >= 0) name = name.substring(slash + 1);
        return name;
    }

    private void copyImageFromUri(final Uri uri) {
        new Thread(new Runnable() {
            public void run() {
                String dst = "";
                InputStream in = null;
                FileOutputStream out = null;
                try {
                    File base = getExternalFilesDir(null);
                    if (base == null) base = getFilesDir();
                    File dir = new File(base, "ImGuiEditor/assets");
                    if (!dir.exists()) dir.mkdirs();
                    String name = queryDisplayName(uri);
                    File f = new File(dir, name);
                    int dup = 2;
                    while (f.exists() && dup < 100) {
                        int dot = name.lastIndexOf('.');
                        String stem = dot > 0 ? name.substring(0, dot) : name;
                        String ext = dot > 0 ? name.substring(dot) : "";
                        f = new File(dir, stem + "_" + dup + ext);
                        ++dup;
                    }
                    in = getContentResolver().openInputStream(uri);
                    if (in != null) {
                        out = new FileOutputStream(f, false);
                        byte[] buf = new byte[8192];
                        int n;
                        long total = 0;
                        while ((n = in.read(buf)) > 0) {
                            out.write(buf, 0, n);
                            total += n;
                            if (total > 64L * 1024 * 1024) break;
                        }
                        out.flush();
                        dst = f.getAbsolutePath();
                    }
                } catch (Throwable t) {
                    android.util.Log.e("ImGuiEditor", "拷贝图片失败：" + t);
                    dst = "";
                } finally {
                    try { if (out != null) out.close(); } catch (Throwable ignored) { }
                    try { if (in != null) in.close(); } catch (Throwable ignored) { }
                }
                imagePickedPath = dst;
                imagePickDone = true;
                if (dst.length() > 0) android.util.Log.i("ImGuiEditor", "图片已拷贝：" + dst);
            }
        }).start();
    }

    // native 每 15 帧问一次；返回非空路径表示选好了，空表示取消
    public String bridgeTakeFontPath() {
        if (!fontPickDone) return "";
        String s = fontPickedPath;
        fontPickedPath = "";
        fontPickDone = false;
        return s == null ? "" : s;
    }

    @Override
    protected void onActivityResult(int requestCode, int resultCode, Intent data) {
        if (requestCode == REQ_IMAGE) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null) {
                copyImageFromUri(data.getData());
            } else {
                imagePickedPath = "";
                imagePickDone = true;
            }
            return;
        }
        if (requestCode == REQ_FONT) {
            if (resultCode == RESULT_OK && data != null && data.getData() != null) {
                copyFontFromUri(data.getData());
            } else {
                fontPickedPath = "";
                fontPickDone = true;
            }
            return;   // 不往 native 转发，我们自己处理
        }
        super.onActivityResult(requestCode, resultCode, data);
    }

    // 系统返回的是 content:// URI，native 读不了，先拷进私有目录再给路径
    private void copyFontFromUri(final Uri uri) {
        new Thread(new Runnable() {
            public void run() {
                String dst = "";
                InputStream in = null;
                FileOutputStream out = null;
                try {
                    in = getContentResolver().openInputStream(uri);
                    File dir = getExternalFilesDir(null);
                    if (dir == null) dir = getFilesDir();
                    if (in != null && dir != null) {
                        File f = new File(dir, "custom_font.ttf");
                        out = new FileOutputStream(f, false);
                        byte[] buf = new byte[8192];
                        int n;
                        long total = 0;
                        while ((n = in.read(buf)) > 0) {
                            out.write(buf, 0, n);
                            total += n;
                            if (total > 96L * 1024 * 1024) break;   // 再大也不像字体文件
                        }
                        out.flush();
                        dst = f.getAbsolutePath();
                    }
                } catch (Throwable t) {
                    android.util.Log.e("ImGuiEditor", "拷贝字体失败：" + t);
                    dst = "";
                } finally {
                    try { if (out != null) out.close(); } catch (Throwable ignored) { }
                    try { if (in != null) in.close(); } catch (Throwable ignored) { }
                }
                fontPickedPath = dst;
                fontPickDone = true;
                if (dst.length() > 0) android.util.Log.i("ImGuiEditor", "字体已拷贝：" + dst);
            }
        }).start();
    }

    // 有些 ROM 第一次 showSoftInput 返回 false（要等窗口 attach 完），重试几次
    private void showKeyboard(final int attempt) {
        if (imm == null || proxy == null) return;
        boolean ok = imm.showSoftInput(proxy, InputMethodManager.SHOW_IMPLICIT);
        if (ok || attempt >= 6) return;
        proxy.postDelayed(new Runnable() {
            public void run() {
                showKeyboard(attempt + 1);
            }
        }, 220);
    }
}
