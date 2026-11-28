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

---

## 10. 32bpp 下文字/菜单底部发紫：根因与修复（2026-11-28）

### 10.1 现象

`ForceBPP=1` 后游戏能进主菜单，但主菜单中央 10 个菜单项整块都是洋红色，
战斗界面的中文文字底部也残留紫色。修复前截图：
`Documents/pg3_before_fontfix.bmp` / `Documents/crop_center.bmp`。

### 10.2 真正根因：`1 << 32` 在 x86 上溢出成 0

IDA 反编译 `PG3Draw.dll` 确认文字绘制链路：

1. `DrawDllMainClass!sub_10005150`（`0x10005150`）构造 `LOGFONTA`，
   `lfQuality = 0`（DEFAULT_QUALITY），然后调 `CreateFontIndirectA`。
2. `GdiClass::BeginPreDraw`（`0x10004E30`）用 `*(this+22)` 填整个文字表面。
3. `LabelClass::SetText`（`0x10005A20`）把同一个 COLORREF 设为 `SetBkColor`，
   `SetBkMode(OPAQUE)` 后 `TextOutA`。
4. `sub_10002A60` → `sub_10002960` 计算透明键：把 COLORREF 写到表面 (0,0)，
   `GetSurfaceDesc` 读回原始像素，再：

```asm
mov ebx, 1
shl ebx, cl          ; cl = ddpfPixelFormat.dwRGBBitCount
dec ebx              ; 期望得到 (1<<bpp)-1 掩码
and ebx, [lpSurface] ; 得到精确 color key
```

**致命点**：x86 `shl` 的移位计数只取 `CL` 低 5 位。bpp=16 时 `1<<16` 正常；
bpp=32 时等价于 `1<<0`，`ebx=1`，`dec ebx=0`，掩码变成 **0**，
于是 `SetColorKey(DDCKEY_SRCBLT, 0)` 永远匹配不上洋红背景，
Blt 后洋红整块漏出，看起来就是"文字底部有紫色"。

### 10.3 主修复：ColorKey32 hook

在 `PG3Draw.dll` 内 hook `sub_10002960+0xE`（RVA `0x2A0E`）：

- 原字节校验：`D3 E3 8B 4C 24`（`shl ebx,cl` + `mov ecx,[esp+38h]` 前 3 字节）。
- detour 中 `cl >= 32` 时 `xor ebx, ebx`（`dec` 后得到 `0xFFFFFFFF` 全掩码），
  否则照常 `shl ebx, cl`；随后补回被覆盖的 `mov ecx,[esp+38h]` 并跳回 `+0x14`。

ini 开关：`[Render] FixColorKey32=1`，高级项 `ColorKeyShiftRVA=0x2A0E`。
日志可见 `✓ ColorKey32 hook 已装：RVA=0x2A0E (shl ebx,cl -> bpp>=32 全掩码)`。

### 10.4 辅助修复：非抗锯齿字体

ClearType 仍可能把字形边缘与洋红做亚像素混合，留下细紫边。
`NonAntialiasedFont=1` 通过 IAT hook `CreateFontIndirectA` 把
`lfQuality` 强制为 `NONANTIALIASED_QUALITY(3)`。
A/B 实测：单独开它**不能**消除整块洋红菜单（那是 10.3 的 bug），
但能消除字形边缘的细紫边，所以默认保留。

### 10.5 验证

修复后截图 `Documents/pg3_after_colorkeyfix_menu.bmp`：中央菜单项的洋红背景
全部消失，文字直接叠在桌面背景上且可读。插件日志同时显示两个 hook 安装成功。

---

## 11. 字体修改面板与阴影（2026-11-28）

### 11.1 对象布局与绘制路径

IDA 反编译 `PG3Draw.dll!LabelClass::SetText`（`0x10005A20`）确认：

