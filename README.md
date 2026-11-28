# PanzerGeneral3Fixer

《装甲元帅 III：苏德战争》(Panzer General III: Scorched Earth) 的 ASI 插件修复工程。
参考 [PanzerGeneral2CHS](https://github.com/HaoJun0823/PanzerGeneral2CHS) 的
ASI loader 方案建立，目标是用 DLL hook / 特征码扫描修复游戏在 Win11 上的各类问题。

> 非官方个人作品，未获游戏官方授权；禁止商业使用。修改前请备份原始文件与存档。

## 当前功能：免 CD（NoCD）

1.1 版 `PG3-1.exe` 启动时做 CD 检测，失败后在 Win11 上黑屏崩溃。
本插件用特征码扫描定位那个检测跳转点，运行时把 `jnz` 改成 `jmp`（等价于现成 crack
的 1 字节修改），但**不改动磁盘上的 exe**，且能适配不同版本。

详见 [`Documents/HOOK_NOTES.md`](Documents/HOOK_NOTES.md)。

## 部署（开箱即用）

已将产物部署到游戏目录：

```
I:/LocalGames/PGIII Scorched Earth/
├── winmm.dll          ← ASI loader（Ultimate ASI Loader）
└── update/
    ├── PG3Fix.asi     ← 本插件（32 位 DLL）
    ├── PG3Fix.ini     ← 控制面板
    └── PG3Fix.log     ← 运行后生成
```

运行 `PG3-1.exe` 即可。若 `update/` 的 asi 在你机器上未被加载，把
`PG3Fix.asi` + `PG3Fix.ini` 移到游戏根目录的 `scripts/` 下（loader 标准路径）。

排障：看 `PG3Fix.log` —— 会记录主程序路径、特征码命中位置、patch 前后字节。
彻底关闭：把 `PG3Fix.ini` 的 `Enabled` 改成 0。

## 目录结构

```
PG3Fix_DLL/          C++ 源码（dllmain.cpp）+ VS 工程 + 编译产物 build/
Tools/build/         build_dll.py（编译/部署）、verify.py（验证）
dist/common/         winmm.dll（ASI loader）、PG3Fix.ini（配置模板）
Documents/           HOOK_NOTES.md（技术交接）、CD_ASSETS_AND_NOCD.md（exe 哈希/资产落地）、CD_ASSETS_SHA256.txt（资产校验清单）
```

## 构建

```bash
python Tools/build/build_dll.py --clean --deploy
python Tools/build/verify.py
```

工具链：VS2017 v141 x86 + Win10 SDK，无需 MinHook / NuGet。

## 渲染修复与窗口化（已实现）

进游戏后黑屏崩溃的根因是游戏默认请求 800x600x16 全屏，现代 Windows 的
DirectDraw 不支持 16 位 `SetDisplayMode`。插件 hook `PG3Rendr!sub_100ED560`
把色深强制为 32 位，并提供 3 种窗口模式（`PG3Fix.ini` 的 `WindowMode`）：

- `0` = 独占全屏（当前部署配置，多数玩家使用）
- `1` = 无边框窗口 800x600（模板默认，最稳，画面完整铺满）
- `2` = 同上但尝试居中（老渲染器 clipper 绑定创建位置，实测会黑屏，仅实验保留）

窗口尺寸通过 `WindowWidth/WindowHeight` 配置；游戏逻辑分辨率写死 800x600，
改大只会让画面缩在角落，别乱调。详细踩坑记录与原因见
`Documents/HOOK_NOTES.md` 第 9 节。

## 32bpp 文字/菜单紫色底边修复

真正根因在 `PG3Draw.dll`：它用 `1 << 色深` 计算 DirectDraw 透明键掩码，
32 位时 x86 移位取模导致掩码变成 0，洋红透明键失效，背景整块漏出。
插件 hook 该处指令，让 32bpp 使用全掩码；同时把字体强制为非抗锯齿，
消除 ClearType 在字形边缘留下的细紫边。
对应 ini：`[Render] FixColorKey32=1`（主修复）、`NonAntialiasedFont=1`（辅助）。
详见 `Documents/HOOK_NOTES.md` 第 10 节。

## 字体修改面板

`PG3Fix.ini` 新增 `[Font]` 段，可覆盖字体名、字号缩放、粗体/斜体/下划线、
正文颜色、阴影颜色和阴影开关。默认不换字体、不缩放，只把阴影强制为黑色，
以根治老版本"ClearType 下文字阴影变粉"的问题。

```ini
[Font]
FontName=Microsoft YaHei   ; 留空 = 游戏默认
FontSizeScale=1.15         ; 1.0 = 原样
TextColor=                 ; RRGGBB，留空 = 保持原色
ShadowColor=000000         ; 默认黑，不再发粉
ShadowEnabled=1
```

实测雅黑 + 1.15 倍字号可正常显示，无溢出。详见 `Documents/HOOK_NOTES.md` 第 11 节。

### 字体描边（默认开）

800x600 画面拉伸后，原版四方向 ±1 阴影几乎糊掉。现在把阴影升级为
半径可调的环形描边，覆盖 GDI 标签/版本号与浮雕大字（"战役"标题、将领姓名）：

```ini
[Font]
OutlineEnabled=1        ; 0 = 完全保持原样
OutlineColor=           ; 留空 = 继承 ShadowColor=000000
OutlineRadius=1         ; 0..4；建议 1~2，实测 3 会糊成黑块
OutlineStyle=1          ; 0=四方向 1=八方向（默认）
```

`[Font.Label]` / `[Font.Edit]` / `[Font.Emboss]` 也可各自用
`OutlineColor / OutlineRadius / OutlineStyle` 覆盖；Emboss 的颜色由
`ShadowBrightness` 决定，`OutlineColor` 不适用。详见 `HOOK_NOTES.md` 第 15 节。

### 三条绘制路径独立配置

游戏有三套文字类，字段布局和绘制方式都不同，统一配一个颜色只会让部分文字变色。
现在 `[Font]` 作为全局默认，另有三个独立段（留空则继承全局）：

| 配置段 | 对应文字 | 可改 |
|---|---|---|
| `[Font.Label]` | 右栏标签、按钮名（难度/真实度） | 正文色、阴影色、阴影开关 |
| `[Font.Edit]` | 战役描述正文、输入框 | 正文色、阴影色、阴影开关 |
| `[Font.Emboss]` | "战役"大标题、将领姓名 | 亮度（像素染色，**不支持 RRGGBB**） |

```ini
[Font.Label]
TextColor=FFFFFF           ; 右栏标签改白
[Font.Edit]
TextColor=00FF00           ; 战役描述正文改绿
[Font.Emboss]
MainBrightness=0.6         ; 浮雕字调亮（0.5=原样）
ShadowBrightness=0.4
```

实测三路径完全分离：右侧标签白、"古德里安"按钮（Edit）绿、浮雕标题保持原色。
详见 `Documents/HOOK_NOTES.md` 第 12 节。

## 崩溃兜底

`[Crash]` 段默认开启两项保护（由转储分析定位，详见 `HOOK_NOTES.md` 第 13 节）：

- `FixNiceBlit=1`：PG3Rendr 地形 `BltFast` 的 NULL 源矩形在异常路径会让
  游戏错误分支解引用空指针崩溃。**只在崩溃点兜底**（`NiceBlitCrashFix=1`）；
  `NiceBlitEntryFix` 默认关闭——入口替换会让透明键失效，战场直接黑底/白块。
- `FixTestCoop=1`：PG3Draw 的 `TestCooperativeLevel` 在 lpDD 为空时裸解引用
  （历史 dump 最高频崩溃点）。插件在 DirectDraw 未就绪时返回
  `DDERR_SURFACELOST` 而非崩溃。

分析转储可用 `python Tools/build/analyze_dump.py <dump文件>`（无需 WinDbg）。

## 战场花屏限制（必读）

实测 `ForceBPP=1`（强制 32bpp）和 `WindowMode=1/2`（窗口化）都会让
**真正的 3D 战场**出现左上白块、底部 UI 消失、鼠标白方块、地图发黑；
战役介绍/大地图界面看起来正常，所以很容易误判为"窗口化成功"。
出厂配置已改为 `ForceBPP=0`、`WindowMode=0`（独占全屏 16bpp），
窗口化仅作为实验选项保留。详见 `Documents/HOOK_NOTES.md` 第 14 节。

推荐玩法：使用自带免 CD 的 `PG3-1.1-crack.exe` + 本插件（默认配置）。
`PG3-1.exe` 在本机必须用 32bpp 才能启动，而 32bpp 恰好会花屏，
无法兼得。

## 脱离虚拟光驱运行（已实测）

光盘上的 `K:/DATA`、`K:/Video`、`K:/Music` 已复制到游戏根目录（45 个文件 /
226 MB）。**卸载 K: 虚拟光驱后直接运行 `PG3-1.1-crack.exe`**，动画和音乐
正常，无需任何 hook —— 无光驱时游戏原生就把 `Video\`、`Music\` 拼到 exe
所在目录；只有检测到光驱才会改走 `K:\...` 绝对路径。

exe 哈希指纹、为什么推荐 crack 版、资产逐文件 SHA256 校验清单，见
[`Documents/CD_ASSETS_AND_NOCD.md`](Documents/CD_ASSETS_AND_NOCD.md) 与
[`Documents/CD_ASSETS_SHA256.txt`](Documents/CD_ASSETS_SHA256.txt)。
