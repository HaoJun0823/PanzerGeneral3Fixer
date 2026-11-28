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
#include <wchar.h>
#include <string.h>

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
    BOOL  forceBPP          = TRUE;  // 全屏请求色强制为 32（Win11 不支持 16 位 SetDisplayMode）
    int   forcedBPP         = 32;
    int   fullscreenW       = 0;     // 独占全屏目标宽度；0 = 不改（保持游戏原始 800）
    int   fullscreenH       = 0;     // 独占全屏目标高度；0 = 不改
    // 窗口模式：0=独占全屏  1=无边框窗口  2=标准窗口（带边框/标题栏，居中）
    int   windowMode        = 2;
    BOOL  borderlessWindowed = FALSE; // 由 windowMode==1 派生，保留给内部逻辑
    int   windowW           = 0;     // 窗口宽度；0 = 当前屏幕宽度
    int   windowH           = 0;     // 窗口高度；0 = 当前屏幕高度
    int   windowX           = 0;     // 窗口左上角 X（默认 0，改大画面会黑）
    int   windowY           = 0;     // 窗口左上角 Y
    BOOL  overrideRenderSize = FALSE;// 是否把 cfg 渲染尺寸改成窗口尺寸（实测画面仍按 800x600，默认关）
    BOOL  skipClipCursor    = TRUE;  // 忽略 exe 的 ClipCursor(0,0,800,600) 鼠标锁定
    BOOL  logRendrErrors    = TRUE;  // 把 PG3Rendr 的 OutputDebugString 错误写进日志
    DWORD rendrForceBppRVA  = 0xED560; // PG3Rendr!sub_100ED560（全屏模式检查/设置）
    DWORD rendrCreateRVA    = 0xF4F60; // PG3Rendr!sub_100F4F60（渲染器创建，a2+20 = 模式）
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

    g_cfg.forceBPP           = GetPrivateProfileIntW(L"Render", L"ForceBPP",           1, iniPath) != 0;
    g_cfg.forcedBPP          = GetPrivateProfileIntW(L"Render", L"ForcedBPP",          32, iniPath);
    g_cfg.fullscreenW        = GetPrivateProfileIntW(L"Render", L"FullscreenWidth",     0, iniPath);
    g_cfg.fullscreenH        = GetPrivateProfileIntW(L"Render", L"FullscreenHeight",    0, iniPath);
    g_cfg.windowMode         = GetPrivateProfileIntW(L"Render", L"WindowMode", 2, iniPath);
    if (g_cfg.windowMode < 0 || g_cfg.windowMode > 2) g_cfg.windowMode = 2;
    g_cfg.borderlessWindowed = (g_cfg.windowMode == 1);
    g_cfg.windowW            = GetPrivateProfileIntW(L"Render", L"WindowWidth",  0, iniPath);
    g_cfg.windowH            = GetPrivateProfileIntW(L"Render", L"WindowHeight", 0, iniPath);
    g_cfg.windowX            = GetPrivateProfileIntW(L"Render", L"WindowX",  0, iniPath);
    g_cfg.windowY            = GetPrivateProfileIntW(L"Render", L"WindowY",  0, iniPath);
    g_cfg.overrideRenderSize = GetPrivateProfileIntW(L"Render", L"OverrideRenderSize", 1, iniPath) != 0;
    g_cfg.skipClipCursor     = GetPrivateProfileIntW(L"Render", L"SkipClipCursor",     1, iniPath) != 0;
    g_cfg.logRendrErrors     = GetPrivateProfileIntW(L"Render", L"LogRendrErrors",     1, iniPath) != 0;
    g_cfg.rendrForceBppRVA   = ReadHexDword(L"Render", L"ForceBppRVA", 0xED560, iniPath);
    g_cfg.rendrCreateRVA     = ReadHexDword(L"Render", L"CreateRVA",   0xF4F60, iniPath);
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
            // ★ 老渲染器的 DirectDraw clipper 绑定创建时的窗口位置，
            //   窗口一旦不在 (0,0) 画面就黑。所以默认左上角；
            //   WindowX/WindowY 仅供实验（改了多半会黑屏）。
            int x = g_cfg.windowX;
            int y = g_cfg.windowY;
            SetWindowPos(hwnd, HWND_TOPMOST, x, y, winW, winH,
                         SWP_FRAMECHANGED | SWP_SHOWWINDOW);
            Log("  窗口已居中：%dx%d @(%d,%d) mode=%d\n",
                winW, winH, x, y, g_cfg.windowMode);
            // 注：不 subclass 窗口过程——该游戏的 WndProc 指针特殊
            //   (0xFFFF0F73)，替换后画面变黑。用 Alt+拖拽移动窗口即可。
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

// ASI 加载时 PG3Rendr.dll 可能还没就绪，开一个线程轮询安装
static DWORD WINAPI RenderInitThread(LPVOID /*param*/)
{
    for (int i = 0; i < 600; i++) {              // 最多等 30 秒
        if (GetModuleHandleW(L"PG3Rendr.dll")) {
            InstallRenderHooks();
            return 0;
        }
        Sleep(50);
    }
    Log("!! 等待 PG3Rendr.dll 超时\n");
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
    Log("!! 异常 0x%08X @ %p 模块=%s RVA=0x%X 访问=%lu\n",
        code, addr, mod ? modPath : "(unknown)",
        mod ? (unsigned)((BYTE*)addr - (BYTE*)mod) : 0,
        info->ExceptionRecord->ExceptionInformation[0]);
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
    Log("Render: ForceBPP=%d(%d) WindowMode=%d SkipClipCursor=%d\n",
        g_cfg.forceBPP, g_cfg.forcedBPP,
        g_cfg.windowMode, g_cfg.skipClipCursor);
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

    if (g_cfg.forceBPP || g_cfg.windowMode > 0 || g_cfg.skipClipCursor) {
        HANDLE hThread = CreateThread(NULL, 0, RenderInitThread, NULL, 0, NULL);
        if (hThread) CloseHandle(hThread);
        else Log("!! 渲染 hook 线程创建失败 err=%lu\n", GetLastError());
    }

    return TRUE;   // 始终加载成功：patch 失败也不影响游戏启动
}