| 对象偏移 | 含义 | 来源 |
|---|---|---|
| `+0x80` | `HFONT` | `sub_10005150` 创建 |
| `+0x84` | 文字字符串指针 | `SetText` 参数 |
| `+0x88` | 正文 `COLORREF` | `MakeLabel` 的 a11 |
| `+0x90` | 阴影 `COLORREF` | `MakeLabel` 的 a13 |
| `+0x94` | 阴影开关 `BYTE` | `MakeLabel` 的 a14 |

阴影由 `sub_10004F20` 画 4 个方向：`(x-1,y) / (x,y-1) / (x+1,y) / (x,y+1)`，
颜色取 `+0x90`。老 BUG 的根因是 ClearType 把阴影色和洋红透明键混成粉色；
关掉 ClearType 或直接用 ini 覆盖阴影色都能规避。

### 11.2 实现

1. **字体名 / 字号 / 样式**：IAT hook `CreateFontIndirectA`，在
   `HookedCreateFontIndirectA` 里改写 `LOGFONTA`：
   - `FontName` → `lfFaceName`（ACP 转换）
   - `FontSizeScale` → 同步缩放 `lfHeight` / `lfWidth`
   - `FontBold/Italic/Underline/StrikeOut` → 对应字段
   - `NonAntialiasedFont` → `lfQuality = NONANTIALIASED_QUALITY`
2. **正文色 / 阴影色 / 阴影开关**：inline hook `LabelClass::SetText` 入口
   （RVA `0x5A20`，原字节校验 `83 EC 10 53 8B D9`），
   在 `OnLabelSetText` 里按配置改写 `+0x88` / `+0x90` / `+0x94`。
   默认 `ShadowColor=000000`，永久消除粉色阴影；
   `ShadowEnabled=0` 可彻底关闭描边。

### 11.3 ini 面板 `[Font]`

| 键 | 默认 | 说明 |
|---|---|---|
| `FontName` | 空 | 空 = 游戏默认（Times New Roman）；中文可用 `Microsoft YaHei` / `SimHei` / `SimSun` |
| `FontSizeScale` | `1.0` | 字号缩放；实测 1.15 正常，过大可能溢出按钮 |
| `FontBold/Italic/Underline/StrikeOut` | `-1` | -1=保持，0=关，1=开 |
| `TextColor` | 空 | `RRGGBB`，空 = 保持游戏原色 |
| `ShadowColor` | `000000` | `RRGGBB`，默认黑色，根治粉色阴影 |
| `ShadowEnabled` | `1` | 0 = 关闭 4 方向阴影 |
| `LabelSetTextRVA` | `0x5A20` | 高级项，DLL 版本变化时才改 |

### 11.4 验证

临时用 `FontName=Microsoft YaHei` + `FontSizeScale=1.15` 启动游戏，
截图 `Documents/pg3_font_yahei115.bmp`：字体明显切换为雅黑且放大，
阴影为深色、无粉色，界面无溢出。测试后 ini 已恢复默认（字体名空、缩放 1.0）。

**限制**：阴影几何仍是游戏写死的四方向 ±1 像素，目前只能改颜色和开关；
要改偏移需要进一步 hook `sub_10004F20`。

---

## 12. 三条文字路径独立配置（2026-11-28）

### 12.1 为什么必须拆分

第 11 节的统一 `TextColor=RRGGBB` 实测只让**部分**文字变色：战役选择界面里
右侧标签变白了，但战役描述正文、将领名字没变。根因是游戏有**三套文字绘制类**，
字段布局与绘制方式完全不同，单一 SetTextColor 覆盖无法一视同仁。

### 12.2 三条路径（IDA 0x1000BF80 / PG3Draw.dll 确认）

| 路径 | 函数 | 方式 | 正文/阴影字段 | 界面位置 |
|---|---|---|---|---|
| `LabelClass` | `0x5A20 SetText` | GDI | `+0x88` / `+0x90` / 开关 `+0x94` | 右栏标签、按钮名（难度/真实度） |
| `EditClass` | `0x2FB0 Predraw` | GDI | `+0x84` / `+0x94` / 开关 `+0x98` | 战役描述正文、输入框（"古德里安"按钮） |
| `EmbossLabelClass` | `0x3DF0 SetText` | DirectDraw 像素染色 | 无 COLORREF，靠 a2 浮点亮度 | "战役"大标题、将领姓名 |

