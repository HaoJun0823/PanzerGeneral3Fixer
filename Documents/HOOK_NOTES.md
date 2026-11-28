# PG3Fix 技术交接文档

> 目标程序：《装甲元帅 III：苏德战争》(Panzer General III: Scorched Earth)
> 项目根：`G:/Projects/PanzerGeneral3Fixer`
> 首版功能：免 CD（NoCD）— ini 控制的 ASI 插件

---

## 1. 背景与结论（来自 PG3-1.1-调查记录.md）

- 1.1 版主程序 `PG3-1.exe`（475,192 B，2001-05-14）是 **unSafedisc 脱壳**版本，
  不是带壳原版；crack 版 `PG3-1.1-crack.exe` 是在它基础上改了 1 字节。
- CD 检测函数 `sub_408010`（文件偏移 0x8010）枚举 C:~Z:，对每个盘符调
  `GetDriveTypeA`，找返回值 5（DRIVE_CDROM）。
- 调用点在 VA `0x4BCD6` / 文件偏移 `0xBCD6`：

  ```
  E8 35 C3 FF FF   call 0x408010     ; CD 检测，结果在 al
  84 C0            test al, al
  75 19            jnz 0x4BCF8       ; 成功 → 跳过失败分支
  6A 01            push 1            ; 失败 → 错误处理，Win11 下黑屏崩溃
  ```

- crack 的唯一逻辑改动：`0xBCDD` 处 `75` → `EB`（jnz → jmp，无条件跳过失败分支）。

---

## 2. 本插件的实现方式

不修改磁盘 exe，而是在**运行时**做同样一件事：

1. `DllMain(DLL_PROCESS_ATTACH)` 中读同目录 `PG3Fix.ini`。
2. `GetModuleHandle(NULL)` 拿主 exe 映像基址。
3. 遍历 PE 段，只在 `IMAGE_SCN_MEM_EXECUTE` 段（.text）里扫描特征码：

   ```
   E8 ?? ?? ?? ?? 84 C0 ?? ?? 6A 01 56 57 53
   索引 0  1  2  3  4  5  6  7  8  9 10 11 12 13
   ```

   - `??` 通配：call 的相对偏移、jnz 的 rel8、test 后的 jnz/jmp 字节都允许变化。
   - **PatchIndex = 7**：索引 7 是 `0x75`(jnz) 或 `0xEB`(jmp)。
     索引 8 是跳转偏移 `0x19`，**绝不能改**（早期版本曾误写为 8，已被 verify.py 抓出并修正）。
4. 命中后检查当前字节：
   - 是 `0xEB` → 已破解，跳过（crack 版 / 已 patch 的 test 版走这条）；
   - 是 `0x75` → `VirtualProtect(PAGE_EXECUTE_READWRITE)` → 写 `0xEB` →
     `FlushInstructionCache` → 恢复原保护 → 写日志。
5. 无论成功失败都返回 TRUE，绝不让插件拖垮游戏启动。

### 为什么用特征码而不是硬编码地址

四个 exe 的跳转点当前都在文件偏移 `0xBCD6`：

| exe | 0xBCDD 字节 | 说明 |
|---|---|---|
| `PG3-1.exe` | `75` | 未破解，需 patch |
| `PG3-1.1-crack.exe` | `EB` | 已破解，跳过 |
| `PG3-1-test-patched.exe` | `EB` | 已 patch |
| `PG3-1-t1.exe` | `EB` | 已 patch |

但用户指出「破解版每个版本都有微小变化」，所以特征码扫描是必要的：
换版本只要改 ini 的 `Pattern` / `PatchIndex`，无需重编译。

---

## 3. 部署链路

```
游戏.exe (静态导入 WINMM.dll, 3 个函数)
    ↓ Windows 加载器按 DLL 搜索顺序命中
winmm.dll  ← Ultimate ASI Loader（dist/common/winmm.dll，5.4MB）
    ↓ 加载脚本目录里的 .asi
update/PG3Fix.asi  ← 本插件
    ↓ 读同目录 ini
update/PG3Fix.ini
    ↓ 输出日志
update/PG3Fix.log
```

**已核实**：`PG3-1.exe` 与 `PG3-1.1-crack.exe` 的导入表都含 `WINMM.dll`，
loader 代理链路成立；用户已核实 `update/` 目录的 asi 会被加载。

> 若某台机器上 asi 不加载：把 `PG3Fix.asi` + `PG3Fix.ini` 移到游戏根目录的
> `scripts/` 下（Ultimate ASI Loader 的标准路径），行为一致。

---

## 4. 构建与验证

```bash
python Tools/build/build_dll.py                  # 编译 → PG3Fix_DLL/build/PG3Fix.asi
python Tools/build/build_dll.py --clean --deploy # 编译并部署到游戏 update 目录
python Tools/build/build_dll.py --game-dir X:/xxx # 指定其它部署目录
python Tools/build/verify.py                     # 验证位数 + 特征码逻辑 + AIGC 注入
```

