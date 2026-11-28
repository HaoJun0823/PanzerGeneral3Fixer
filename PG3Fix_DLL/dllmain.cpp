// dllmain.cpp — Panzer General III: Scorched Earth 修复插件（PG3Fix）
// ============================================================================
// 当前唯一功能：免 CD（NoCD）
//
// 原理（见 Documents/HOOK_NOTES.md）：
//   1.1 版主程序（PG3-1.exe）在启动早期调用 CD 检测函数 sub_408010，
//   检测失败时 al=0，调用点 0x4BCD6 处的 jnz 不跳转，落入错误处理分支，
//   在 Win11 上表现为黑屏崩溃。现成的 crack 只把那个 jnz(0x75) 改成
//   jmp(0xEB) 就绕过了。
//
//   本插件不改磁盘上的 exe，而是在运行时扫描主模块 .text 段，用特征码
//   定位同一个跳转点，把 0x75 改成 0xEB，效果与 crack 一致。
//
//   为什么用特征码而不是硬编码地址：
//     - 破解版每个版本字节布局有微小差异（已实测 4 个 exe 的跳转点都是
//       0xBCD6 文件偏移，但别的补丁版本未必相同）；
//     - 特征码扫描天然适配 PG3-1.exe / PG3-1.1-crack.exe / 各种 test 版。
//
// 部署：编译产物改名 PG3Fix.asi，与 PG3Fix.ini 一起放到游戏目录。
//       loader 用 dist/common/winmm.dll（Ultimate ASI Loader）。
// ============================================================================

#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <wchar.h>
#include <string.h>
#include <intrin.h>   // _ReturnAddress()，区分正文/阴影调用来源

// ---------------------------------------------------------------------------
// 配置：全部可由同目录 PG3Fix.ini 覆盖（这就是「控制面板」）
// ---------------------------------------------------------------------------
struct Cfg {
    BOOL  enabled       = TRUE;   // 主开关：0 = 插件完全不做事
    BOOL  noCD          = TRUE;   // 免 CD 功能开关
    BOOL  debug         = TRUE;   // 是否写详细日志
    wchar_t logFile[260] = L"PG3Fix.log";
    // 特征码：?? = 通配字节。第 7 字节（0-based）是 jnz/jmp，我们要 patch 它。
    //   E8 ?? ?? ?? ?? 84 C0 ?? ?? 6A 01 56 57 53
    //   |  call 检测函数 | test al,al | jnz/jmp | push 1; push esi,edi,ebx
    //   索引: 0  1  2  3  4  5  6  7  8  9 10 11 12 13
    //   索引 7 = 0x75(jnz) / 0xEB(jmp)；索引 8 = 跳转偏移 0x19（不要碰！）
    wchar_t pattern[512] = L"E8 ?? ?? ?? ?? 84 C0 ?? ?? 6A 01 56 57 53";
    int   patchIndex    = 7;      // 特征码内要修改的字节下标（0-based）
    unsigned char patchByte    = 0xEB;  // 改成什么：EB = jmp rel8
    unsigned char expectedByte = 0x75;  // 期望原字节：75 = jnz rel8；0 = 任意

    // ---- 渲染修复（PG3Rendr.dll）----
    BOOL  forceBPP          = FALSE; // 默认保留游戏原生 16bpp：强制 32bpp 会让战场 D3D 画面花屏（白块/黑底）
    int   forcedBPP         = 32;
    int   fullscreenW       = 0;     // 独占全屏目标宽度；0 = 不改（保持游戏原始 800）
    int   fullscreenH       = 0;     // 独占全屏目标高度；0 = 不改
    // 窗口模式：0=独占全屏  1=无边框窗口  2=标准窗口（带边框/标题栏，居中）
    int   windowMode        = 0;   // 默认独占全屏：窗口模式会让战场 UI/鼠标白块、地图黑底
    BOOL  borderlessWindowed = FALSE; // 由 windowMode==1 派生，保留给内部逻辑
    int   windowW           = 0;     // 窗口宽度；0 = 当前屏幕宽度
    int   windowH           = 0;     // 窗口高度；0 = 当前屏幕高度
    int   windowX           = 0;     // 窗口左上角 X（WindowCenter=0 时生效）
    int   windowY           = 0;     // 窗口左上角 Y（WindowCenter=0 时生效）
    BOOL  windowCenter      = TRUE;  // 自动把窗口放到屏幕正中（优先于 WindowX/Y）
    BOOL  overrideRenderSize = FALSE;// 是否把 cfg 渲染尺寸改成窗口尺寸（实测画面仍按 800x600，默认关）
    BOOL  skipClipCursor    = TRUE;  // 忽略 exe 的 ClipCursor(0,0,800,600) 鼠标锁定
    BOOL  logRendrErrors    = TRUE;  // 把 PG3Rendr 的 OutputDebugString 错误写进日志
    // ---- 辅助字体修复（PG3Draw.dll）----
    // 主紫色底边 bug 由 fixColorKey32 解决；这项只处理 ClearType
    // 在字形边缘与洋红透明键混合产生的细紫边。
    // 强制 CreateFontIndirectA 使用 NONANTIALIASED_QUALITY(3)。
    BOOL  nonAntialiasedFont = TRUE;

    // ---- 字体修改面板（[Font] 全局段）----
    // 留空 / -1 / 1.0 表示保持游戏原样。全局段作为三个路径的默认值。
    wchar_t fontName[64]  = L"";     // 字体名，如 "Microsoft YaHei"
    double  fontSizeScale = 1.0;    // 字号缩放
    int     fontBold      = -1;     // -1=保持 0=常规 1=粗体
    int     fontItalic    = -1;
    int     fontUnderline = -1;
    int     fontStrikeOut = -1;
    BOOL    nonAntialiasedFontGlobal = TRUE; // 见上方 nonAntialiasedFont

    // ---- 三条绘制路径的独立配置 ----
    // 游戏有三套文字类，字段布局与绘制方式都不同：
    //   LabelClass::SetText    0x5A20  GDI     正文+0x88 阴影+0x90 开关+0x94
    //   EditClass::Predraw     0x2FB0  GDI     正文+0x84 阴影+0x94 开关+0x98
    //   EmbossLabelClass       0x3DF0  像素染色（不走 GDI，颜色是硬编码立即数）
    // 每条路径都能独立覆盖颜色/阴影；-1 / 0xFFFFFFFF = 未设置，回退到全局段。
    struct PathCfg {
        COLORREF textColor    = 0xFFFFFFFF;  // 正文色；FFFFFFFF=继承全局
        COLORREF shadowColor  = 0xFFFFFFFF;  // 阴影色；FFFFFFFF=继承全局
        int      shadowEnabled = -1;          // -1=继承全局 0=关 1=开
        // 描边：留空 / -1 = 继承 [Font] 全局段
        COLORREF outlineColor = 0xFFFFFFFF;
        int      outlineRadius = -1;          // 0..4
        int      outlineStyle  = -1;          // 0=四方向 1=八方向（含斜角）
    } label, edit, emboss;

    // 颜色用 RRGGBB 文本；0xFFFFFFFF = 保持游戏原色
    COLORREF textColor    = 0xFFFFFFFF;
    COLORREF shadowColor  = 0xFFFFFFFF;
    BOOL     shadowEnabled = TRUE;

    // ---- 字体描边（PG3Draw.dll）----
    // 游戏原本只在阴影函数 sub_10004F20 里画 4 个 ±1 像素方向。
    // 800x600 画面被拉伸后，1px 阴影几乎糊没；这里整段替换该函数，
    // 按配置画 8 方向（或原样 4 方向）的环形描边，半径可调。
    // 描边走原有阴影通道：OutlineEnabled=1 且 ShadowEnabled=1 时生效。
    BOOL     outlineEnabled = TRUE;   // 默认开：比原来 4 方向更清楚
    COLORREF outlineColor   = 0xFFFFFFFF; // FFFFFFFF=继承 ShadowColor
    int      outlineRadius  = 1;      // 0..4；0 = 不画描边
    int      outlineStyle   = 1;      // 0=四方向 1=八方向（默认）
    DWORD   labelSetTextRVA = 0x5A20; // PG3Draw!LabelClass::SetText
    DWORD   editPredrawRVA  = 0x2FB0; // PG3Draw!EditClass::Predraw
    DWORD   embossSetTextRVA = 0x3DF0;// PG3Draw!EmbossLabelClass::SetText
    // 全覆盖文字颜色：hook GDI SetTextColor IAT。游戏有三套文字绘制类
    // （LabelClass / EditClass / EmbossLabelClass），字段偏移各不相同，
    // 但它们最终都调 SetTextColor。返回地址落在 sub_10004F20 内的是阴影。
    BOOL    hookSetTextColor = TRUE;
    DWORD   shadowDrawRVA    = 0x4F20; // PG3Draw!sub_10004F20（画阴影）
    DWORD   shadowDrawSize   = 0x82;   // 该函数长度，用于判断返回地址范围
    DWORD   embossDrawRVA    = 0x3C40; // PG3Draw!sub_10003C40（Emboss 画 mask）
    DWORD   embossDrawSize   = 0xE0;   // 该函数长度
    // Emboss 像素染色的 3 个 a2 浮点立即数地址（RVA），见 EmbossLabelClass::SetText
    float   embossMainBright  = -1.0f; // -1=不改；0~1 = 主字亮度系数（原 0.5）
    float   embossShadowBright= -1.0f; // -1=不改；0~1 = 阴影亮度系数（原 0.5 / 0.25）
    DWORD   embossMainFloatRVA   = 0x4000; // push 3F000000h (0.5)
    DWORD   embossSh1FloatRVA    = 0x4010; // push 3F000000h (0.5)
    DWORD   embossSh2FloatRVA    = 0x4020; // push 3E800000h (0.25)

    // 32bpp 下 color key 掩码修复：PG3Draw!sub_10002960 用 1<<bpp 算掩码，
    // bpp=32 时 x86 移位计数按 32 取模 → 1<<0=1 → 掩码 0，洋红透明键失效。
    BOOL  fixColorKey32     = TRUE;
    DWORD colorKeyShiftRVA  = 0x2A0E;  // PG3Draw!sub_10002960 里的 shl ebx,cl
    DWORD rendrForceBppRVA  = 0xED560; // PG3Rendr!sub_100ED560（全屏模式检查/设置）
    DWORD rendrCreateRVA    = 0xF4F60; // PG3Rendr!sub_100F4F60（渲染器创建，a2+20 = 模式）

    // ---- 崩溃保护（[Crash]）----
    // PG3Rendr!sub_10032E20 = Terrain.cpp NiceBlit 的 BltFast 包装。
    // 调用方普遍把 lpSrcRect(第 5 个栈参数) 传 NULL；现代 DirectDraw 对此
    // 返回 DDERR_UNSUPPORTED(0x80004001)，而游戏的错误分支又无条件解引用
    // 这个 NULL 指针（0x10032F2B mov edx,[ebx+8]）→ 0xC0000005。
    // 修法：入口把 NULL 换成按源表面查询出的全表面矩形；错误分支再兜一层。
    BOOL  fixNiceBlit       = TRUE;
    BOOL  niceBlitEntryFix  = FALSE;   // 默认关闭：入口替换 NULL 矩形会让现代 DDraw 忽略透明键，导致战场黑底
    BOOL  niceBlitCrashFix  = TRUE;    // 可单独关闭：错误分支兜底（排查花屏用）
    DWORD niceBlitEntryRVA  = 0x32E20; // sub_10032E20 入口
    DWORD niceBlitCrashRVA  = 0x32F2B; // 错误分支的解引用点

    // PG3Draw!DrawDllMainClass::TestCooperativeLevel (0x6C30)：
    // `mov eax,[ecx+10h]` 拿 lpDD，紧接着 `mov ecx,[eax]` 解引用。
    // DirectDraw 创建失败时 lpDD 为空 → 0xC0000005（历史 8/9 份 dump）。
    // ForceBPP 已消除触发条件，这里再加一层兜底：lpDD 为空时直接返回
    // DDERR_SURFACELOST，不再解引用。
    BOOL  fixTestCoop       = TRUE;
    DWORD testCoopRVA       = 0x6C30;
};

static Cfg g_cfg;
static FILE* g_log = NULL;
static wchar_t g_dllDir[MAX_PATH] = { 0 };

// ---------------------------------------------------------------------------
// 日志
// ---------------------------------------------------------------------------
static void Log(const char* fmt, ...)
{
    if (!g_log) return;
    va_list ap;
    va_start(ap, fmt);
    vfprintf(g_log, fmt, ap);
    va_end(ap);
    fflush(g_log);                 // 崩溃也能留下最后的记录
}

// 宽字符日志：先转 UTF-8 再写，避免与字节模式 FILE 的 vfprintf 混用丢行
static void LogW(const wchar_t* fmt, ...)
{
    if (!g_log) return;
    wchar_t buf[1024] = { 0 };
    va_list ap;
    va_start(ap, fmt);
    _vsnwprintf_s(buf, 1024, _TRUNCATE, fmt, ap);
    va_end(ap);
    char utf8[4096];
    int n = WideCharToMultiByte(CP_UTF8, 0, buf, -1, utf8, sizeof(utf8), NULL, NULL);
    if (n > 0) {
        fwrite(utf8, 1, (size_t)(n - 1), g_log);   // 去掉结尾 NUL
        fputc('\n', g_log);
        fflush(g_log);
    }
}