- Label / Edit 最终都调 GDI `SetTextColor`，但字段偏移不同。
- Emboss **完全不走 GDI**：`sub_10003C40` 先用 `SetTextColor(0xFF00FF)` 画洋红 mask，
  再由 `sub_10002480(surface, a2_float, color_key)` 做逐像素亮度混合生成浮雕。
  三个 a2 是硬编码 `push` 立即数：`0x4000`=0.5(主字)、`0x4010`=0.5、`0x4020`=0.25(阴影)。

### 12.3 实现

1. `[Font.Label]`：inline hook `0x5A20`（复用第 11 节 hook），`OnLabelSetText` 改写
   `+0x88/+0x90/+0x94`，用 label 路径配置。
2. `[Font.Edit]`：新增 inline hook `0x2FB0`，入口字节 `83 EC 14 53 55 56`，
   detour 补回 6 字节后 `OnEditPredraw` 改写 `+0x84/+0x94/+0x98`。
3. `[Font.Emboss]`：patch `sub_10002480` 的 3 个 a2 立即数（校验首字节 `0x68`），
   提供 `MainBrightness` / `ShadowBrightness`（0~1，0.5=原样）调明暗。
   ★ Emboss 是像素染色，**不能用 RRGGBB 直接染色**，只能调亮度。
4. `SetTextColor` IAT hook 改为**按返回地址分派**：
   - 来自 `sub_10003C40`（Emboss mask）→ 放行，否则洋红透明键会坏；
   - 来自 `sub_10004F20`（阴影）→ 放行，颜色已由对象字段 hook 决定；
   - 来自 Label/Edit 函数体 → 用各自路径配置，避免全局覆盖。
5. 全局 `[Font]` 段作为三段未设置项的默认值（向后兼容）。

### 12.4 ini 面板

```ini
[Font]           ; 全局默认
TextColor=       ; 留空=保持原色；三段未设置时继承这里
ShadowColor=000000
ShadowEnabled=1

[Font.Label]     ; 右栏标签
TextColor=FFFFFF
ShadowColor=
ShadowEnabled=-1 ; -1=继承全局

[Font.Edit]      ; 战役描述正文/输入框
TextColor=00FF00
ShadowColor=
ShadowEnabled=-1

[Font.Emboss]    ; 浮雕标题/将领名（只能调亮度）
MainBrightness=0.6    ; 留空=原样0.5
ShadowBrightness=0.4
```

### 12.5 验证

`[Font.Label] TextColor=FFFFFF` + `[Font.Edit] TextColor=00FF00` 实测
（截图 `Documents/pg3_paths_enter_view.bmp`）：战役选择界面里
右侧标签为白色、"古德里安"按钮（Edit 路径）为绿色、
"战役"标题和将领名字（Emboss 路径）保持原色——三条路径完全分离，证明修法正确。
测试后 ini 已恢复为三段留空（继承全局）。高级 RVA 项见 ini 末尾。

---

## 13. 崩溃转储分析与兜底修复（2026-11-28）

### 13.1 minidump 直接解析（无 WinDbg）

本机没装 WinDbg，写了 `Tools/build/analyze_dump.py` 直接读 minidump：
ExceptionStream(6) → 异常码/地址/参数/线程上下文；ThreadList(3) → 栈范围；
ModuleList(4) → 模块基址（注意 MINIDUMP_STRING 是 UTF-16LE，不是 UTF-8）；
MemoryList(5) → 读栈内容。崩溃线程的 CONTEXT(716 字节) 里 Eip 在 +0xB8、
Esp 在 +0xC4、Ebp 在 +0xB4（FloatSave 实际占 0x6C，比文档常见值少 4 字节）。

运行：`python Tools/build/analyze_dump.py <dump> [max_stack_scan]`

### 13.2 本次 dump（PG3-1.exe.28864.dmp）

