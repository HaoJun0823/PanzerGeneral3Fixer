# 免 CD、资源落地与 crack.exe 选择说明

> 2026-11-28。本文记录三件事：推荐 exe 的哈希指纹、为什么放弃"原始 1.1 打免 CD"
> 而改用 `PG3-1.1-crack.exe`、以及如何脱离虚拟光驱加载光盘资产。
> 分析方法为 IDA Pro 静态反编译 + 二进制扫描 + minidump 解析；资产复制完成后
> 已由使用者实机验证通过（拔掉虚拟光驱后动画与音乐正常）。

---

## 1. 推荐使用的 exe 与哈希指纹

| 文件 | 大小 | MD5 | SHA256 |
|---|---:|---|---|
| **`PG3-1.1-crack.exe`（推荐）** | 475,136 | `60c00d2b4ba6e009e83d0799f69ec50a` | `2d44d6b1a210e2fb11c53d57c6c1db28a57ee0b125368a2255b8a56abdb45331` |
| `PG3-1.exe`（脱壳 1.1，不推荐单用） | 475,192 | `bec183fd65750e4dbc9bc001532e1808` | `181b216dbc0914663783591b44966441b72e5faf9ef35acba2c390f5396b61fb` |
| `winmm.dll`（Ultimate ASI Loader） | 5,418,336 | `c4aa7183a88decf99fa695eb8fcdda6c` | `d5a059aa467a7a7127c8f6169f79fa63ff0f55986ee9eb2fd9a281bebf2aa2e6` |
| `update/PG3Fix.asi`（本次交付） | 172,544 | `0065e3f839b735a8ba65ac501c0dd3a2` | `04faf1b8e18268f607aaba58d7e85c9a4c5524e717edff51b42cb0f5b2d4f1f3` |

校验方法（Git Bash / PowerShell 均可）：

```bash
certutil -hashfile PG3-1.1-crack.exe SHA256
certutil -hashfile PG3-1.1-crack.exe MD5
```

注意：真正的出厂原版 1.1 是带 SafeDisc 壳、约 313 KB 的文件，需要用
`1.1/Patch v1.1.exe` 里的 `PATCH.RTP` 打在 1.0 主程序上才能得到。
这里两个 475 KB 的 exe **都是 unSafedisc 脱壳产物**，不是原版。
crack 版在 `0x2A0` 有 `unwrapped with unSafedisc` 署名、`0xFD4` 有 `BoG_`。

---

## 2. 为什么"原始 1.1 打免 CD"不如 crack 版正常

一句话结论：**不是 crack.exe 的代码更高明，而是它把免 CD 做成了静态、无依赖的
1 字节改动；早期只给 `PG3-1.exe` 打免 CD 时，另一个与 CD 无关的 DirectDraw
崩溃仍在，所以看起来"crack 版才正常"。**

### 2.1 两个 exe 的真实差异（已证实）

`Tools/build/compare_exes.py` 全量对比结论：633 字节 / 237 个连续差异块，
绝大多数是 DOS stub、IAT hint 大小写等脱壳噪声。**改变程序逻辑的只有 1 字节**：

```
文件偏移 0xBCDD（VA 0x4BCDD）
  PG3-1.exe:         84 C0  75 19   test al, al / jnz +0x19
  PG3-1.1-crack.exe: 84 C0  EB 19   test al, al / jmp +0x19
```

另有 4 处字号 `6A 64`→`6A 5A`（100→90，将领信息界面 UI 微调）和 `.text` 尾部
24 字节无人引用的 `strlen` 死代码，与启动无关。

该跳转位于 CD 检测调用点 `0x4BCD6` 之后：检测函数 `sub_408010` 遍历 C:→Z:，
对每个盘符调 `GetDriveTypeA`，只认返回值 `5 (DRIVE_CDROM)`，还要盘上存在
`\Music\hq.wav`。检测失败时 `al=0`，原版 `jnz` 不跳，落入"请插入 CD"错误分支，
在 Win11 上表现为黑屏崩溃。`75`→`EB` 就是无条件跳过这个分支。

### 2.2 崩溃其实不在 exe（已证实）

Windows 事件日志和 9 份 minidump 给出的崩溃点是 **PG3Draw.dll+0x6C34**：

```asm
10006C30  mov eax, [ecx+10h]      ; eax = lpDD (DrawDllMainClass+0x10)
10006C33  push eax
10006C34  mov ecx, [eax]          ; ← 崩溃：lpDD == NULL
10006C36  call dword ptr [ecx+68h] ; IDirectDraw4::TestCooperativeLevel
```

触发链路：全屏显示模式创建失败（`RenderErr.txt`:
`desired fullscreen display mode not supported`）→ DirectDraw 对象为空 →
窗口收到自定义消息 `0x408` → `TestCooperativeLevel` 解引用空指针。

**关键证据：09:01 那份 dump 的进程名是 `PG3-1.1.exe`，即当时的 crack 文件，
它同样崩在 `PG3Draw+0x6C34`。** 所以这个崩溃既不是 exe 差异造成的，
也不是 crack 能修掉的——它属于渲染层。

### 2.3 三层原因拆解

| 层面 | 问题 | 谁解决 |
|---|---|---|
| ① CD 检测失败 | 落入错误分支 → 黑屏 | crack 的 1 字节 patch **或** PG3Fix 的运行时特征码 patch |
| ② DirectDraw 初始化失败 | `PG3Draw+0x6C34` 空指针崩溃 | 与 CD 无关；靠 PG3Fix 的 `ForceBPP` 消除触发条件 + `[Crash]` 兜底 hook |
| ③ 加载链可靠性 | ASI 方案依赖 loader 先加载、特征码命中、ini 开启 | crack 的静态 patch 完全不依赖这些 |

