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

    return TRUE;   // 始终加载成功：patch 失败也不影响游戏启动
}