- 异常：`0xC0000005`，读访问 `0x8`，EIP=`PG3Rendr.dll+0x32F2B`
- 寄存器：`eax=esi=0x80004001`(DDERR_UNSUPPORTED)、`ebx=0`、`edi/ebp`=表面对象
- 栈回溯：`PG3Rendr+0x3215C → +0x2AF71 → +0x2ACF6 → +0x2BE72 → +0x26855`

IDA 反编译 `sub_10032E20`（Terrain.cpp NiceBlit）还原出完整链条：

1. 调用方（`0x10032157` / `0x10032980` 等）把 **lpSrcRect 第 5 个栈参数传 NULL**；
2. `BltFast([edi].vtable+0x1C, ...)` 带 NULL 源矩形，现代 DirectDraw 返回
   `DDERR_UNSUPPORTED (0x80004001)`；
3. 错误分支 `0x10032F1C` 打完日志后掉进 `0x10032F2B`：
   `mov edx,[ebx+8]` / `mov esi,[ebx]`，而 `ebx` 正是那个 NULL 矩形 → 访问 0x8；
4. 之后才用 `Blt([edx+0x14])` 重试——但已经走不到。

**结论：NULL 源矩形是游戏自身的 BUG，不是我们的 hook 引入的**（ForceBPP
让游戏能跑足够远才暴露出来）。

### 13.3 修复（[Crash] 配置段）

1. **NiceBlit 入口 hook**（`RVA=0x32E20`，7 字节 `83 EC 14 8B 4C 24 2C`）：
   detour 检查第 5 个栈参数 `[esp+0x14]`，为 NULL 时调
   `IDirectDrawSurface4::GetSurfaceDesc(vtbl[22])` 取源表面尺寸，合成
   `{0,0,w,h}` 写回参数——语义上 NULL 本来就等于整张表面，让 BltFast 正常成功。
2. **崩溃点兜底 hook**（`RVA=0x32F2B`，5 字节 `8B 53 08 8B 33`）：
   万一仍有路径带 NULL 走到错误分支，把 ebx 换成合法矩形再执行原指令。
3. **TestCooperativeLevel 兜底**（`PG3Draw+0x6C34`，5 字节 `8B 08 FF 51 68`）：
   历史 8/9 份 dump 崩在这里（`mov ecx,[eax]` 解引用空 lpDD）。
   ForceBPP 已消除触发条件，再加一层：lpDD==NULL 时 `add esp,4` 弹掉
   push 的 this，返回 `DDERR_SURFACELOST(0x887601C2)`，不再解引用。
   ★ 注意栈平衡：hook 点 [esp]=lpDD（前面 push eax 的结果）、[esp+4]=返回地址。

### 13.4 历史 dump 归类

| 时间 | dump | 崩溃点 |
|---|---|---|
| 09:01~10:25 | 8 份 | `PG3Draw+0x6C34`（空 lpDD，ForceBPP 前遗留） |
| 11:33 | 1 份 | `PG3Rendr+0x32F2B`（本次 NiceBlit NULL 矩形） |

### 13.5 顺手修的日志 BUG

VEH 原先打印 `ExceptionInformation[0]`（0=读/1=写/8=执行）当作"访问地址"，
实际地址在 `[1]`。现已改为分别打印"类型"和"访问地址"。

### 13.6 验证

`[Crash] FixNiceBlit=1` / `FixTestCoop=1`，日志确认三个 hook 全部装上。
实机走完主菜单 → 单人战斗 → 选战役 → 战斗介绍 → 游戏内地图，
地形/单位正常渲染，无异常日志、无新 dump、进程稳定 3 分钟以上。

## 14. 战场花屏（白块 / 黑底 / 白鼠标）根因与 Fix（2026-11-28 下午）

用户反馈：战役介绍界面正常，点右下角「退出」**进入真正的 3D 战场**后：
左上出现白色矩形、地图背景发黑、底部 UI 消失、鼠标指针变成白方块。

### 14.1 定位方法