- 工具链：VS2017 v141 (MSVC 14.16.27023) x86 + Win10 SDK 10.0.26100.0，
  `cl /LD /EHsc /Y- /utf-8 /O2`，不依赖 MinHook / NuGet。
- 产物：`PG3Fix.asi`，32 位 PE（machine=0x014c, magic=0x010b），约 140 KB。

---

## 5. ini 控制面板

`[PG3Fix]`：`Enabled` 主开关、`NoCD` 功能开关、`Debug` 日志、`LogFile` 日志名。
`[NoCD]`：`Pattern` 特征码、`PatchIndex` 目标字节下标、`PatchByte` 目标值、
`ExpectedByte` 期望原字节（0=不检查）。

---

## 6. 已修复的坑（v1 → v2）

1. **`PatchIndex` 曾误写为 8**（8 是跳转偏移 `0x19`，正确是 7 = jnz 字节）。
   `verify.py` 在部署前抓出并修正。
2. **ini 十六进制解析错误**：`GetPrivateProfileIntW` 把 `ExpectedByte=75` 读成
   十进制 75 = `0x4B`，把 `PatchByte=EB` 解析失败返回 0，导致日志显示
   `4B -> 00` 且"字节不是预期的 4B，跳过"——patch 从未执行。
   修复：新增 `ReadHexByte()` 用 `GetPrivateProfileStringW` + 十六进制解析。
3. **日志丢行**：字节模式 FILE 上混用 `vfwprintf` 导致 `LogW` 的两行（dll 目录、
   主程序路径）不落地。修复：`LogW` 先 `WideCharToMultiByte(CP_UTF8)` 再 `fwrite`。

> 教训：验证脚本只测了"特征码命中 + 磁盘字节"，没测 ini 解析链路。
> 实机日志才是最终判据。以后改配置读取逻辑要加对应的单元测试。

## 7. 后续待办（来自调查记录 + 本次实测）

- [ ] 实机运行 `PG3-1.exe` + 插件，确认不再黑屏、生成 `PG3Fix.log` 且日志显示 patch 成功。
- [ ] 深挖 `0x4BCF8` 之后错误处理分支的真实崩溃原因（可选，IDA 跟进）。
- [ ] 渲染问题：工作区有 `RenderErr.txt` —— "desired fullscreen display mode not supported"，
      以及多个 Frida 脚本（`frida_force32.py` / `frida_bypass.py` 等）在试 PG3Rendr.dll
      的显示模式检查。可作为下一个 DLL hook 功能候选。
- [ ] 若有新版本 exe，用 `verify.py` 的扫描逻辑先确认特征码命中，再决定是否改 ini。

---

## 8. 两个 exe 的全量对比与崩溃定位（2026-11-28）

### 8.1 工具

- `Tools/build/compare_exes.py <A> <B>`：PE 头 / 节表 / 导入表 / 逐字节 diff（带 RVA 映射）。
- `Tools/build/analyze_diff.py`：overlay、IAT 重定向、新增代码引用、保护标记。

### 8.2 基本事实

| | `PG3-1.exe` | `PG3-1.1-crack.exe` |
|---|---|---|
| 大小 | 475,192 | 475,136 |
| SHA256 | 181B216D…61FB | 2D44D6B1…5331 |
| PE timestamp | `0x3AFFBDA7`（2001-05-14） | `0x31313931`（ASCII `"1191"`，伪造） |
| 节表 | `.text/.rdata/.data/.rsrc` | 同上，仅 VirtualSize 微增 |
| 导入表 | 13 个 DLL，**完全一致** | 13 个 DLL，**完全一致** |
| 尾部 overlay | 56 字节 `NB10` PDB 调试信息 | 无（被 crack 工具剥掉） |

两者都是 1.1、都已脱壳；B 带 `unwrapped with unSafeDISC`（`0x2A0`）和
`BoG_`（`0xFD4`）署名。合计 633 字节 / 237 个连续差异块，绝大多数是
DOS stub、导入表 hint 清零等脱壳噪声。

### 8.3 真正改变逻辑的差异（共 3 类）

1. **`0xBCDD`：`75`(jnz) → `EB`(jmp)** —— 唯一的 CD 检测绕过，也是插件 patch 的点。
2. **`0x4F46 / 0x4FDB / 0x5096 / 0x5179`：`6A 64` → `6A 5A`（100 → 90）**。
   IDA 反编译确认都在 `sub_403D00`（`ScrArmyMgmtClass` 将领信息界面初始化）
   里，是 `MakeLabel(..., 字体名, 字号, 颜色, ...)` 的**字号参数**，属 UI 微调。
3. **`0x5E12E` 起 24 字节**：B 在 `.text` 尾部填充区写了一个 `strlen` 实现
   （`.text` VirtualSize 因此 +0x18），未发现任何 E8/IAT 引用，基本是死代码。

**结论：两个 exe 的功能差异只有那 1 字节 CD 跳转。**

### 8.4 崩溃其实不在 exe：WER + IDA 定位

Windows 应用程序日志（2026-11-28 09:07/09:08/10:11）一致显示：

