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
Documents/           HOOK_NOTES.md（技术交接）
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

- `0` = 独占全屏
- `1` = 无边框窗口 800x600（**默认，最稳**，画面完整铺满）
- `2` = 同上但尝试居中（老渲染器 clipper 绑定创建位置，实测会黑屏，仅实验保留）

窗口尺寸通过 `WindowWidth/WindowHeight` 配置；游戏逻辑分辨率写死 800x600，
改大只会让画面缩在角落，别乱调。详细踩坑记录与原因见
`Documents/HOOK_NOTES.md` 第 9 节。

## 后续

若要真正实现"带标题栏 + 自由居中"的标准窗口，需要 hook 游戏的
`CreateWindowEx` 在窗口**创建时**就设好样式和位置（创建后再改会因
custom WndProc / DirectDraw clipper 导致黑屏）。工作量较大，暂未实现。