用 `Tools/build/screenshot.py` + ffmpeg 裁剪 800x600 客户区，逐项 A/B 配置：
每次只改 `PG3Fix.ini` 一个开关，重载存档 → 进战场 → 取像素 `(10,10)` 判断
（纯白 `(255,255,255)` = 花屏，地形色 = 正常）。

### 14.2 结论（两项独立致因）

| 开关 | 战场表现 | 结论 |
|---|---|---|
| `ForceBPP=1`（强制 32bpp） | 必现左上白块 + 底部 UI 消失 | **关闭**（默认 0） |
| `WindowMode=1/2`（窗口化） | 必现同样花屏 | **关闭**（默认 0，独占全屏） |
| `NiceBlitEntryFix=1`（入口把 NULL 源矩形换成整张表面） | 现代 DDraw 的 `BltFast` 因此丢掉透明键，黑/白底直接盖在地图上 | **关闭**（默认 0） |
| `NiceBlitCrashFix=1`（只在错误分支换矩形） | 正常渲染时完全不介入 | **保留**（默认 1） |
| `FixColorKey32 / FixTestCoop / 字体 hook / ClipCursor` | 单独开关均不影响战场地形 | 保留 |

额外修复：`RenderInitThread` 原先在「字体/色深/色键全部关闭」时**跳过
PG3Draw hook 安装**，导致只有 `FixTestCoop` 或 `FixNiceBlit` 打开时兜底
根本不生效。已把这两个开关加入 `drawDone` 判断，并把它们加入 DllMain
是否创建 hook 线程的条件。

### 14.3 exe 选择（重要）

- `PG3-1.1-crack.exe`：`ForceBPP=0 + WindowMode=0` 下战场**完全正常**
  （16bpp 独占全屏，无需 32bpp 兜底），且自带免 CD。
- `PG3-1.exe`：Win11 下 16bpp 初始化会失败（黑屏或 `PG3Draw+0x6C34`
  空 lpDD 崩溃），必须 `ForceBPP=1` 才能进游戏；而 32bpp 正是花屏致因。
  即该 exe 在本机无法兼得「能进游戏」与「战场渲染正常」。
  **推荐实际游玩使用 crack exe + 本插件。**

### 14.4 当前出厂配置

`[Render] ForceBPP=0 / WindowMode=0`，`[Crash] NiceBlitEntryFix=0 /
NiceBlitCrashFix=1`。窗口化功能仍保留为实验选项，但默认关闭并在 ini
中明确标注战场花屏限制。

---

## 15. 字体描边（2026-11-28 晚）

### 15.1 需求与思路

游戏画面按 800x600 拉伸，原版阴影只有 4 个 ±1 像素方向，放大后几乎糊掉。
新增 `[Font] Outline*`，把「阴影」升级为半径可调的环形描边：
- `OutlineRadius=1` → 8 个方向（含斜角），比原版 4 方向更连续；
- `OutlineRadius=2..4` → Chebyshev 环，半径越大越粗；
- `OutlineStyle=0` 可退回四方向（半径仍可调）。
默认 `OutlineEnabled=1 / OutlineColor=(继承 ShadowColor=000000) /
OutlineRadius=1 / OutlineStyle=1`。

### 15.2 两条 GDI 路径（IDA 实测）

1. **Label / Edit / 版本号**：`sub_10004F20`（RVA `0x4F20`）
   ```
   SetTextColor(hdc, [self+0x7C 阴影色]); SetBkMode(hdc, TRANSPARENT);
   TextOutA(x-1,y) / (x,y-1) / (x+1,y) / (x,y+1)
   ```
   入口字节 `8B 44 24 14 53`，整段替换为 naked detour：保存 callee-save
   寄存器 → 读原 6 个栈参数 → 调 `OnShadowDrawOutline` → `retn 14h`。
   描边只画轮廓，正文仍由调用方随后画一次。按返回地址分派
   `[Font.Label]` / `[Font.Edit]` 的独立覆盖。