// ---------------------------------------------------------------------------
// 特征码解析：把 "E8 ?? ?? ?? ?? ..." 转成 bytes[] + mask[]
//   mask == 0xFF → 必须精确匹配；mask == 0 → 通配
// ---------------------------------------------------------------------------
static int HexNibble(wchar_t c)
{
    if (c >= L'0' && c <= L'9') return (int)(c - L'0');
    if (c >= L'a' && c <= L'f') return (int)(c - L'a') + 10;
    if (c >= L'A' && c <= L'F') return (int)(c - L'A') + 10;
    return -1;
}

// 读 ini 里的十六进制字节（如 EB / 75 / 0xEB）。
// ★ 不要用 GetPrivateProfileIntW：它把 "75" 当十进制 75=0x4B，
//   "EB" 解析失败返回 0 —— 这正是 v1  patch 未生效的根因。
static unsigned char ReadHexByte(const wchar_t* section, const wchar_t* key,
                                 unsigned char fallback, const wchar_t* iniPath)
{
    wchar_t buf[64] = { 0 };
    GetPrivateProfileStringW(section, key, L"", buf, 64, iniPath);
    const wchar_t* s = buf;
    if (s[0] == L'0' && (s[1] == L'x' || s[1] == L'X')) s += 2;
    if (!s[0]) return fallback;
    int hi = HexNibble(s[0]);
    if (hi < 0) return fallback;
    if (!s[1]) return (unsigned char)hi;             // 单个十六进制数字
    int lo = HexNibble(s[1]);
    if (lo < 0) return fallback;
    return (unsigned char)((hi << 4) | lo);
}

// 读 ini 里的十六进制 DWORD（RVA 用）。GetPrivateProfileIntW 不认 0x 前缀。
static DWORD ReadHexDword(const wchar_t* section, const wchar_t* key,
                          DWORD fallback, const wchar_t* iniPath)
{
    wchar_t buf[64] = { 0 };
    GetPrivateProfileStringW(section, key, L"", buf, 64, iniPath);
    const wchar_t* s = buf;
    if (s[0] == L'0' && (s[1] == L'x' || s[1] == L'X')) s += 2;
    if (!s[0]) return fallback;
    DWORD v = 0;
    int n = 0;
    while (*s) {
        int d = HexNibble(*s++);
        if (d < 0) return fallback;
        v = (v << 4) | (DWORD)d;
        if (++n > 8) return fallback;
    }
    return v;
}

// 读 RRGGBB 颜色，转成 GDI COLORREF(0x00BBGGRR)。
// 留空 / 非法 / 非 6 位返回 0xFFFFFFFF（= 保持游戏原色）。
static COLORREF ReadIniColor(const wchar_t* section, const wchar_t* key,
                             const wchar_t* iniPath)
{
    wchar_t buf[32] = { 0 };
    GetPrivateProfileStringW(section, key, L"", buf, 32, iniPath);
    const wchar_t* s = buf;
    if (s[0] == L'0' && (s[1] == L'x' || s[1] == L'X')) s += 2;
    if (!s[0]) return 0xFFFFFFFF;
    DWORD v = 0;
    int n = 0;
    while (*s) {
        int d = HexNibble(*s++);
        if (d < 0) return 0xFFFFFFFF;
        v = (v << 4) | (DWORD)d;
        if (++n > 6) return 0xFFFFFFFF;
    }
    if (n != 6) return 0xFFFFFFFF;
    return RGB((v >> 16) & 0xFF, (v >> 8) & 0xFF, v & 0xFF);
}

// ---------------------------------------------------------------------------
// 读 ini（宽字符 API，兼容中文路径）
// ---------------------------------------------------------------------------
static void LoadConfig(const wchar_t* iniPath)
{
    g_cfg.enabled  = GetPrivateProfileIntW(L"PG3Fix", L"Enabled",  1, iniPath) != 0;
    g_cfg.noCD     = GetPrivateProfileIntW(L"PG3Fix", L"NoCD",     1, iniPath) != 0;
    g_cfg.debug    = GetPrivateProfileIntW(L"PG3Fix", L"Debug",    1, iniPath) != 0;
    GetPrivateProfileStringW(L"PG3Fix", L"LogFile", L"PG3Fix.log",
                             g_cfg.logFile, 260, iniPath);
    GetPrivateProfileStringW(L"NoCD", L"Pattern",
                             L"E8 ?? ?? ?? ?? 84 C0 ?? ?? 6A 01 56 57 53",
                             g_cfg.pattern, 512, iniPath);
    g_cfg.patchIndex   = GetPrivateProfileIntW(L"NoCD", L"PatchIndex", 7, iniPath);
    g_cfg.patchByte    = ReadHexByte(L"NoCD", L"PatchByte",    0xEB, iniPath);
    g_cfg.expectedByte = ReadHexByte(L"NoCD", L"ExpectedByte", 0x75, iniPath);

    g_cfg.forceBPP           = GetPrivateProfileIntW(L"Render", L"ForceBPP",           0, iniPath) != 0;
    g_cfg.forcedBPP          = GetPrivateProfileIntW(L"Render", L"ForcedBPP",          32, iniPath);
    g_cfg.fullscreenW        = GetPrivateProfileIntW(L"Render", L"FullscreenWidth",     0, iniPath);
    g_cfg.fullscreenH        = GetPrivateProfileIntW(L"Render", L"FullscreenHeight",    0, iniPath);
    g_cfg.windowMode         = GetPrivateProfileIntW(L"Render", L"WindowMode", 0, iniPath);
    if (g_cfg.windowMode < 0 || g_cfg.windowMode > 2) g_cfg.windowMode = 0;
    g_cfg.borderlessWindowed = (g_cfg.windowMode == 1);
    g_cfg.windowW            = GetPrivateProfileIntW(L"Render", L"WindowWidth",  0, iniPath);
    g_cfg.windowH            = GetPrivateProfileIntW(L"Render", L"WindowHeight", 0, iniPath);
    g_cfg.windowX            = GetPrivateProfileIntW(L"Render", L"WindowX",  0, iniPath);
    g_cfg.windowY            = GetPrivateProfileIntW(L"Render", L"WindowY",  0, iniPath);
    g_cfg.windowCenter       = GetPrivateProfileIntW(L"Render", L"WindowCenter", 1, iniPath) != 0;
    g_cfg.overrideRenderSize = GetPrivateProfileIntW(L"Render", L"OverrideRenderSize", 1, iniPath) != 0;
    g_cfg.skipClipCursor     = GetPrivateProfileIntW(L"Render", L"SkipClipCursor",     1, iniPath) != 0;
    g_cfg.logRendrErrors     = GetPrivateProfileIntW(L"Render", L"LogRendrErrors",     1, iniPath) != 0;
    g_cfg.nonAntialiasedFont = GetPrivateProfileIntW(L"Render", L"NonAntialiasedFont", 1, iniPath) != 0;

    wchar_t buf[128] = { 0 };
    GetPrivateProfileStringW(L"Font", L"FontName", L"", g_cfg.fontName, 64, iniPath);
    GetPrivateProfileStringW(L"Font", L"FontSizeScale", L"1.0", buf, 128, iniPath);
    g_cfg.fontSizeScale = _wtof(buf);
    if (g_cfg.fontSizeScale <= 0.0 || g_cfg.fontSizeScale > 4.0)
        g_cfg.fontSizeScale = 1.0;
    g_cfg.fontBold      = GetPrivateProfileIntW(L"Font", L"FontBold",      -1, iniPath);
    g_cfg.fontItalic    = GetPrivateProfileIntW(L"Font", L"FontItalic",    -1, iniPath);
    g_cfg.fontUnderline = GetPrivateProfileIntW(L"Font", L"FontUnderline", -1, iniPath);
    g_cfg.fontStrikeOut = GetPrivateProfileIntW(L"Font", L"FontStrikeOut", -1, iniPath);
    if (g_cfg.fontBold < -1 || g_cfg.fontBold > 1) g_cfg.fontBold = -1;
    if (g_cfg.fontItalic < -1 || g_cfg.fontItalic > 1) g_cfg.fontItalic = -1;
    if (g_cfg.fontUnderline < -1 || g_cfg.fontUnderline > 1) g_cfg.fontUnderline = -1;
    if (g_cfg.fontStrikeOut < -1 || g_cfg.fontStrikeOut > 1) g_cfg.fontStrikeOut = -1;
    g_cfg.textColor     = ReadIniColor(L"Font", L"TextColor",   iniPath);
    g_cfg.shadowColor   = ReadIniColor(L"Font", L"ShadowColor", iniPath);
    g_cfg.shadowEnabled = GetPrivateProfileIntW(L"Font", L"ShadowEnabled", 1, iniPath) != 0;
    g_cfg.outlineEnabled = GetPrivateProfileIntW(L"Font", L"OutlineEnabled", 1, iniPath) != 0;
    g_cfg.outlineColor   = ReadIniColor(L"Font", L"OutlineColor", iniPath);
    g_cfg.outlineRadius  = GetPrivateProfileIntW(L"Font", L"OutlineRadius", 1, iniPath);
    if (g_cfg.outlineRadius < 0 || g_cfg.outlineRadius > 4) g_cfg.outlineRadius = 1;
    g_cfg.outlineStyle   = GetPrivateProfileIntW(L"Font", L"OutlineStyle", 1, iniPath);
    if (g_cfg.outlineStyle < 0 || g_cfg.outlineStyle > 1) g_cfg.outlineStyle = 1;

    // 三条路径各自的覆盖。未设置的值（FFFFFFFF / -1）在使用时回退到全局段。
    g_cfg.label.textColor     = ReadIniColor(L"Font.Label", L"TextColor",   iniPath);
    g_cfg.label.shadowColor   = ReadIniColor(L"Font.Label", L"ShadowColor", iniPath);
    g_cfg.label.shadowEnabled = GetPrivateProfileIntW(L"Font.Label", L"ShadowEnabled", -1, iniPath);
    g_cfg.label.outlineColor  = ReadIniColor(L"Font.Label", L"OutlineColor", iniPath);
    g_cfg.label.outlineRadius = GetPrivateProfileIntW(L"Font.Label", L"OutlineRadius", -1, iniPath);
    if (g_cfg.label.outlineRadius < -1 || g_cfg.label.outlineRadius > 4) g_cfg.label.outlineRadius = -1;
    g_cfg.label.outlineStyle  = GetPrivateProfileIntW(L"Font.Label", L"OutlineStyle", -1, iniPath);
    if (g_cfg.label.outlineStyle < -1 || g_cfg.label.outlineStyle > 1) g_cfg.label.outlineStyle = -1;
    g_cfg.edit.textColor      = ReadIniColor(L"Font.Edit",  L"TextColor",   iniPath);
    g_cfg.edit.shadowColor    = ReadIniColor(L"Font.Edit",  L"ShadowColor", iniPath);
    g_cfg.edit.shadowEnabled  = GetPrivateProfileIntW(L"Font.Edit",  L"ShadowEnabled", -1, iniPath);
    g_cfg.edit.outlineColor   = ReadIniColor(L"Font.Edit",  L"OutlineColor", iniPath);
    g_cfg.edit.outlineRadius  = GetPrivateProfileIntW(L"Font.Edit",  L"OutlineRadius", -1, iniPath);
    if (g_cfg.edit.outlineRadius < -1 || g_cfg.edit.outlineRadius > 4) g_cfg.edit.outlineRadius = -1;
    g_cfg.edit.outlineStyle   = GetPrivateProfileIntW(L"Font.Edit",  L"OutlineStyle", -1, iniPath);
    if (g_cfg.edit.outlineStyle < -1 || g_cfg.edit.outlineStyle > 1) g_cfg.edit.outlineStyle = -1;
    // Emboss 路径颜色通过像素染色的亮度参数实现，同样支持独立覆盖
    g_cfg.emboss.textColor    = ReadIniColor(L"Font.Emboss", L"TextColor",   iniPath);
    g_cfg.emboss.shadowColor  = ReadIniColor(L"Font.Emboss", L"ShadowColor", iniPath);
    g_cfg.emboss.shadowEnabled= GetPrivateProfileIntW(L"Font.Emboss", L"ShadowEnabled", -1, iniPath);
    g_cfg.emboss.outlineColor = ReadIniColor(L"Font.Emboss", L"OutlineColor", iniPath);
    g_cfg.emboss.outlineRadius= GetPrivateProfileIntW(L"Font.Emboss", L"OutlineRadius", -1, iniPath);
    if (g_cfg.emboss.outlineRadius < -1 || g_cfg.emboss.outlineRadius > 4)
        g_cfg.emboss.outlineRadius = -1;
    g_cfg.emboss.outlineStyle  = GetPrivateProfileIntW(L"Font.Emboss", L"OutlineStyle", -1, iniPath);
    if (g_cfg.emboss.outlineStyle < -1 || g_cfg.emboss.outlineStyle > 1)
        g_cfg.emboss.outlineStyle = -1;
    GetPrivateProfileStringW(L"Font.Emboss", L"MainBrightness", L"", buf, 128, iniPath);
    if (buf[0]) {
        double d = _wtof(buf);
        if (d >= 0.0 && d <= 1.0) g_cfg.embossMainBright = (float)d;
    }
    GetPrivateProfileStringW(L"Font.Emboss", L"ShadowBrightness", L"", buf, 128, iniPath);
    if (buf[0]) {
        double d = _wtof(buf);
        if (d >= 0.0 && d <= 1.0) g_cfg.embossShadowBright = (float)d;
    }
    g_cfg.embossMainFloatRVA = ReadHexDword(L"Font.Emboss", L"MainFloatRVA",  0x4000, iniPath);
    g_cfg.embossSh1FloatRVA  = ReadHexDword(L"Font.Emboss", L"Shadow1FloatRVA",0x4010, iniPath);
    g_cfg.embossSh2FloatRVA  = ReadHexDword(L"Font.Emboss", L"Shadow2FloatRVA",0x4020, iniPath);

    g_cfg.labelSetTextRVA  = ReadHexDword(L"Font", L"LabelSetTextRVA",  0x5A20, iniPath);
    g_cfg.editPredrawRVA   = ReadHexDword(L"Font", L"EditPredrawRVA",   0x2FB0, iniPath);
    g_cfg.embossSetTextRVA = ReadHexDword(L"Font", L"EmbossSetTextRVA", 0x3DF0, iniPath);
    g_cfg.hookSetTextColor = GetPrivateProfileIntW(L"Font", L"HookSetTextColor", 1, iniPath) != 0;
    g_cfg.shadowDrawRVA    = ReadHexDword(L"Font", L"ShadowDrawRVA", 0x4F20, iniPath);
    g_cfg.shadowDrawSize   = ReadHexDword(L"Font", L"ShadowDrawSize", 0x82, iniPath);
    g_cfg.embossDrawRVA    = ReadHexDword(L"Font", L"EmbossDrawRVA", 0x3C40, iniPath);
    g_cfg.embossDrawSize   = ReadHexDword(L"Font", L"EmbossDrawSize", 0xE0, iniPath);

    g_cfg.fixColorKey32      = GetPrivateProfileIntW(L"Render", L"FixColorKey32",     1, iniPath) != 0;
    g_cfg.colorKeyShiftRVA   = ReadHexDword(L"Render", L"ColorKeyShiftRVA", 0x2A0E, iniPath);
    g_cfg.rendrForceBppRVA   = ReadHexDword(L"Render", L"ForceBppRVA", 0xED560, iniPath);
    g_cfg.rendrCreateRVA     = ReadHexDword(L"Render", L"CreateRVA",   0xF4F60, iniPath);

    g_cfg.fixNiceBlit       = GetPrivateProfileIntW(L"Crash", L"FixNiceBlit",      1, iniPath) != 0;
    g_cfg.niceBlitEntryFix  = GetPrivateProfileIntW(L"Crash", L"NiceBlitEntryFix", 0, iniPath) != 0;
    g_cfg.niceBlitCrashFix  = GetPrivateProfileIntW(L"Crash", L"NiceBlitCrashFix", g_cfg.fixNiceBlit, iniPath) != 0;
    g_cfg.niceBlitEntryRVA  = ReadHexDword(L"Crash", L"NiceBlitEntryRVA", 0x32E20, iniPath);
    g_cfg.niceBlitCrashRVA  = ReadHexDword(L"Crash", L"NiceBlitCrashRVA", 0x32F2B, iniPath);
    g_cfg.fixTestCoop       = GetPrivateProfileIntW(L"Crash", L"FixTestCoop",      1, iniPath) != 0;
    g_cfg.testCoopRVA       = ReadHexDword(L"Crash", L"TestCoopRVA",      0x6C30,  iniPath);
}

