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