2. **浮雕大字（"战役"标题、将领姓名）**：`sub_10003C40`（RVA `0x3C40`）
   - 原函数把文字画成洋红 mask，再由 `sub_10002480` 按亮度染色；
   - 入口字节 `51 56 57 8B 7C`，整段替换为等价实现，并在
     `x==1 && y==1` 那一层（最近的浮雕阴影层）额外画一圈 mask；
   - ★ 第三个参数是**按值传栈的 3-dword 结构体**（text / obj / font），
     不是结构体指针；一开始按指针解引用导致画面全黑，已修正。
   - 描边颜色由该层 `ShadowBrightness` 决定，`OutlineColor` 不适用。

### 15.3 ini 面板

```ini
[Font]
OutlineEnabled=1        ; 0 = 完全保持原样
OutlineColor=           ; 留空 = 继承 ShadowColor(000000)
OutlineRadius=1         ; 0..4，实测 3 会糊成黑块，建议 1~2
OutlineStyle=1          ; 0=四方向 1=八方向

[Font.Label] / [Font.Edit] / [Font.Emboss]
OutlineColor=           ; 留空继承（Emboss 忽略此值）
OutlineRadius=-1        ; -1 继承
OutlineStyle=-1
```

### 15.4 验证

- `Documents/outline_debug_menu.bmp`：日志确认 hook 被调用
  （`retRVA=0x5B9A`，color=`00000000`）；
- `Documents/emboss_outline_campaign3.bmp`：极端参数
  `OutlineColor=FF0000 / Radius=3`，标题出现粗黑块，证明浮雕路径已覆盖；
- 恢复默认后 `Documents/outline_final_campaign.bmp`：画面正常，
  左上标题区域与关闭描边基线有 986 像素差异（描边生效），无花屏/崩溃；
- `verify.py` 通过（免 CD 特征码、32-bit PE、无 AIGC 指纹注入）。

**已知限制**：主菜单中央那几行大字不是上述两条路径绘制的，描边 hook
覆盖不到；游戏其他界面的标签、版本号与浮雕标题已覆盖。

---

## 16. 免 CD、资源落地与 crack.exe 选择（2026-11-28 晚）

完整文档见 [`CD_ASSETS_AND_NOCD.md`](CD_ASSETS_AND_NOCD.md)，逐文件校验清单见
[`CD_ASSETS_SHA256.txt`](CD_ASSETS_SHA256.txt)。要点：

1. **推荐使用 `PG3-1.1-crack.exe`**，MD5 `60c00d2b4ba6e009e83d0799f69ec50a`，
   SHA256 `2d44d6b1a210e2fb11c53d57c6c1db28a57ee0b125368a2255b8a56abdb45331`，
   475,136 字节。它与 `PG3-1.exe` 的唯一逻辑差异是 `0xBCDD` 的 `75`→`EB`；
   两者都是 unSafedisc 脱壳产物，不是带壳原版。
2. **"原始 1.1 打免 CD 仍崩"不是 exe 的锅**：9 份 dump 的崩溃点都在
   `PG3Draw+0x6C34`（空 lpDD 调 `TestCooperativeLevel`），连当时的 crack 文件
   也崩过同一地址。真正稳定靠的是 crack 的静态免 CD（消除 CD 错误分支）
   **加上** PG3Fix 的 `ForceBPP` + `[Crash]` 兜底（消除渲染空指针）。
3. **K 盘资产已复制到游戏根目录**（`DATA/` 32 个、`Video/` 8 个、`Music/` 5 个，
   共 225.98 MB，MD5 校验一致），实测拔掉虚拟光驱后动画/音乐正常，**无需 hook**。
   原理：无光驱时 `unk_472924`/`unk_472A28` 保持相对路径 `Video\`/`Music\`，
   消费端自动拼上安装目录（exe 所在目录）；只有找到光驱才会改成 `K:\...` 绝对路径。
4. 备选方案（若将来出现读不到的读取点）：直接改写 `0x472924`/`0x472A28`
   为绝对路径，不必 hook `GetDriveTypeA` 或 `CreateFileA`。