static BOOL ParsePattern(const wchar_t* s, unsigned char* bytes,
                         unsigned char* mask, int maxLen, int* outLen)
{
    int n = 0;
    while (*s) {
        while (*s == L' ' || *s == L'\t' || *s == L',') s++;
        if (!*s) break;
        if (n >= maxLen) return FALSE;

        if (s[0] == L'?' && s[1] == L'?') {   // ?? 通配
            bytes[n] = 0;
            mask[n]  = 0;
            n += 1;
            s += 2;
        } else {                               // 两位十六进制
            int h = HexNibble(s[0]);
            int l = HexNibble(s[1]);
            if (h < 0 || l < 0) return FALSE;
            bytes[n] = (unsigned char)((h << 4) | l);
            mask[n]  = 0xFF;
            n += 1;
            s += 2;
        }
    }
    *outLen = n;
    return n > 0;
}

// ---------------------------------------------------------------------------
// 在可执行段里扫描特征码并 patch
//   返回：成功 patch 的次数
// ---------------------------------------------------------------------------
static int ScanAndPatchNoCD(BYTE* imageBase)
{
    // 解析特征码
    unsigned char pat[256] = { 0 }, msk[256] = { 0 };
    int patLen = 0;
    if (!ParsePattern(g_cfg.pattern, pat, msk, 256, &patLen)) {
        Log("!! 特征码解析失败：%ls\n", g_cfg.pattern);
        return 0;
    }
    if (g_cfg.patchIndex < 0 || g_cfg.patchIndex >= patLen) {
        Log("!! PatchIndex=%d 超出特征码长度 %d\n", g_cfg.patchIndex, patLen);
        return 0;
    }
    Log("特征码长度=%d, PatchIndex=%d, %02X -> %02X\n",
        patLen, g_cfg.patchIndex, (unsigned)g_cfg.expectedByte,
        (unsigned)g_cfg.patchByte);

    // 遍历 PE 段，只扫可执行段（.text），避免在数据段误匹配
    PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)imageBase;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) {
        Log("!! 主模块不是 PE 映像\n");
        return 0;
    }
    PIMAGE_NT_HEADERS nt = (PIMAGE_NT_HEADERS)(imageBase + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) {
        Log("!! 主模块 PE 签名无效\n");
        return 0;
    }

    int found = 0, patched = 0;
    PIMAGE_SECTION_HEADER sec = IMAGE_FIRST_SECTION(nt);
    for (int i = 0; i < nt->FileHeader.NumberOfSections; i++, sec++) {
        if (!(sec->Characteristics & IMAGE_SCN_MEM_EXECUTE)) continue;

        BYTE*  start = imageBase + sec->VirtualAddress;
        DWORD  size  = sec->Misc.VirtualSize;
        char   name[9] = { 0 };
        memcpy(name, sec->Name, 8);
        Log("扫描段 [%s] VA=%p size=0x%X\n", name, start, size);

        for (DWORD off = 0; off + (DWORD)patLen <= size; off++) {
            BYTE* p = start + off;
            BOOL match = TRUE;
            for (int j = 0; j < patLen; j++) {
                if (msk[j] && p[j] != pat[j]) { match = FALSE; break; }
            }
            if (!match) continue;

            found++;
            BYTE* target = p + g_cfg.patchIndex;
            unsigned char cur = *target;
            ULONG_PTR rva = (ULONG_PTR)(target - imageBase);
            Log("命中 #%d: RVA=0x%X VA=%p 当前字节=%02X\n",
                found, (unsigned)rva, target, (unsigned)cur);

            if (cur == g_cfg.patchByte) {
                Log("  已是目标值 %02X（可能已破解），跳过\n", (unsigned)cur);
                continue;
            }
            if (g_cfg.expectedByte && cur != g_cfg.expectedByte) {
                Log("  !! 字节不是预期的 %02X，为安全起见跳过\n",
                    (unsigned)g_cfg.expectedByte);
                continue;
            }

            DWORD oldProt = 0;
            if (!VirtualProtect(target, 1, PAGE_EXECUTE_READWRITE, &oldProt)) {
                Log("  !! VirtualProtect 失败 err=%lu\n", GetLastError());
                continue;
            }
            *target = g_cfg.patchByte;
            FlushInstructionCache(GetCurrentProcess(), target, 1);
            VirtualProtect(target, 1, oldProt, &oldProt);
            Log("  ✓ 已 patch: %02X -> %02X\n", (unsigned)cur, (unsigned)g_cfg.patchByte);
            patched++;
        }
    }

    Log("扫描完成：命中 %d 处，patch %d 处\n", found, patched);
    return patched;
}

// ===========================================================================
// 渲染修复：PG3Rendr.dll inline hook
// ---------------------------------------------------------------------------
// 背景（IDA 已确认，见 HOOK_NOTES.md 第 8/9 节）：
//   PG3Rendr!sub_100F4F60(渲染器创建) 根据配置结构 a2+20 选模式：
//     a2+20 == 1 → 独占全屏 → sub_100ED560(w, h, bpp) → 查模式表 +
//                  IDirectDraw4::SetDisplayMode。
//     bpp 算法：(a2+8)&4 ? 8 : ((a2+8)&0x10 ? 32 : 16)
//     游戏默认传 16；现代 Windows 的 DirectDraw 不支持 16 位 SetDisplayMode
//     （实测 0x80004001 E_NOTIMPL），于是报
//     "desired fullscreen display mode not supported" 并创建失败 →
//     PG3Draw!TestCooperativeLevel 解引用空 lpDD → 0xC0000005 崩溃。
//
//   修法一（ForceBPP）：hook sub_100ED560 入口，把第三个栈参数 bpp 改成 32。
//   实测 800x600x32 在本机返回 S_OK，游戏主界面正常（此前 Frida 验证过）。
//
//   修法二（BorderlessWindowed）：hook sub_100F4F60 入口，把 a2+20 改成 0，
//   让它走现成的窗口化分支（GetClientRect，不调用 SetDisplayMode），
//   同时把主窗口设成 WS_POPUP 并铺满屏幕 = 无边框窗口化全屏。
// ===========================================================================

struct InlineHook {
    void* target;
    BYTE  orig[16];
    BYTE  tramp[32];
    int   len;
};

// 写入 5 字节 E9 相对跳转；原入口前 len 字节搬到 trampoline，尾部 push+ret 跳回
static BOOL InstallInlineHook(InlineHook* h, void* target, void* detour, int len)
{
    if (!h || !target || !detour || len < 5 || len > 16) return FALSE;
    DWORD oldProt = 0;
    if (!VirtualProtect(target, (SIZE_T)len, PAGE_EXECUTE_READWRITE, &oldProt)) {
        Log("!! hook VirtualProtect 失败 err=%lu\n", GetLastError());
        return FALSE;
    }
    memcpy(h->orig, target, (size_t)len);
    memcpy(h->tramp, h->orig, (size_t)len);
    BYTE* p = h->tramp + len;
    *p++ = 0x68;                                   // push imm32
    DWORD back = (DWORD)(ULONG_PTR)((BYTE*)target + len);
    memcpy(p, &back, 4); p += 4;
    *p++ = 0xC3;                                   // ret

    BYTE* t = (BYTE*)target;
    *t++ = 0xE9;                                   // jmp rel32
    DWORD rel = (DWORD)((BYTE*)detour - ((BYTE*)target + 5));
    memcpy(t, &rel, 4);
    FlushInstructionCache(GetCurrentProcess(), target, (SIZE_T)len);
    VirtualProtect(target, (SIZE_T)len, oldProt, &oldProt);
    h->target = target;
    h->len = len;
    return TRUE;
}

static InlineHook g_hookBpp;
static InlineHook g_hookCreate;
static void* g_trampBpp = NULL;
static void* g_trampCreate = NULL;
static int    g_forcedBPP = 32;
static int    g_fullscreenW = 0;
static int    g_fullscreenH = 0;
static BOOL   g_renderHooksInstalled = FALSE;

// sub_100ED560 入口：stack[4]=w, [8]=h, [12]=bpp（thiscall，ecx=this）
__declspec(naked) static void DetourForceBpp()
{
    __asm {
        mov eax, dword ptr [g_forcedBPP]
        mov dword ptr [esp+12], eax
        mov eax, dword ptr [g_fullscreenW]
        test eax, eax
        jz short skip_w
        mov dword ptr [esp+4], eax
skip_w:
        mov eax, dword ptr [g_fullscreenH]
        test eax, eax
        jz short skip_h
        mov dword ptr [esp+8], eax
skip_h:
        jmp dword ptr [g_trampBpp]
    }
}

// ★ 关键：DirectDraw 在渲染器创建时把 clipper/surface 绑定到窗口当时的位置。
// 若创建时窗口已经在居中位置，画面会全黑；但只要先让它留在 (0,0) 正常创建，
// 之后再移动窗口，画面就完全正常（实测移动前后逐像素一致）。
// 因此把"居中"延后到 RenderCreate 完成之后，用一次性延迟线程执行。
static HWND  g_deferredCenterHwnd = NULL;
static volatile LONG g_deferredCenterStarted = 0;