```
出错应用程序：PG3-1.exe
出错模块：    PG3Draw.dll
异常代码：    0xC0000005
错误偏移：    0x00006C34
```

且 09:01 的 `PG3-1.1.exe`（当时 crack 的文件名）**也在同一地址崩溃**——
说明这不是 exe 差异造成的，而是渲染初始化失败后的空指针解引用。

IDA（PG3Draw.dll，ImageBase `0x10000000`）反汇编：

```asm
10006C30  mov eax, [ecx+10h]      ; eax = lpDD (DrawDllMainClass+0x10)
10006C33  push eax
10006C34  mov ecx, [eax]          ; ← 崩溃点：lpDD == NULL
10006C36  call dword ptr [ecx+68h] ; IDirectDraw4::TestCooperativeLevel
10006C39  retn
```

调用方在 exe 窗口过程 `sub_40A840` 的自定义消息 `0x408` 分支（`0x40B316`）。
配合 `RenderErr.txt` 的 `Render create failed: desired fullscreen display mode not supported`，
链路是：**全屏显示模式创建失败 → DirectDraw 对象为空 → 窗口收到 0x408 →
TestCooperativeLevel 解引用空指针 → 崩溃**。

### 8.5 下一步候选（尚未实现）

- 在插件里 hook `TestCooperativeLevel`，当 `lpDD == NULL` 时直接返回 0（DD_OK），
  让消息循环别崩；或
- 继续修 `PG3Rendr.dll` 的显示模式选择（工作区已有 `frida_force32.py` 等实验），
  让 DirectDraw 初始化真正成功——这是更根本的解法。

---

## 9. 渲染修复与窗口化：实测结论（2026-11-28）

### 9.1 崩溃根因与修复（已解决）

`RenderErr.txt` 的 `desired fullscreen display mode not supported` 已定位：
`PG3Rendr!sub_100ED560(w,h,bpp)` 的默认 bpp 算法会请求 **16 位色**，
而现代 Windows 的 DirectDraw `SetDisplayMode(800,600,16)` 返回 `E_NOTIMPL`
（用 `ddset.py` 实测：16 位全 E_NOTIMPL，32 位 S_OK）。

**修复**：inline hook `sub_100ED560` 入口，把栈参数 bpp 改成 32。
Frida 实验（`frida_force32.py`）+ 插件均验证：改完后渲染器输出
`Device open succeeded` / `Using HW: DrawPrimitive`，游戏正常进主菜单，不再崩溃。

### 9.2 窗口化路径（PG3Rendr!sub_100F4F60）

IDA 反汇编确认配置结构 `cfg` 布局：
- `cfg+00` = HWND
- `cfg+08` = flags（含 bpp 位：`&4 ? 8 : (&0x10 ? 32 : 16)`）
- `cfg+0C` / `cfg+10` = 渲染宽/高（传给 `sub_100F53F0`，mode==2 时用）
- `cfg+14` = 模式：0=窗口化 / 1=独占全屏 / 2=offscreen

hook 入口把 `cfg+14` 从 1 改成 0 → 走窗口化分支，该分支调
`GetClientRect(hwnd)` 取尺寸，**不调用 `SetDisplayMode`**，因此绕开 16 位问题。

### 9.3 反复踩坑与最终结论（重要）

以下几条都是**实测失败**的路径，别再走：

| 尝试 | 结果 | 原因 |
|---|---|---|
| 窗口设 2560x1440 / 2048x1152 | 崩溃 | 老渲染器建不了大 backbuffer/ZBuffer（>2048 报 `ZBuffer Surface Attachment failed`） |
| 独占全屏分辨率改 1920x1080 / 2560x1440 | 崩溃 | 同上 |
| 改 `cfg+0C/+10` 渲染尺寸 | 画面仍 800x600 | 游戏逻辑分辨率写死 800x600，画布大了内容不跟着变 |
| `GWL_STYLE` 改成 `WS_OVERLAPPEDWINDOW` | client 变 0×0 → `BackBuffer Surface Creation failed` | 游戏自定义 WndProc 会把带边框样式算成 0 客户区 |
| subclass 窗口过程做拖动 | 画面全黑 | 游戏 WndProc 指针特殊（`0xFFFF0F73`），替换后自绘失效 |
| 窗口居中 (880,420) | 画面全黑 | **DirectDraw clipper 绑定窗口创建位置**，窗口不在 (0,0) 就不画 |

### 9.4 最终可用配置

`WindowMode=1` + `WindowWidth=800` + `WindowHeight=600` + `WindowX=0` + `WindowY=0`
+ `ForceBPP=1`：无边框 800×600 窗口贴在屏幕左上角，画面完整铺满、不崩溃、
鼠标可自由移动（SkipClipCursor=1）。这是唯一同时满足"稳定 + 画面正常"的方案。

**遗留限制**：无法加真实标题栏、无法居中——均为 2001 年渲染器的硬性限制。
`WindowMode=2`（居中）和 `WindowX/Y` 非 0 仅作实验保留，实测会黑屏。