早期只给 `PG3-1.exe` 做免 CD，只解决了 ①，②仍在 → 仍然崩，于是得出
"crack 版正常"的印象。后来稳定的组合其实是
**`PG3-1.1-crack.exe` + 完整 PG3Fix ASI（① 由 exe 静态解决，② 由插件解决）**，
不是 crack 单文件的功劳。

工程上继续推荐 crack.exe 的理由在 ③：静态 1 字节 patch 开机即生效，不需要
`winmm.dll` 被 loader 加载、不需要 `PG3Fix.ini` 的 `NoCD=1`、不需要特征码在当前
版本上命中。ASI 则承担插件的全部加固与美化功能。两者是分工，不是二选一。

> 插件的免 CD 实现位于 `dllmain.cpp` 的 `ScanAndPatchNoCD()`：在
> `DllMain(DLL_PROCESS_ATTACH)` 里扫描主模块可执行段，命中
> `E8 ?? ?? ?? ?? 84 C0 ?? ?? 6A 01 56 57 53` 后把索引 7 的 `0x75` 改成 `0xEB`，
> 效果与 crack 一致，且不修改磁盘文件。

---

## 3. 脱离虚拟光驱加载 K 盘资产（无需 hook）

光盘上的资产原先在 `K:/DATA`、`K:/Video`、`K:/Music`。静态分析证明：
**把它们复制到游戏根目录就是原生支持的路径，不需要写任何 hook。**

### 3.1 路径解析链路（IDA 逆向结论）

`WinMain`（`0x40BCCF`~`0x40BDE8`）的逻辑：

1. `0x40BCDD` 的 patch 只跳过"请插入 CD"错误框，**不改变资源路径**。
2. 随后无条件把两个路径变量设为相对路径：`unk_472924 = "Video\"`、
   `unk_472A28 = "Music\"`。
3. 全局标志 `byte_4728DC` 全程恒为 0（仅 3 处引用，无任何写入非零），
   所以 `if (!byte_4728DC)` 的二次盘符枚举**永远执行**：遍历 C:→Z:，
   找 `GetDriveTypeA()==5` 且盘上有 `\Video\BigMap.bik` 的光驱。
4. **找不到光驱 → 路径变量保持相对路径** → 消费端拼上安装目录。

| 全局变量 | 含义 | 消费方 |
|---|---|---|
| `0x472924` `unk_472924` | Video 路径 | `sub_403830` → `BinkOpen` 播放 `.bik` |
| `0x472A28` `unk_472A28` | Music 路径 | `sub_409FE0` → `Audio_SetStreamPath` |
| `0x472B40` `unk_472B40` | 游戏安装目录 | `PG3StringTableClass::LoadFiles` |

消费端规则：**路径第 2 字节是 `:`（0x3A）就当绝对路径直接用，否则前面拼上
安装目录**。安装目录由 `sub_40C330` 通过 `GetModuleFileNameA` 取得，即 exe 所在
目录。所以无光驱时游戏原生查找的是：

```
I:\LocalGames\PGIII Scorched Earth\Video\
I:\LocalGames\PGIII Scorched Earth\Music\
```

### 3.2 已完成的复制与校验

从 K 盘复制 45 个文件 / 225.98 MB 到游戏根目录，逐个 MD5 比对一致：

| 目录 | 文件数 | 大小 | 内容 |
|---|---:|---:|---|
| `DATA/` | 32 | 0.73 MB | `MENU*.DAH/.DAL/.TTF` 等 |
| `Video/` | 8 | 93.48 MB | Bink 视频（含 `BigMap.bik`） |
| `Music/` | 5 | 131.77 MB | WAV 音乐（含 `hq.wav`） |

完整逐文件 SHA256 清单见 [`CD_ASSETS_SHA256.txt`](CD_ASSETS_SHA256.txt)，
可用于日后校验资产是否被改动。

关于 `DATA/`：exe 与 DLL 里搜不到 `MENU*.DAH` 的直接代码引用，文件名来自字符串表，
1.1 版本很可能不用它（菜单图在 `2DArt\`）。仍一并复制，无害。

### 3.3 使用步骤

1. **卸载 K: 虚拟光驱**（关键：若它仍挂着且有 `BigMap.bik`，游戏会走绝对路径
   继续从 K: 读，测不出根目录方案）。
2. 运行 `PG3-1.1-crack.exe`。
3. 动画与音乐正常即说明资源从游戏根目录加载成功。

> 若拔掉虚拟光驱后仍读不到资源，说明还有未扫到的读取点，备选方案是直接改写
> `0x472924` / `0x472A28` 两个全局路径变量为绝对路径（消费端天生支持），
> 不必再走 `GetDriveTypeA` 伪装光驱或 hook `CreateFileA`。

---

## 4. 相关文档

- `HOOK_NOTES.md` 第 8 节：两个 exe 的全量对比与崩溃定位
- `HOOK_NOTES.md` 第 13 节：minidump 解析与崩溃兜底修复
- `HOOK_NOTES.md` 第 16 节：本文摘要与索引
- `PG3-1.1-调查记录.md`（游戏目录）：1.1 补丁包与 exe 的原始调查