static DWORD WINAPI DeferredCenterThread(LPVOID)
{
    Sleep(1500);   // 等 RenderCreate / 首个 surface 创建完成
    HWND hwnd = g_deferredCenterHwnd;
    if (!hwnd || !IsWindow(hwnd)) return 0;

    RECT rc;
    GetWindowRect(hwnd, &rc);
    int winW = rc.right - rc.left;
    int winH = rc.bottom - rc.top;
    int x = g_cfg.windowX;
    int y = g_cfg.windowY;
    if (g_cfg.windowCenter) {
        x = (GetSystemMetrics(SM_CXSCREEN) - winW) / 2;
        y = (GetSystemMetrics(SM_CYSCREEN) - winH) / 2;
        if (x < 0) x = 0;
        if (y < 0) y = 0;
    }
    // 只改位置：SWP_NOSIZE|SWP_NOZORDER，避免 FRAMECHANGED 扰动渲染器
    SetWindowPos(hwnd, NULL, x, y, 0, 0,
                 SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
    Log("  [延迟居中] 窗口 %dx%d -> (%d,%d)\n", winW, winH, x, y);
    return 0;
}

// sub_100F4F60 入口前：ecx=this, [esp+4]=a2(配置结构), [esp+8]=a3
static void __cdecl OnBeforeRenderCreate(void* cfg)
{
    if (!cfg) return;
    HWND hwnd = *(HWND*)cfg;
    int* mode = (int*)((BYTE*)cfg + 20);
    int w = g_cfg.windowW > 0 ? g_cfg.windowW : GetSystemMetrics(SM_CXSCREEN);
    int h = g_cfg.windowH > 0 ? g_cfg.windowH : GetSystemMetrics(SM_CYSCREEN);
    Log("RenderCreate hook: cfg=%p hwnd=%p mode=%d\n", cfg, hwnd, *mode);

    // windowMode: 0=独占全屏(不碰) 1=无边框 2=标准窗口(带边框居中)
    if (g_cfg.windowMode > 0) {
        // ★ 关键教训：绝不能把 GWL_STYLE 改成 WS_OVERLAPPEDWINDOW——
        //   该游戏的窗口过程会把 client 算成 0，导致 BackBuffer 创建失败。
        //   可行方案：保持 WS_POPUP，但把窗口居中，并用 subclass 让顶部可拖动
        //   （见 DragWndProc），体验接近标准窗口且不扰动渲染器。
        if (hwnd && IsWindow(hwnd)) {
            // w/h 在 windowMode=2 时取 800x600（客户区），1 时按配置/屏幕
            int winW = (g_cfg.windowMode == 2)
                ? (g_cfg.windowW > 0 ? g_cfg.windowW : 800) : w;
            int winH = (g_cfg.windowMode == 2)
                ? (g_cfg.windowH > 0 ? g_cfg.windowH : 600) : h;
            SetWindowLongW(hwnd, GWL_STYLE,
                           WS_POPUP | WS_VISIBLE | WS_CLIPSIBLINGS | WS_CLIPCHILDREN);
            SetWindowLongW(hwnd, GWL_EXSTYLE,
                           GetWindowLongW(hwnd, GWL_EXSTYLE) | WS_EX_TOPMOST);
            // ★ 不在这里移动窗口！创建时必须保持 (0,0)，否则 DirectDraw
            //   把 surface/clipper 绑到错位坐标 -> 全黑。交给延迟线程在
            //   渲染器创建完成后再居中（实测此时移动画面完全正常）。
            g_deferredCenterHwnd = hwnd;
            if (InterlockedCompareExchange(&g_deferredCenterStarted, 1, 0) == 0) {
                HANDLE h = CreateThread(NULL, 0, DeferredCenterThread, NULL, 0, NULL);
                if (h) CloseHandle(h);
                Log("  已排入延迟居中线程 (mode=%d, center=%d)\n",
                    g_cfg.windowMode, g_cfg.windowCenter);
            }
            (void)winW; (void)winH;
            // 注：不 subclass 窗口过程——该游戏的 WndProc 指针特殊
            //   (0xFFFF0F73)，替换后画面变黑。
        }
        if (g_cfg.overrideRenderSize) {
            *(int*)((BYTE*)cfg + 12) = w;
            *(int*)((BYTE*)cfg + 16) = h;
            Log("  渲染尺寸 cfg[+0C]=%d cfg[+10]=%d\n", w, h);
        }
        Log("  模式 %d -> 0（窗口化）\n", *mode);
        *mode = 0;   // 0 = windowed（1 = 独占全屏，2 = offscreen）
    }
}

__declspec(naked) static void DetourRenderCreate()
{
    __asm {
        pushad
        pushfd
        mov eax, [esp+40]          ; pushad(32)+pushfd(4) 后，原 [esp+4] = a2
        push eax
        call OnBeforeRenderCreate
        add esp, 4
        popfd
        popad
        jmp dword ptr [g_trampCreate]
    }
}

// 忽略 exe 的 ClipCursor(&{0,0,800,600})：窗口化全屏下鼠标应能到整个屏幕
static BOOL WINAPI NoClipCursor(const RECT* /*lpRect*/)
{
    return TRUE;
}

// 捕获 PG3Rendr 自己输出的错误串（"Render create failed: ..."）
static void WINAPI LogRendrOutput(LPCSTR text)
{
    if (text && text[0]) Log("Rendr: %s", text);
}

static FARPROC* FindImportIAT(HMODULE mod, const char* dll, const char* func)
{
    BYTE* base = (BYTE*)mod;
    PIMAGE_DOS_HEADER dos = (PIMAGE_DOS_HEADER)base;
    if (dos->e_magic != IMAGE_DOS_SIGNATURE) return NULL;
    PIMAGE_NT_HEADERS nt = (PIMAGE_NT_HEADERS)(base + dos->e_lfanew);
    if (nt->Signature != IMAGE_NT_SIGNATURE) return NULL;
    PIMAGE_IMPORT_DESCRIPTOR imp = (PIMAGE_IMPORT_DESCRIPTOR)(
        base + nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_IMPORT].VirtualAddress);
    if (!imp) return NULL;
    for (; imp->Name && imp->FirstThunk; imp++) {
        char* name = (char*)(base + imp->Name);
        if (_stricmp(name, dll) != 0) continue;
        // ★ 名字必须从 OriginalFirstThunk 读。FirstThunk(IAT) 在加载后
        //   已被替换成函数地址，拿它当 RVA 会读出垃圾并崩溃。
        DWORD nameRVA = imp->OriginalFirstThunk ? imp->OriginalFirstThunk
                                                 : imp->FirstThunk;
        PIMAGE_THUNK_DATA names = (PIMAGE_THUNK_DATA)(base + nameRVA);
        PIMAGE_THUNK_DATA iat   = (PIMAGE_THUNK_DATA)(base + imp->FirstThunk);
        for (int i = 0; names[i].u1.AddressOfData; i++) {
            if (names[i].u1.Ordinal & IMAGE_ORDINAL_FLAG) continue;
            PIMAGE_IMPORT_BY_NAME byName = (PIMAGE_IMPORT_BY_NAME)(
                base + names[i].u1.AddressOfData);
            if (_stricmp((char*)byName->Name, func) == 0)
                return (FARPROC*)&iat[i].u1.Function;
        }
    }
    return NULL;
}

// ---------------------------------------------------------------------------
// 字体修复：PG3Draw.dll 的 CreateFontIndirectA
// ---------------------------------------------------------------------------
// PG3Draw 的文字先画到 GDI 表面，再按洋红色（magenta）做 color key Blt。
// 32bpp 下系统 ClearType/抗锯齿默认开启，字形边缘会和洋红背景混合，
// 产生顽固的紫色底边。把 lfQuality 强制为 NONANTIALIASED_QUALITY(3)
// 即可让文字像素只有前景色 / 透明键两种，Blt 后不再残留紫边。
typedef HFONT (WINAPI *PFN_CreateFontIndirectA)(LOGFONTA* lf);

static PFN_CreateFontIndirectA g_origCreateFontIndirectA = NULL;
static BOOL g_drawHooksInstalled = FALSE;

// 路径配置生效值：路径段显式设置 > 全局段 > 保持游戏原样
static COLORREF PathTextColor(const Cfg::PathCfg& p)
{
    return p.textColor != 0xFFFFFFFF ? p.textColor : g_cfg.textColor;
}
static COLORREF PathShadowColor(const Cfg::PathCfg& p)
{
    return p.shadowColor != 0xFFFFFFFF ? p.shadowColor : g_cfg.shadowColor;
}
static BOOL PathShadowOn(const Cfg::PathCfg& p)
{
    if (p.shadowEnabled >= 0) return p.shadowEnabled != 0;
    return g_cfg.shadowEnabled;
}
static BOOL PathActive(const Cfg::PathCfg& p)
{
    return p.textColor != 0xFFFFFFFF || p.shadowColor != 0xFFFFFFFF ||
           p.shadowEnabled >= 0 ||
           p.outlineColor != 0xFFFFFFFF || p.outlineRadius >= 0 ||
           p.outlineStyle >= 0;
}

static BOOL FontOverridesActive()
{
    return g_cfg.fontName[0] != L'\0' || g_cfg.fontSizeScale != 1.0 ||
           g_cfg.fontBold >= 0 || g_cfg.fontItalic >= 0 ||
           g_cfg.fontUnderline >= 0 || g_cfg.fontStrikeOut >= 0 ||
           g_cfg.textColor != 0xFFFFFFFF || g_cfg.shadowColor != 0xFFFFFFFF ||
           !g_cfg.shadowEnabled || g_cfg.outlineEnabled ||
           g_cfg.outlineColor != 0xFFFFFFFF || g_cfg.outlineRadius != 1 ||
           g_cfg.outlineStyle != 1 ||
           PathActive(g_cfg.label) || PathActive(g_cfg.edit) ||
           PathActive(g_cfg.emboss) ||
           g_cfg.embossMainBright >= 0.0f || g_cfg.embossShadowBright >= 0.0f;
}

static void ApplyFontOverrides(LOGFONTA* lf)
{
    if (!lf) return;

    if (g_cfg.fontName[0] != L'\0') {
        WideCharToMultiByte(CP_ACP, 0, g_cfg.fontName, -1,
                            lf->lfFaceName, LF_FACESIZE, NULL, NULL);
    }
    if (g_cfg.fontSizeScale != 1.0) {
        if (lf->lfHeight) {
            double h = (double)lf->lfHeight * g_cfg.fontSizeScale;
            lf->lfHeight = (int)(h + (h > 0 ? 0.5 : -0.5));
        }
        if (lf->lfWidth) {
            lf->lfWidth = (int)((double)lf->lfWidth * g_cfg.fontSizeScale + 0.5);
        }
    }
    if (g_cfg.fontBold >= 0)      lf->lfWeight     = g_cfg.fontBold ? FW_BOLD : FW_NORMAL;
    if (g_cfg.fontItalic >= 0)    lf->lfItalic     = (BYTE)g_cfg.fontItalic;
    if (g_cfg.fontUnderline >= 0) lf->lfUnderline  = (BYTE)g_cfg.fontUnderline;
    if (g_cfg.fontStrikeOut >= 0) lf->lfStrikeOut  = (BYTE)g_cfg.fontStrikeOut;
    if (g_cfg.nonAntialiasedFont) lf->lfQuality    = NONANTIALIASED_QUALITY;  // 3
}

static HFONT WINAPI HookedCreateFontIndirectA(LOGFONTA* lf)
{
    ApplyFontOverrides(lf);
    if (!g_origCreateFontIndirectA) return NULL;
    return g_origCreateFontIndirectA(lf);
}

// ---------------------------------------------------------------------------
// 32bpp color key 修复：PG3Draw.dll!sub_10002960
// ---------------------------------------------------------------------------
// 原代码：
//   mov ebx, 1
//   shl ebx, cl          ; cl = 表面色深
//   dec ebx              ; 得到 (1<<bpp)-1 掩码
// x86 的 shl 只取 cl 低 5 位，bpp=32 时等价于 shl 0 → 掩码 0，
// 于是 SetColorKey(0) 永远匹配不上洋红背景，文字/菜单底部漏出紫色。
// 这里在 bpp>=32 时把掩码直接设成 0（dec 后 = 0xFFFFFFFF）。
// 原指令序列（相对函数入口）：
//   0x2A0E: D3 E3          shl  ebx, cl
//   0x2A10: 8B 4C 24 38    mov  ecx, [esp+38h]
//   0x2A14: ...            （我们跳回这里继续）
static BYTE* g_colorKeyBack = NULL;
static BOOL  g_colorKeyFixInstalled = FALSE;

__declspec(naked) static void DetourColorKeyShift()
{
    __asm {
        cmp cl, 32
        jae short use_full_mask
        shl ebx, cl
        jmp short continue_orig
use_full_mask:
        xor ebx, ebx              // dec ebx 后得到 0xFFFFFFFF
continue_orig:
        mov ecx, dword ptr [esp+38h]   // 补回被 5 字节 hook 覆盖的指令
        jmp dword ptr [g_colorKeyBack]
    }
}

static void InstallColorKeyFix(HMODULE draw)
{
    if (g_colorKeyFixInstalled) return;
    g_colorKeyFixInstalled = TRUE;

    if (!g_cfg.fixColorKey32) {
        Log("FixColorKey32=0，跳过 color key 修复\n");
        return;
    }

    BYTE* target = (BYTE*)draw + g_cfg.colorKeyShiftRVA;
    // 校验原字节，防止 DLL 版本变化后 patch 到错误位置
    static const BYTE expect[5] = { 0xD3, 0xE3, 0x8B, 0x4C, 0x24 };
    if (memcmp(target, expect, 5) != 0) {
        Log("!! ColorKeyShiftRVA=0x%X 处字节不是 D3 E3 8B 4C 24，跳过\n",
            g_cfg.colorKeyShiftRVA);
        return;
    }

    g_colorKeyBack = target + 6;   // 0x2A14，mov ecx 之后的地址
    DWORD oldProt = 0;
    if (!VirtualProtect(target, 5, PAGE_EXECUTE_READWRITE, &oldProt)) {
        Log("!! ColorKey hook VirtualProtect 失败 err=%lu\n", GetLastError());
        return;
    }
    *target = 0xE9;                                  // jmp rel32
    DWORD rel = (DWORD)((BYTE*)DetourColorKeyShift - (target + 5));
    memcpy(target + 1, &rel, 4);
    FlushInstructionCache(GetCurrentProcess(), target, 5);
    VirtualProtect(target, 5, oldProt, &oldProt);
    Log("✓ ColorKey32 hook 已装：RVA=0x%X (shl ebx,cl -> bpp>=32 全掩码)\n",
        g_cfg.colorKeyShiftRVA);
}

// ---------------------------------------------------------------------------
// 文字颜色 / 阴影：PG3Draw.dll!LabelClass::SetText
// ---------------------------------------------------------------------------
// LabelClass 对象布局（IDA 0x10005A20 确认）：
//   +0x88 正文 COLORREF       （MakeLabel 的 a11）
//   +0x90 阴影 COLORREF       （MakeLabel 的 a13，传给 sub_10004F20）
//   +0x94 阴影开关 BYTE       （为 0 时跳过 4 方向 TextOut）
// 老 BUG：ClearType 会把阴影色与洋红透明键混合成粉色。这里直接覆盖颜色，
// 即使以后关掉非抗锯齿也不会再出现粉色阴影。
static BYTE* g_setTextBack = NULL;
static BOOL  g_setTextHookInstalled = FALSE;

static void __cdecl OnLabelSetText(void* self)
{
    if (!self) return;
    BYTE* p = (BYTE*)self;
    if (!PathActive(g_cfg.label) &&
        g_cfg.textColor == 0xFFFFFFFF && g_cfg.shadowColor == 0xFFFFFFFF &&
        g_cfg.shadowEnabled) return;
    COLORREF tc = PathTextColor(g_cfg.label);
    COLORREF sc = PathShadowColor(g_cfg.label);
    if (tc != 0xFFFFFFFF) *(COLORREF*)(p + 0x88) = tc;
    if (sc != 0xFFFFFFFF) *(COLORREF*)(p + 0x90) = sc;
    if (!PathShadowOn(g_cfg.label)) *(BYTE*)(p + 0x94) = 0;
}

__declspec(naked) static void DetourLabelSetText()
{
    __asm {
        pushad
        pushfd
        push ecx
        call OnLabelSetText
        add esp, 4
        popfd
        popad
        // 补回被 5 字节 hook 覆盖的 6 字节原指令
        sub esp, 10h
        push ebx
        mov ebx, ecx
        jmp dword ptr [g_setTextBack]
    }
}

static void InstallLabelSetTextHook(HMODULE draw)
{
    if (g_setTextHookInstalled) return;
    g_setTextHookInstalled = TRUE;

    if (!FontOverridesActive()) return;   // 没有任何颜色/阴影覆盖，不必 hook

    BYTE* target = (BYTE*)draw + g_cfg.labelSetTextRVA;
    static const BYTE expect[6] = { 0x83, 0xEC, 0x10, 0x53, 0x8B, 0xD9 };
    if (memcmp(target, expect, 6) != 0) {
        Log("!! LabelSetTextRVA=0x%X 处字节不匹配，跳过颜色/阴影 hook\n",
            g_cfg.labelSetTextRVA);
        return;
    }

    g_setTextBack = target + 6;
    DWORD oldProt = 0;
    if (!VirtualProtect(target, 5, PAGE_EXECUTE_READWRITE, &oldProt)) {
        Log("!! LabelSetText hook VirtualProtect 失败 err=%lu\n", GetLastError());
        return;
    }
    *target = 0xE9;
    DWORD rel = (DWORD)((BYTE*)DetourLabelSetText - (target + 5));
    memcpy(target + 1, &rel, 4);
    FlushInstructionCache(GetCurrentProcess(), target, 5);
    VirtualProtect(target, 5, oldProt, &oldProt);
    Log("✓ [Label] LabelClass::SetText hook 已装：RVA=0x%X\n", g_cfg.labelSetTextRVA);
}

// ---------------------------------------------------------------------------
// [Edit] EditClass::Predraw — 战役描述正文等
// ---------------------------------------------------------------------------
// IDA 0x10002FB0 确认对象布局：
//   +0x84 正文 COLORREF   （this+33 dword）
//   +0x94 阴影 COLORREF   （this+37 dword，传给 sub_10004F20）
//   +0x98 阴影开关 BYTE   （byte 152）
// 入口 6 字节：83 EC 14 53 55 56 (sub esp,14h; push ebx; push ebp; push esi)
static BYTE* g_editPredrawBack = NULL;
static BOOL  g_editHookInstalled = FALSE;

static void __cdecl OnEditPredraw(void* self)
{
    if (!self) return;
    BYTE* p = (BYTE*)self;
    COLORREF tc = PathTextColor(g_cfg.edit);
    COLORREF sc = PathShadowColor(g_cfg.edit);
    if (tc != 0xFFFFFFFF) *(COLORREF*)(p + 0x84) = tc;
    if (sc != 0xFFFFFFFF) *(COLORREF*)(p + 0x94) = sc;
    if (!PathShadowOn(g_cfg.edit)) *(BYTE*)(p + 0x98) = 0;
}

__declspec(naked) static void DetourEditPredraw()
{
    __asm {
        pushad
        pushfd
        push ecx
        call OnEditPredraw
        add esp, 4
        popfd
        popad
        // 补回被 hook 覆盖的 6 字节原指令
        sub esp, 14h
        push ebx
        push ebp
        push esi
        jmp dword ptr [g_editPredrawBack]
    }
}

static void InstallEditPredrawHook(HMODULE draw)
{
    if (g_editHookInstalled) return;
    g_editHookInstalled = TRUE;

    // 只有 edit 路径或全局段有颜色覆盖时才装
    if (!PathActive(g_cfg.edit) &&
        g_cfg.textColor == 0xFFFFFFFF && g_cfg.shadowColor == 0xFFFFFFFF &&
        g_cfg.shadowEnabled) return;

    BYTE* target = (BYTE*)draw + g_cfg.editPredrawRVA;
    static const BYTE expect[6] = { 0x83, 0xEC, 0x14, 0x53, 0x55, 0x56 };
    if (memcmp(target, expect, 6) != 0) {
        Log("!! EditPredrawRVA=0x%X 处字节不匹配，跳过 [Edit] hook\n",
            g_cfg.editPredrawRVA);
        return;
    }

    g_editPredrawBack = target + 6;
    DWORD oldProt = 0;
    if (!VirtualProtect(target, 6, PAGE_EXECUTE_READWRITE, &oldProt)) {
        Log("!! EditPredraw hook VirtualProtect 失败 err=%lu\n", GetLastError());
        return;
    }
    *target = 0xE9;
    DWORD rel = (DWORD)((BYTE*)DetourEditPredraw - (target + 5));
    memcpy(target + 1, &rel, 4);
    FlushInstructionCache(GetCurrentProcess(), target, 6);
    VirtualProtect(target, 6, oldProt, &oldProt);
    Log("✓ [Edit] EditClass::Predraw hook 已装：RVA=0x%X\n", g_cfg.editPredrawRVA);
}

// ---------------------------------------------------------------------------
// 全覆盖文字颜色：hook PG3Draw.dll 的 GDI SetTextColor 导入
// ---------------------------------------------------------------------------
// 游戏有三套文字类，各自字段偏移不同：
//   LabelClass::SetText   (0x5A20)  正文=+0x88 阴影=+0x90 开关=+0x94
//   EditClass::Predraw    (0x2FB0)  正文=+0x84 阴影=+0x94 开关=+0x98
//   EmbossLabelClass      (0x3DF0)  不走 GDI，颜色是立即数（见下）
// 前两者最终都调用 gdi32!SetTextColor。直接 hook 导入表即可一次覆盖所有
// GDI 文字，不必逐个 hook 对象字段。
//
// 区分正文/阴影：阴影由 sub_10004F20 绘制，它内部调用 SetTextColor。
// 用 _ReturnAddress() 判断调用是否来自该函数地址范围。
typedef COLORREF (WINAPI *PFN_SetTextColor)(HDC, COLORREF);
static PFN_SetTextColor g_origSetTextColor = NULL;
static DWORD g_drawBase = 0;   // PG3Draw.dll 基址，hook 安装时缓存

static COLORREF WINAPI HookedSetTextColor(HDC hdc, COLORREF color)
{
    if (!g_origSetTextColor) return color;

    // 调用方返回地址（PG3Draw.dll 内 call 之后的那条指令）
    DWORD ret = (DWORD)_ReturnAddress();
    DWORD base = g_drawBase;
    if (!base) return g_origSetTextColor(hdc, color);
    DWORD rva = ret - base;

    // Emboss 工作表面 sub_10003C40 里 SetTextColor(0xFF00FF) 是画 mask 用的
    // color key，绝不能覆盖，否则浮雕字的透明键会坏。
    if (rva >= g_cfg.embossDrawRVA &&
        rva < g_cfg.embossDrawRVA + g_cfg.embossDrawSize)
        return g_origSetTextColor(hdc, color);

    // 阴影由 sub_10004F20 绘制，其颜色来自对象字段（+0x90/+0x94），
    // 已被 Label/Edit 对象级 hook 改写；这里放行，避免统一覆盖。
    if (rva >= g_cfg.shadowDrawRVA &&
        rva < g_cfg.shadowDrawRVA + g_cfg.shadowDrawSize)
        return g_origSetTextColor(hdc, color);

    // 正文：按调用来源分派到对应路径配置
    const Cfg::PathCfg* pc = NULL;
    if (rva >= g_cfg.labelSetTextRVA && rva < g_cfg.labelSetTextRVA + 0x200)
        pc = &g_cfg.label;
    else if (rva >= g_cfg.editPredrawRVA && rva < g_cfg.editPredrawRVA + 0x400)
        pc = &g_cfg.edit;

    COLORREF want = pc ? PathTextColor(*pc) : g_cfg.textColor;
    if (want != 0xFFFFFFFF) color = want;
    return g_origSetTextColor(hdc, color);
}

static void InstallSetTextColorHook(HMODULE draw)
{
    if (!g_cfg.hookSetTextColor) {
        Log("HookSetTextColor=0，跳过 SetTextColor 全覆盖 hook\n");
        return;
    }
    if (!FontOverridesActive()) {
        Log("字体覆盖全部关闭，跳过 SetTextColor hook\n");
        return;
    }

    FARPROC* iat = FindImportIAT(draw, "gdi32.dll", "SetTextColor");
    if (!iat) {
        Log("!! 找不到 PG3Draw 的 SetTextColor IAT\n");
        return;
    }
    g_drawBase = (DWORD)draw;
    g_origSetTextColor = (PFN_SetTextColor)*iat;
    DWORD oldProt = 0;
    if (!VirtualProtect(iat, sizeof(FARPROC), PAGE_READWRITE, &oldProt)) {
        Log("!! SetTextColor hook VirtualProtect 失败 err=%lu\n", GetLastError());
        return;
    }
    *iat = (FARPROC)HookedSetTextColor;
    FlushInstructionCache(GetCurrentProcess(), iat, sizeof(FARPROC));
    VirtualProtect(iat, sizeof(FARPROC), oldProt, &oldProt);
    Log("✓ SetTextColor IAT 已装 @ %p：按返回地址分派 Label/Edit，放行阴影/Emboss mask\n", iat);
}

// ---------------------------------------------------------------------------
// [Outline] 字体描边：替换 PG3Draw!sub_10004F20
// ---------------------------------------------------------------------------
// 原函数只画 4 个 ±1 像素的阴影点：
//   SetTextColor(hdc, color); SetBkMode(hdc, TRANSPARENT);
//   TextOutA(x-1,y) / (x,y-1) / (x+1,y) / (x,y+1)
// 800x600 画面被拉伸后这点阴影几乎看不见。这里整段替换该函数，按 ini
// 配置画半径 0..4 的环形描边；颜色默认继承 ShadowColor（000000）。
// 调用方在返回后会自己画正文，所以这里只画描边，不画正文。
//
// 用 gdi32 的真实入口（GetProcAddress）而不是 PG3Draw 的 IAT，避免和
// HookedSetTextColor / HookedCreateFontIndirectA 互相递归。
typedef int   (WINAPI *PFN_SetBkMode)(HDC, int);
typedef BOOL  (WINAPI *PFN_TextOutA)(HDC, int, int, LPCSTR, int);
typedef COLORREF (WINAPI *PFN_SetBkColor)(HDC, COLORREF);
typedef HPEN  (WINAPI *PFN_CreatePen)(int, int, COLORREF);
typedef HBRUSH (WINAPI *PFN_CreateSolidBrush)(COLORREF);
typedef HGDIOBJ (WINAPI *PFN_SelectObject)(HDC, HGDIOBJ);
typedef BOOL  (WINAPI *PFN_Rectangle)(HDC, int, int, int, int);
typedef BOOL  (WINAPI *PFN_DeleteObject)(HGDIOBJ);
// PG3Draw!GdiClass::BeginPreDraw / EndPreDraw（__thiscall，内部私有函数）
typedef HDC (__thiscall *PFN_BeginPreDraw)(void*);
typedef void (__thiscall *PFN_EndPreDraw)(void*);
static PFN_SetTextColor g_realSetTextColor = NULL;
static PFN_SetBkMode g_realSetBkMode = NULL;
static PFN_TextOutA  g_realTextOutA  = NULL;
static PFN_SetBkColor g_realSetBkColor = NULL;
static PFN_CreatePen g_realCreatePen = NULL;
static PFN_CreateSolidBrush g_realCreateSolidBrush = NULL;
static PFN_SelectObject g_realSelectObject = NULL;
static PFN_Rectangle g_realRectangle = NULL;
static PFN_DeleteObject g_realDeleteObject = NULL;
static PFN_BeginPreDraw g_beginPreDraw = NULL;
static PFN_EndPreDraw   g_endPreDraw   = NULL;
static BOOL  g_outlineHookInstalled = FALSE;
static BOOL  g_embossHookInstalled = FALSE;
static BYTE* g_shadowDrawBack = NULL;   // 仅用于日志/诊断

static void InitOutlineGdi(HMODULE draw = NULL)
{
    // draw 句柄只在第一次传入，必须无条件缓存这两个内部函数地址。
    if (draw) {
        g_beginPreDraw = (PFN_BeginPreDraw)((BYTE*)draw + 0x4E30);
        g_endPreDraw   = (PFN_EndPreDraw)  ((BYTE*)draw + 0x4F00);
    }
    if (g_realSetTextColor && g_realSetBkMode && g_realTextOutA &&
        g_realSetBkColor && g_realCreatePen && g_realCreateSolidBrush &&
        g_realSelectObject && g_realRectangle && g_realDeleteObject) return;
    HMODULE gdi = GetModuleHandleW(L"gdi32.dll");
    if (!gdi) gdi = LoadLibraryW(L"gdi32.dll");
    if (!gdi) return;
    g_realSetTextColor     = (PFN_SetTextColor)     GetProcAddress(gdi, "SetTextColor");
    g_realSetBkMode        = (PFN_SetBkMode)        GetProcAddress(gdi, "SetBkMode");
    g_realTextOutA         = (PFN_TextOutA)         GetProcAddress(gdi, "TextOutA");
    g_realSetBkColor       = (PFN_SetBkColor)       GetProcAddress(gdi, "SetBkColor");
    g_realCreatePen        = (PFN_CreatePen)        GetProcAddress(gdi, "CreatePen");
    g_realCreateSolidBrush = (PFN_CreateSolidBrush) GetProcAddress(gdi, "CreateSolidBrush");
    g_realSelectObject     = (PFN_SelectObject)     GetProcAddress(gdi, "SelectObject");
    g_realRectangle        = (PFN_Rectangle)        GetProcAddress(gdi, "Rectangle");
    g_realDeleteObject     = (PFN_DeleteObject)     GetProcAddress(gdi, "DeleteObject");
}

// 根据调用 sub_10004F20 的返回地址判断属于哪条文字路径。
// 实测调用点：Edit 0x100030D8/31A8/32A9，Label 0x10005B95，
// 另一个列表类 0x10006599（按全局配置处理）。
static const Cfg::PathCfg* OutlinePathForReturn(DWORD ret)
{
    DWORD base = g_drawBase;
    if (!base || ret < base) return NULL;
    DWORD rva = ret - base;
    if (rva >= g_cfg.editPredrawRVA  && rva < g_cfg.editPredrawRVA  + 0x600)
        return &g_cfg.edit;
    if (rva >= g_cfg.labelSetTextRVA && rva < g_cfg.labelSetTextRVA + 0x600)
        return &g_cfg.label;
    return NULL;
}

static void __cdecl OnShadowDrawOutline(DWORD ret, void* self,
                                        int x, int y, LPCSTR str, int len,
                                        COLORREF fallbackColor)
{
    if (!self || !str || len <= 0) return;
    InitOutlineGdi();
    if (!g_realTextOutA || !g_realSetTextColor || !g_realSetBkMode) return;

    const Cfg::PathCfg* pc = OutlinePathForReturn(ret);
    int radius = g_cfg.outlineRadius;
    int style  = g_cfg.outlineStyle;
    COLORREF color = g_cfg.outlineColor;
    if (pc) {
        if (pc->outlineRadius >= 0) radius = pc->outlineRadius;
        if (pc->outlineStyle  >= 0) style  = pc->outlineStyle;
        if (pc->outlineColor  != 0xFFFFFFFF) color = pc->outlineColor;
    }
    if (radius <= 0) return;
    if (radius > 4) radius = 4;
    // 没有单独指定颜色时，沿用游戏/对象级 hook 已算好的阴影色。
    if (color == 0xFFFFFFFF) color = fallbackColor;

    HDC hdc = *(HDC*)((BYTE*)self + 0x7C);   // IDA: sub_10004F20 用 [esi+7Ch]
    if (!hdc) return;

    g_realSetTextColor(hdc, color);
    g_realSetBkMode(hdc, 1);                  // TRANSPARENT

    // style=0：只画 ±dx / ±dy（等价于原版 4 方向，半径可调）
    // style=1：画 Chebyshev 环，含斜角，描边更连续（默认）
    for (int r = 1; r <= radius; ++r) {
        for (int dy = -r; dy <= r; ++dy) {
            for (int dx = -r; dx <= r; ++dx) {
                if (style == 0) {
                    if ((dx != 0 && dy != 0) ||
                        (dx != 0 && dx != r && dx != -r) ||
                        (dy != 0 && dy != r && dy != -r)) continue;
                } else {
                    if (dx != -r && dx != r && dy != -r && dy != r) continue;
                }
                if (dx == 0 && dy == 0) continue;
                g_realTextOutA(hdc, x + dx, y + dy, str, len);
            }
        }
    }
}

// 原函数 6 个栈参数（含返回地址）：
//   [esp] ret  [esp+4] x  [esp+8] y  [esp+0xC] str  [esp+0x10] len  [esp+0x14] color
// ecx = self。这里保存所有 callee-save 寄存器，重写为普通 __cdecl 调用，
// 最后 retn 14h 保持 __userpurge 的清栈约定。
__declspec(naked) static void DetourShadowDrawOutline()
{
    __asm {
        push ebx
        push ebp
        push esi
        push edi
        push ecx
        // [esp+00]=self [esp+04]=edi [esp+08]=esi [esp+0C]=ebp
        // [esp+10]=ebx [esp+14]=ret [esp+18]=x [esp+1C]=y
        // [esp+20]=str [esp+24]=len [esp+28]=color
        mov eax, dword ptr [esp+14h]
        mov ecx, dword ptr [esp+18h]
        mov edx, dword ptr [esp+1Ch]
        mov ebx, dword ptr [esp+20h]
        mov esi, dword ptr [esp+24h]
        mov edi, dword ptr [esp+28h]
        mov ebp, dword ptr [esp+00h]
        push edi                 // color
        push esi                 // len
        push ebx                 // str
        push edx                 // y
        push ecx                 // x
        push ebp                 // self
        push eax                 // ret
        call OnShadowDrawOutline
        add esp, 1Ch
        pop ecx
        pop edi
        pop esi
        pop ebp
        pop ebx
        retn 14h
    }
}

// ---------------------------------------------------------------------------
// [Emboss outline] 浮雕大字（主菜单、战役标题、将领姓名）
// ---------------------------------------------------------------------------
// EmbossLabelClass 不走 GDI 正文路径：sub_10003C40 先把文字画成洋红 mask，
// 再由 sub_10002480 按亮度系数逐像素染色。上面的 sub_10004F20 hook 覆盖不到
// 标题类文字，所以这里整段替换 sub_10003C40，在画 mask 时额外画一圈文字。
// 只在 x==1&&y==1 那一层（最近的浮雕阴影层）加描边，避免 7 层重复描边。
// 描边颜色仍是洋红 mask，最终颜色由该层 ShadowBrightness 决定。
static void __cdecl OnEmbossMaskDraw(int x, int y, LPCSTR text,
                                     void* obj, HFONT font)
{
    InitOutlineGdi();
    if (!g_beginPreDraw || !g_endPreDraw || !g_realTextOutA ||
        !g_realCreatePen || !g_realCreateSolidBrush || !g_realSelectObject ||
        !g_realRectangle || !g_realDeleteObject || !g_realSetBkColor ||
        !g_realSetBkMode || !g_realSetTextColor) return;
    if (!text || !obj || !font) return;
    int len = (int)strlen(text);

    HDC hdc = g_beginPreDraw(obj);
    if (!hdc) return;

    HPEN pen = g_realCreatePen(0, 0, 0xFF);
    HBRUSH brush = g_realCreateSolidBrush(0xFF);
    HGDIOBJ oldBrush = g_realSelectObject(hdc, brush);
    HGDIOBJ oldPen = g_realSelectObject(hdc, pen);
    BYTE* o = (BYTE*)obj;
    int w = *(int*)(o + 0x50) - *(int*)(o + 0x48);
    int h = *(int*)(o + 0x4C) - *(int*)(o + 0x44);
    g_realRectangle(hdc, 0, 0, w, h);
    g_realDeleteObject(brush);
    g_realDeleteObject(pen);
    g_realSetBkColor(hdc, 0xFF);
    g_realSetBkMode(hdc, 2);
    g_realSetTextColor(hdc, 0xFF00FF);
    HGDIOBJ oldFont = g_realSelectObject(hdc, font);

    g_realTextOutA(hdc, x, y, text, len);

    if (g_cfg.outlineEnabled && x == 1 && y == 1) {
        int radius = g_cfg.emboss.outlineRadius >= 0 ?
                     g_cfg.emboss.outlineRadius : g_cfg.outlineRadius;
        int style  = g_cfg.emboss.outlineStyle  >= 0 ?
                     g_cfg.emboss.outlineStyle  : g_cfg.outlineStyle;
        if (radius > 4) radius = 4;
        g_realSetTextColor(hdc, 0xFF00FF);
        for (int r = 1; r <= radius; ++r) {
            for (int dy = -r; dy <= r; ++dy) {
                for (int dx = -r; dx <= r; ++dx) {
                    if (style == 0) {
                        if ((dx != 0 && dy != 0) ||
                            (dx != 0 && dx != r && dx != -r) ||
                            (dy != 0 && dy != r && dy != -r)) continue;
                    } else {
                        if (dx != -r && dx != r && dy != -r && dy != r) continue;
                    }
                    if (dx == 0 && dy == 0) continue;
                    g_realTextOutA(hdc, dx, dy, text, len);
                }
            }
        }
    }

    g_realSelectObject(hdc, oldFont);
    g_endPreDraw(obj);
    (void)oldBrush; (void)oldPen;   // 原版也不恢复 brush/pen，保持一致
}

__declspec(naked) static void DetourEmbossMaskDraw()
{
    __asm {
        push ebx
        push ebp
        push esi
        push edi
        push ecx
        // THREE-DWORD 结构体按值传栈：[esp+20]=text [esp+24]=obj [esp+28]=font
        // [esp+14]=ret [esp+18]=x [esp+1C]=y
        mov eax, dword ptr [esp+18h]   // x
        mov ecx, dword ptr [esp+1Ch]   // y
        mov edx, dword ptr [esp+20h]   // text
        mov ebx, dword ptr [esp+24h]   // obj
        mov esi, dword ptr [esp+28h]   // font
        push esi                       // font
        push ebx                       // obj
        push edx                       // text
        push ecx                       // y
        push eax                       // x
        call OnEmbossMaskDraw
        add esp, 14h
        pop ecx
        pop edi
        pop esi
        pop ebp
        pop ebx
        retn
    }
}

static void InstallEmbossOutlineHook(HMODULE draw)
{
    if (g_embossHookInstalled) return;
    g_embossHookInstalled = TRUE;

    if (!g_cfg.outlineEnabled) {
        Log("Font.Outline=0，浮雕标题保持原样\n");
        return;
    }
    InitOutlineGdi(draw);
    if (!g_beginPreDraw || !g_endPreDraw || !g_realCreatePen) {
        Log("!! [Emboss outline] 取不到绘制入口，跳过\n");
        return;
    }
    BYTE* target = (BYTE*)draw + g_cfg.embossDrawRVA;
    static const BYTE expect[5] = { 0x51, 0x56, 0x57, 0x8B, 0x7C };
    if (memcmp(target, expect, sizeof(expect)) != 0) {
        Log("!! [Emboss outline] EmbossDrawRVA=0x%X 字节不匹配，跳过\n",
            g_cfg.embossDrawRVA);
        return;
    }
    DWORD oldProt = 0;
    if (!VirtualProtect(target, 5, PAGE_EXECUTE_READWRITE, &oldProt)) {
        Log("!! [Emboss outline] VirtualProtect 失败 err=%lu\n", GetLastError());
        return;
    }
    *target = 0xE9;
    DWORD rel = (DWORD)((BYTE*)DetourEmbossMaskDraw - (target + 5));
    memcpy(target + 1, &rel, 4);
    FlushInstructionCache(GetCurrentProcess(), target, 5);
    VirtualProtect(target, 5, oldProt, &oldProt);
    Log("✓ [Emboss outline] 浮雕描边 hook 已装：RVA=0x%X radius=%d style=%d\n",
        g_cfg.embossDrawRVA,
        g_cfg.emboss.outlineRadius >= 0 ? g_cfg.emboss.outlineRadius : g_cfg.outlineRadius,
        g_cfg.emboss.outlineStyle >= 0 ? g_cfg.emboss.outlineStyle : g_cfg.outlineStyle);
}

static void InstallOutlineHook(HMODULE draw)
{
    if (g_outlineHookInstalled) return;
    g_outlineHookInstalled = TRUE;

    if (!g_cfg.outlineEnabled) {
        Log("Font.Outline=0，保持游戏原 4 方向阴影\n");
        return;
    }
    InitOutlineGdi();
    if (!g_realTextOutA || !g_realSetTextColor || !g_realSetBkMode) {
        Log("!! [Outline] 取不到 gdi32 入口，跳过描边 hook\n");
        return;
    }

    g_drawBase = (DWORD)draw;   // HookSetTextColor=0 时也要能分派路径
    BYTE* target = (BYTE*)draw + g_cfg.shadowDrawRVA;
    static const BYTE expect[5] = { 0x8B, 0x44, 0x24, 0x14, 0x53 };
    if (memcmp(target, expect, sizeof(expect)) != 0) {
        Log("!! [Outline] ShadowDrawRVA=0x%X 字节不匹配(%02X %02X %02X %02X %02X)，跳过\n",
            g_cfg.shadowDrawRVA, target[0], target[1], target[2], target[3], target[4]);
        return;
    }

    g_shadowDrawBack = target + 5;
    DWORD oldProt = 0;
    if (!VirtualProtect(target, 5, PAGE_EXECUTE_READWRITE, &oldProt)) {
        Log("!! [Outline] VirtualProtect 失败 err=%lu\n", GetLastError());
        return;
    }
    *target = 0xE9;                                  // jmp rel32，整段替换
    DWORD rel = (DWORD)((BYTE*)DetourShadowDrawOutline - (target + 5));
    memcpy(target + 1, &rel, 4);
    FlushInstructionCache(GetCurrentProcess(), target, 5);
    VirtualProtect(target, 5, oldProt, &oldProt);
    Log("✓ [Outline] 描边 hook 已装：RVA=0x%X radius=%d style=%d color=%08X\n",
        g_cfg.shadowDrawRVA, g_cfg.outlineRadius, g_cfg.outlineStyle,
        g_cfg.outlineColor);
}

// ---------------------------------------------------------------------------
// [Emboss] EmbossLabelClass — 像素染色浮雕字
// ---------------------------------------------------------------------------
// 颜色不是 COLORREF，而是 sub_10002480(surface, a2_float, color_key) 的
// 亮度系数 a2。三个调用的 a2 是硬编码 push 立即数：
//   0x4000: 0.5  主字亮度
//   0x4010: 0.5  阴影方向1
//   0x4020: 0.25 阴影方向2
// 通过 patch 这 4 字节立即数实现每条路径独立的亮度调节（不改 color key）。
static BOOL g_embossPatchInstalled = FALSE;

static BOOL PatchFloatImm(HMODULE draw, DWORD rva, float value, const char* name)
{
    BYTE* p = (BYTE*)draw + rva;
    if (p[0] != 0x68) {   // 68 xx xx xx xx = push imm32
        Log("!! [Emboss] %s RVA=0x%X 首字节=%02X 不是 push，跳过\n",
            name, rva, p[0]);
        return FALSE;
    }
    DWORD imm = 0;
    memcpy(&imm, &value, 4);
    DWORD oldProt = 0;
    if (!VirtualProtect(p + 1, 4, PAGE_READWRITE, &oldProt)) {
        Log("!! [Emboss] %s VirtualProtect 失败 err=%lu\n", name, GetLastError());
        return FALSE;
    }
    memcpy(p + 1, &imm, 4);
    FlushInstructionCache(GetCurrentProcess(), p + 1, 4);
    VirtualProtect(p + 1, 4, oldProt, &oldProt);
    Log("✓ [Emboss] %s RVA=0x%X -> %.2f\n", name, rva, value);
    return TRUE;
}

static void InstallEmbossHooks(HMODULE draw)
{
    if (g_embossPatchInstalled) return;
    g_embossPatchInstalled = TRUE;

    if (g_cfg.embossMainBright < 0.0f && g_cfg.embossShadowBright < 0.0f) {
        Log("[Emboss] MainBrightness/ShadowBrightness 未设置，保持原样\n");
        return;
    }
    if (g_cfg.embossMainBright >= 0.0f)
        PatchFloatImm(draw, g_cfg.embossMainFloatRVA,
                      g_cfg.embossMainBright, "MainBrightness");
    if (g_cfg.embossShadowBright >= 0.0f) {
        PatchFloatImm(draw, g_cfg.embossSh1FloatRVA,
                      g_cfg.embossShadowBright, "Shadow1Brightness");
        PatchFloatImm(draw, g_cfg.embossSh2FloatRVA,
                      g_cfg.embossShadowBright, "Shadow2Brightness");
    }
}

// ---------------------------------------------------------------------------
// TestCooperativeLevel 空 lpDD 兜底（PG3Draw.dll）
// ---------------------------------------------------------------------------
// 函数本体（0x10006C30）：
//   mov eax,[ecx+10h]   ; lpDD
//   push eax
//   mov ecx,[eax]       ; ← lpDD 为空时在此崩溃（历史 8/9 份 dump）
//   call [ecx+68h]
//   retn
// 在 0x10006C34 处（mov ecx,[eax] 起 5 字节）装 hook：
//   lpDD==0 → 返回 DDERR_SURFACELOST(0x887601C2)，不再解引用；
//   否则走 trampoline 执行原 5 字节并跳回 0x10006C39。
// 注意栈：进入 hook 时 [esp]=lpDD（push eax 的结果），[esp+4]=返回地址。
// 走兜底分支要先 add esp,4 弹掉这个 push，retn 才能正确返回。
// ---------------------------------------------------------------------------
static InlineHook g_hookTestCoop;
static void* g_trampTestCoop = NULL;
static volatile LONG g_testCoopGuarded = 0;

__declspec(naked) static void DetourTestCoop()
{
    __asm {
        test    eax, eax
        jnz     short go_orig
        add     esp, 4                 ; 弹掉 push eax
        mov     eax, 887601C2h         ; DDERR_SURFACELOST
        retn
go_orig:
        jmp     dword ptr [g_trampTestCoop]
    }
}

static void InstallTestCoopHook(HMODULE draw)
{
    if (!g_cfg.fixTestCoop) {
        Log("FixTestCoop=0，跳过 TestCooperativeLevel 兜底\n");
        return;
    }
    static const BYTE expected[5] = { 0x8B,0x08,0xFF,0x51,0x68 };
    BYTE* target = (BYTE*)draw + g_cfg.testCoopRVA + 4;   // 0x6C34 (mov ecx,[eax])
    if (memcmp(target, expected, sizeof(expected)) != 0) {
        Log("!! TestCoop hook 字节校验失败(%02X %02X %02X)，跳过\n",
            target[0], target[1], target[2]);
        return;
    }
    g_trampTestCoop = g_hookTestCoop.tramp;
    if (InstallInlineHook(&g_hookTestCoop, target,
                          (void*)DetourTestCoop, 5)) {
        Log("✓ TestCoop 兜底 hook 已装：RVA=0x%X (lpDD=NULL -> DDERR_SURFACELOST)\n",
            g_cfg.testCoopRVA + 4);
    } else {
        Log("!! TestCoop hook 安装失败\n");
    }
}

static void InstallDrawHooks()
{
    if (g_drawHooksInstalled) return;
    g_drawHooksInstalled = TRUE;                 // 只尝试一次

    HMODULE draw = GetModuleHandleW(L"PG3Draw.dll");
    if (!draw) {
        Log("!! PG3Draw.dll 未加载，Draw hook 跳过\n");
        return;
    }
    LogW(L"PG3Draw.dll @ %p\n", draw);

    if (g_cfg.nonAntialiasedFont || FontOverridesActive()) {
        FARPROC* iat = FindImportIAT(draw, "gdi32.dll", "CreateFontIndirectA");
        if (!iat) {
            Log("!! 找不到 PG3Draw 的 CreateFontIndirectA IAT\n");
        } else {
            g_origCreateFontIndirectA = (PFN_CreateFontIndirectA)*iat;
            DWORD oldProt = 0;
            if (VirtualProtect(iat, sizeof(FARPROC), PAGE_READWRITE, &oldProt)) {
                *iat = (FARPROC)HookedCreateFontIndirectA;
                FlushInstructionCache(GetCurrentProcess(), iat, sizeof(FARPROC));
                VirtualProtect(iat, sizeof(FARPROC), oldProt, &oldProt);
                Log("✓ 字体 hook 已装：CreateFontIndirectA IAT @ %p (name/size/style/AA)\n", iat);
            } else {
                Log("!! 字体 hook VirtualProtect 失败 err=%lu\n", GetLastError());
            }
        }
    } else {
        Log("字体覆盖全部关闭，跳过 CreateFontIndirectA hook\n");
    }

    InstallLabelSetTextHook(draw);
    InstallEditPredrawHook(draw);
    InstallSetTextColorHook(draw);
    InstallOutlineHook(draw);
    InstallEmbossOutlineHook(draw);
    InstallEmbossHooks(draw);
    InstallColorKeyFix(draw);
    InstallTestCoopHook(draw);
}

// ---------------------------------------------------------------------------
// NiceBlit 空矩形崩溃保护（PG3Rendr.dll）
// ---------------------------------------------------------------------------
// 崩溃链（由 PG3-1.exe.28864.dmp + IDA 还原）：
//   sub_10032E20 = Terrain.cpp NiceBlit，用 IDirectDrawSurface4::BltFast 贴图。
//   调用方（sub_10032157 / sub_10032980 等）一律把 lpSrcRect(第 5 个栈参数)
//   传 NULL。现代 DirectDraw 不接受 NULL 源矩形，返回 DDERR_UNSUPPORTED
//   (0x80004001)。游戏错误分支 0x10032F1C 打完日志后掉进 0x10032F2B：
//       mov edx,[ebx+8]   ; ebx = NULL → 访问 0x8 → 0xC0000005
//   然后才用 Blt 重试。NULL 矩形是游戏自身的 BUG，不是我们的 hook 引入的。
//
// 修法两层：
//   1) 入口 hook：arg5==NULL 时换成按源表面查询出来的「整张表面」矩形，
//      让 BltFast 正常成功（语义上 NULL 本来就等于整张表面）。
//   2) 0x10032F2B 兜底 hook：万一仍有路径带着 NULL 走到错误分支，
//      把 ebx 换成合法矩形再执行原指令，保证不再解引用空指针。
// ---------------------------------------------------------------------------
static InlineHook g_hookNiceBlitEntry;
static InlineHook g_hookNiceBlitCrash;
static void* g_trampNiceBlitEntry = NULL;
static void* g_trampNiceBlitCrash = NULL;
static RECT   g_niceBlitRect = { 0, 0, 800, 600 };
static volatile LONG g_niceBlitFixed = 0;

// IDirectDrawSurface4::GetSurfaceDesc = vtable[22] (byte 0x58)
// DDSURFACEDESC2 布局：dwSize@0 dwFlags@4 dwHeight@8 dwWidth@0xC
extern "C" RECT* __stdcall NiceBlitFullRect(void* surface)
{
    g_niceBlitRect.left = 0;
    g_niceBlitRect.top = 0;
    g_niceBlitRect.right = 800;
    g_niceBlitRect.bottom = 600;

    if (surface) {
        void** vtbl = *(void***)surface;
        if (vtbl) {
            typedef LONG (WINAPI *PFN_GetSurfaceDesc)(void*, void*);
            PFN_GetSurfaceDesc getDesc = (PFN_GetSurfaceDesc)vtbl[22];
            unsigned char desc[0x80] = { 0 };
            *(DWORD*)desc = 0x7C;                 // DDSURFACEDESC2.dwSize
            __try {
                if (getDesc(surface, desc) >= 0) {
                    DWORD w = *(DWORD*)(desc + 0x0C);
                    DWORD h = *(DWORD*)(desc + 0x08);
                    if (w > 0 && h > 0 && w < 0x8000 && h < 0x8000) {
                        g_niceBlitRect.right = (LONG)w;
                        g_niceBlitRect.bottom = (LONG)h;
                    }
                }
            } __except (EXCEPTION_EXECUTE_HANDLER) {
                // 表面已失效：保留 800x600 兜底矩形
            }
        }
    }

    if (g_niceBlitFixed < 8) {
        LONG n = InterlockedIncrement(&g_niceBlitFixed);
        Log("[NiceBlit] 第 %ld 次：NULL 源矩形 -> 合成 %ldx%ld\n",
            n, g_niceBlitRect.right, g_niceBlitRect.bottom);
    }
    return &g_niceBlitRect;
}

// 入口现场：[esp]=ret, +4=arg1(dest), +10=arg4(src surface), +14=arg5(rect)
__declspec(naked) static void DetourNiceBlitEntry()
{
    __asm {
        cmp     dword ptr [esp+14h], 0
        jne     short go_orig
        push    eax
        push    ecx
        push    edx
        mov     eax, [esp+1Ch]              ; 原 [esp+10h] = 源表面
        push    eax
        call    NiceBlitFullRect            ; stdcall, eax = RECT*
        mov     [esp+20h], eax              ; 写回 arg5 槽位（原 [esp+14h]）
        pop     edx
        pop     ecx
        pop     eax
go_orig:
        jmp     dword ptr [g_trampNiceBlitEntry]
    }
}

// 错误分支现场：ebx = NULL 矩形，ebp = 源表面
__declspec(naked) static void DetourNiceBlitCrash()
{
    __asm {
        test    ebx, ebx
        jne     short go_orig
        push    eax
        push    ecx
        push    edx
        push    ebp
        call    NiceBlitFullRect            ; stdcall, eax = RECT*
        mov     ebx, eax
        pop     edx
        pop     ecx
        pop     eax
go_orig:
        jmp     dword ptr [g_trampNiceBlitCrash]
    }
}

static void InstallNiceBlitHooks(HMODULE rendr)
{
    if (!g_cfg.fixNiceBlit) {
        Log("FixNiceBlit=0，跳过 NiceBlit 崩溃保护\n");
        return;
    }

    static const BYTE entryExpected[7] = { 0x83,0xEC,0x14,0x8B,0x4C,0x24,0x2C };
    static const BYTE crashExpected[5] = { 0x8B,0x53,0x08,0x8B,0x33 };
    BYTE* base   = (BYTE*)rendr;
    BYTE* entry  = base + g_cfg.niceBlitEntryRVA;
    BYTE* crash  = base + g_cfg.niceBlitCrashRVA;

    if (g_cfg.niceBlitEntryFix) {
        if (memcmp(entry, entryExpected, sizeof(entryExpected)) != 0) {
            Log("!! NiceBlit 入口字节校验失败(%02X %02X %02X)，跳过，RVA 可能变了\n",
                entry[0], entry[1], entry[2]);
        } else {
            g_trampNiceBlitEntry = g_hookNiceBlitEntry.tramp;
            if (InstallInlineHook(&g_hookNiceBlitEntry, entry,
                                  (void*)DetourNiceBlitEntry, 7)) {
                Log("✓ NiceBlit 入口 hook 已装：RVA=0x%X (NULL 源矩形 -> 全表面 RECT)\n",
                    g_cfg.niceBlitEntryRVA);
            } else {
                Log("!! NiceBlit 入口 hook 安装失败\n");
            }
        }
    } else {
        Log("NiceBlitEntryFix=0，跳过入口 hook\n");
    }

    if (g_cfg.niceBlitCrashFix) {
        if (memcmp(crash, crashExpected, sizeof(crashExpected)) != 0) {
            Log("!! NiceBlit 崩溃点字节校验失败(%02X %02X %02X)，跳过，RVA 可能变了\n",
                crash[0], crash[1], crash[2]);
        } else {
            g_trampNiceBlitCrash = g_hookNiceBlitCrash.tramp;
            if (InstallInlineHook(&g_hookNiceBlitCrash, crash,
                                  (void*)DetourNiceBlitCrash, 5)) {
                Log("✓ NiceBlit 崩溃点兜底 hook 已装：RVA=0x%X\n",
                    g_cfg.niceBlitCrashRVA);
            } else {
                Log("!! NiceBlit 崩溃点 hook 安装失败\n");
            }
        }
    } else {
        Log("NiceBlitCrashFix=0，跳过崩溃点兜底 hook\n");
    }
}

static void InstallRenderHooks()
{
    if (g_renderHooksInstalled) return;
    g_renderHooksInstalled = TRUE;              // 只尝试一次

    HMODULE rendr = GetModuleHandleW(L"PG3Rendr.dll");
    if (!rendr) {
        Log("!! PG3Rendr.dll 未加载，渲染 hook 跳过\n");
        return;
    }
    LogW(L"PG3Rendr.dll @ %p\n", rendr);

    if (g_cfg.forceBPP) {
        g_forcedBPP = g_cfg.forcedBPP;
        g_fullscreenW = g_cfg.fullscreenW;
        g_fullscreenH = g_cfg.fullscreenH;
        g_trampBpp = g_hookBpp.tramp;
        if (InstallInlineHook(&g_hookBpp,
                              (BYTE*)rendr + g_cfg.rendrForceBppRVA,
                              (void*)DetourForceBpp, 5)) {
            Log("✓ ForceBPP hook 已装：RVA=0x%X -> %d 位色，全屏 %dx%d\n",
                g_cfg.rendrForceBppRVA, g_forcedBPP,
                g_fullscreenW, g_fullscreenH);
        } else {
            Log("!! ForceBPP hook 安装失败\n");
        }
    }

    if (g_cfg.windowMode > 0) {
        g_trampCreate = g_hookCreate.tramp;
        // sub esp,90h 是 6 字节 + push ebx 1 字节，必须整条覆盖 7 字节，
        // 否则 trampoline 会从 sub 的立即数中间开始执行。
        if (InstallInlineHook(&g_hookCreate,
                              (BYTE*)rendr + g_cfg.rendrCreateRVA,
                              (void*)DetourRenderCreate, 7)) {
            Log("✓ WindowMode hook 已装：RVA=0x%X (mode=%d)\n",
                g_cfg.rendrCreateRVA, g_cfg.windowMode);
        } else {
            Log("!! WindowMode hook 安装失败\n");
        }
    }

    InstallNiceBlitHooks(rendr);

    if (g_cfg.logRendrErrors) {
        FARPROC* iat = FindImportIAT(rendr, "kernel32.dll", "OutputDebugStringA");
        if (iat) {
            DWORD oldProt = 0;
            if (VirtualProtect(iat, sizeof(FARPROC), PAGE_READWRITE, &oldProt)) {
                *iat = (FARPROC)LogRendrOutput;
                FlushInstructionCache(GetCurrentProcess(), iat, sizeof(FARPROC));
                VirtualProtect(iat, sizeof(FARPROC), oldProt, &oldProt);
                Log("✓ Rendr OutputDebugString 已捕获 @ %p\n", iat);
            }
        } else {
            Log("!! 找不到 Rendr 的 OutputDebugStringA IAT\n");
        }
    }

    if (g_cfg.skipClipCursor) {
        FARPROC* iat = FindImportIAT(GetModuleHandle(NULL), "user32.dll", "ClipCursor");
        if (iat) {
            DWORD oldProt = 0;
            if (VirtualProtect(iat, sizeof(FARPROC), PAGE_READWRITE, &oldProt)) {
                *iat = (FARPROC)NoClipCursor;
                FlushInstructionCache(GetCurrentProcess(), iat, sizeof(FARPROC));
                VirtualProtect(iat, sizeof(FARPROC), oldProt, &oldProt);
                Log("✓ ClipCursor IAT 已替换 @ %p\n", iat);
            } else {
                Log("!! ClipCursor IAT VirtualProtect 失败\n");
            }
        } else {
            Log("!! 找不到 ClipCursor IAT\n");
        }
    }
}

// ASI 加载时 PG3Rendr.dll / PG3Draw.dll 可能还没就绪，开一个线程轮询安装
static DWORD WINAPI RenderInitThread(LPVOID /*param*/)
{
    BOOL drawDone  = !(g_cfg.nonAntialiasedFont || FontOverridesActive() ||
                       g_cfg.fixColorKey32 || g_cfg.fixTestCoop);
    BOOL rendrDone = FALSE;
    for (int i = 0; i < 600; i++) {              // 最多等 30 秒
        if (!drawDone && GetModuleHandleW(L"PG3Draw.dll")) {
            InstallDrawHooks();
            drawDone = TRUE;
        }
        if (!rendrDone && GetModuleHandleW(L"PG3Rendr.dll")) {
            InstallRenderHooks();
            rendrDone = TRUE;
        }
        if (drawDone && rendrDone) return 0;
        Sleep(50);
    }
    if (!drawDone)  Log("!! 等待 PG3Draw.dll 超时\n");
    if (!rendrDone) Log("!! 等待 PG3Rendr.dll 超时\n");
    return 0;
}

// ---------------------------------------------------------------------------
// 崩溃取证：向量化异常处理器，把访问违例的位置直接写进日志
// ---------------------------------------------------------------------------
static LONG CALLBACK VectoredHandler(PEXCEPTION_POINTERS info)
{
    if (!info || !info->ExceptionRecord) return EXCEPTION_CONTINUE_SEARCH;
    DWORD code = info->ExceptionRecord->ExceptionCode;
    if (code != EXCEPTION_ACCESS_VIOLATION && code != EXCEPTION_ILLEGAL_INSTRUCTION)
        return EXCEPTION_CONTINUE_SEARCH;

    PVOID addr = info->ExceptionRecord->ExceptionAddress;
    HMODULE mod = NULL;
    GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS |
                       GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       (LPCSTR)addr, &mod);
    char modPath[MAX_PATH] = { 0 };
    if (mod) GetModuleFileNameA(mod, modPath, MAX_PATH);
    // ExceptionInformation[0]=0 读 / 1 写 / 8 执行；[1] 才是被访问的地址
    Log("!! 异常 0x%08X @ %p 模块=%s RVA=0x%X 类型=%lu 访问地址=0x%08X\n",
        code, addr, mod ? modPath : "(unknown)",
        mod ? (unsigned)((BYTE*)addr - (BYTE*)mod) : 0,
        info->ExceptionRecord->ExceptionInformation[0],
        (unsigned)info->ExceptionRecord->ExceptionInformation[1]);
    return EXCEPTION_CONTINUE_SEARCH;   // 不拦截，保持原行为
}

// ---------------------------------------------------------------------------
// DLL 入口
// ---------------------------------------------------------------------------
BOOL APIENTRY DllMain(HMODULE hModule, DWORD reason, LPVOID /*lpReserved*/)
{
    if (reason != DLL_PROCESS_ATTACH) return TRUE;

    DisableThreadLibraryCalls(hModule);

    // 定位 dll 自身目录（ini / log 都放这里）
    wchar_t dllPath[MAX_PATH] = { 0 };
    GetModuleFileNameW(hModule, dllPath, MAX_PATH);
    wcsncpy_s(g_dllDir, MAX_PATH, dllPath, _TRUNCATE);
    wchar_t* slash = wcsrchr(g_dllDir, L'\\');
    if (slash) slash[1] = L'\0'; else g_dllDir[0] = L'\0';

    wchar_t iniPath[MAX_PATH] = { 0 };
    swprintf_s(iniPath, MAX_PATH, L"%sPG3Fix.ini", g_dllDir);
    LoadConfig(iniPath);

    if (!g_cfg.enabled) return TRUE;   // ini 主开关关闭：静默退出

    wchar_t logPath[MAX_PATH] = { 0 };
    swprintf_s(logPath, MAX_PATH, L"%s%s", g_dllDir, g_cfg.logFile);
    g_log = _wfopen(logPath, L"w");

    Log("========================================\n");
    LogW(L"PG3Fix 已加载，dll 目录：%s\n", g_dllDir);
    LogW(L"配置文件：%s\n", iniPath);
    Log("Enabled=%d NoCD=%d Debug=%d\n",
        g_cfg.enabled, g_cfg.noCD, g_cfg.debug);
    Log("Render: ForceBPP=%d(%d) WindowMode=%d SkipClipCursor=%d NonAAFont=%d FixColorKey32=%d FixNiceBlit=%d FixTestCoop=%d\n",
        g_cfg.forceBPP, g_cfg.forcedBPP, g_cfg.windowMode,
        g_cfg.skipClipCursor, g_cfg.nonAntialiasedFont,
        g_cfg.fixColorKey32, g_cfg.fixNiceBlit, g_cfg.fixTestCoop);
    LogW(L"Font: name=%s scale=%.2f color=%08X shadow=%08X shadowOn=%d\n",
         g_cfg.fontName, g_cfg.fontSizeScale, g_cfg.textColor,
         g_cfg.shadowColor, g_cfg.shadowEnabled);
    Log("Font.Outline: enabled=%d color=%08X radius=%d style=%d label(r=%d,s=%d) edit(r=%d,s=%d)\n",
        g_cfg.outlineEnabled, g_cfg.outlineColor, g_cfg.outlineRadius, g_cfg.outlineStyle,
        g_cfg.label.outlineRadius, g_cfg.label.outlineStyle,
        g_cfg.edit.outlineRadius, g_cfg.edit.outlineStyle);
    Log("Font.Label : text=%08X shadow=%08X on=%d\n",
        g_cfg.label.textColor, g_cfg.label.shadowColor, g_cfg.label.shadowEnabled);
    Log("Font.Edit  : text=%08X shadow=%08X on=%d\n",
        g_cfg.edit.textColor, g_cfg.edit.shadowColor, g_cfg.edit.shadowEnabled);
    Log("Font.Emboss: text=%08X shadow=%08X on=%d mainBright=%.2f shadowBright=%.2f\n",
        g_cfg.emboss.textColor, g_cfg.emboss.shadowColor, g_cfg.emboss.shadowEnabled,
        g_cfg.embossMainBright, g_cfg.embossShadowBright);
    AddVectoredExceptionHandler(1, VectoredHandler);

    HMODULE hMain = GetModuleHandle(NULL);   // 主 exe 基址
    if (!hMain) {
        Log("!! 取不到主模块句柄\n");
        return TRUE;
    }
    wchar_t exePath[MAX_PATH] = { 0 };
    GetModuleFileNameW(NULL, exePath, MAX_PATH);
    LogW(L"主程序：%s @ %p\n", exePath, (void*)hMain);

    if (g_cfg.noCD) {
        ScanAndPatchNoCD((BYTE*)hMain);
    } else {
        Log("NoCD=0，跳过\n");
    }

    if (g_cfg.forceBPP || g_cfg.windowMode > 0 || g_cfg.skipClipCursor ||
        g_cfg.nonAntialiasedFont || FontOverridesActive() || g_cfg.fixColorKey32 ||
        g_cfg.fixTestCoop || g_cfg.fixNiceBlit) {
        HANDLE hThread = CreateThread(NULL, 0, RenderInitThread, NULL, 0, NULL);
        if (hThread) CloseHandle(hThread);
        else Log("!! 渲染 hook 线程创建失败 err=%lu\n", GetLastError());
    }

    return TRUE;   // 始终加载成功：patch 失败也不影响游戏启动
}
