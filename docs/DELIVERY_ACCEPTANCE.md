# MiniObsidian 交付验收记录表 (`v3.3.0`)

依据课程《Qt 6 目标清单》《Qt 构建、打包与部署专题》要求，整理本版本构建定版信息、SQLite 三步自检输出、Release 交付产物清单及干净环境启动验证证据。

---

## 1. 构建配置定版卡

| 配置项 | MinGW 轻量版 | MSVC + WebEngine 完整版 |
| :--- | :--- | :--- |
| **应用版本** | `v3.3.0` (`CMakeLists.txt` `VERSION 3.3.0`) | `v3.3.0` (`CMakeLists.txt` `VERSION 3.3.0`) |
| **Qt 版本与 Kit** | Qt `6.8.2` `mingw_64` | Qt `6.8.2` `msvc2022_64` |
| **编译器** | MinGW GCC `13.1.0` x64 | MSVC `19.44.35223.0` (VS 2022 Community) |
| **构建模式** | `Release` (`build-mingw-release`) | `Release` (`build-msvc-release`) |
| **编辑器引擎** | `Qt Widgets` (`MINIOBSIDIAN_ENABLE_WEBENGINE=OFF`) | `Qt WebEngine (CodeMirror 6)` (`MINIOBSIDIAN_ENABLE_WEBENGINE=ON`) |
| **交付压缩包** | `dist/MiniObsidian-v3.3.0-win64-lite.zip` (`22.59 MB`) | `dist/MiniObsidian-v3.3.0-win64-webengine.zip` (`153.92 MB`) |
| **SHA-256** | `AA2939C310157688E8A5EFBE00220C6BB05643B1413D0F7038485930356EA89B` | `707D141F13B6209E5B8106C306DC458A3388E91032A8E28143C8A65EA365CF5B` |

---

## 2. SQLite 自检证据（`MiniObsidian.exe --self-check`）

在剥离 `PATH`（仅保留 `C:\Windows\System32;C:\Windows`）且清除 `QT_PLUGIN_PATH` 的干净环境中直接运行打包目录内的 `MiniObsidian.exe --self-check`，退出码均为 `0`，实测 `logs/miniobsidian.log` 输出如下：

**MinGW Release 版**：
```text
[2026-12-30 14:17:14.335] [INFO] MiniObsidian v3.3.0 self-check | Qt=6.8.2 | log=C:/Users/Lenovo/Desktop/软件实习/第四天-12.29/MiniObsidian/dist/MiniObsidian-v3.3.0-win64-mingw/logs/miniobsidian.log
[2026-12-30 14:17:14.344] [INFO] [SELF-CHECK] 1/4 drivers: [QSQLITE, QMIMER, QODBC, QPSQL] -> PASS
[2026-12-30 14:17:14.368] [INFO] [SELF-CHECK] 2/4 disk DB & CREATE/INSERT (C:/Users/Lenovo/AppData/Local/Temp/MiniObsidian-ofrAIf/selfcheck.db) -> PASS
[2026-12-30 14:17:14.369] [INFO] [SELF-CHECK] 3/4 SELECT readback (1, sqlite-selfcheck-ok) -> PASS
[2026-12-30 14:17:14.382] [INFO] [SELF-CHECK] 4/4 FTS5 trigram Chinese search -> PASS
[2026-12-30 14:17:14.383] [INFO] [SELF-CHECK] RESULT: PASS
```

**MSVC + WebEngine Release 版**：
```text
[2026-12-30 14:17:20.964] [INFO] MiniObsidian v3.3.0 self-check | Qt=6.8.2 | log=C:/Users/Lenovo/Desktop/软件实习/第四天-12.29/MiniObsidian/dist/MiniObsidian-v3.3.0-win64-msvc/logs/miniobsidian.log
[2026-12-30 14:17:20.980] [INFO] [SELF-CHECK] 1/4 drivers: [QSQLITE, QMIMER, QODBC, QPSQL] -> PASS
[2026-12-30 14:17:21.010] [INFO] [SELF-CHECK] 2/4 disk DB & CREATE/INSERT (C:/Users/Lenovo/AppData/Local/Temp/MiniObsidian-nLaxdb/selfcheck.db) -> PASS
[2026-12-30 14:17:21.010] [INFO] [SELF-CHECK] 3/4 SELECT readback (1, sqlite-selfcheck-ok) -> PASS
[2026-12-30 14:17:21.032] [INFO] [SELF-CHECK] 4/4 FTS5 trigram Chinese search -> PASS
[2026-12-30 14:17:21.033] [INFO] [SELF-CHECK] RESULT: PASS
```

---

## 3. Release 交付目录与插件对齐核对

| 目录 / 文件 | MinGW Release | MSVC + WebEngine Release | 用途说明 |
| :--- | :---: | :---: | :--- |
| `MiniObsidian.exe` / `QtWebEngineProcess.exe` | 仅主程序 | 含 `QtWebEngineProcess.exe` | Release 可执行文件（无 `*d.dll` 调试库） |
| `platforms/qwindows.dll` | ✅ | ✅ | Windows 平台插件（缺则无反应秒退） |
| `sqldrivers/qsqlite.dll` (+ 其它 SQL 插件) | ✅ | ✅ | SQLite 运行时驱动 |
| `imageformats/` (`qgif/qico/qjpeg/qsvg.dll`) | ✅ | ✅ | 图片与 SVG 矢量插件 |
| `styles/qmodernwindowsstyle.dll` + `iconengines/` | ✅ | ✅ | Widgets 现代样式与 SVG 图标引擎 |
| `tls/` (`qschannelbackend.dll`, `qcertonlybackend.dll`) | ✅ | ✅ | HTTPS TLS 后端（Claudian HTTP API） |
| `resources/` + `translations/qtwebengine_locales/` | — | ✅ | Chromium ICU 数据、资源包与 V8 快照 |
| 编译器运行库 | `libgcc_s_seh-1.dll`、`libstdc++-6.dll`、`libwinpthread-1.dll` | `vcruntime140*.dll`、`msvcp140*.dll`、`concrt140.dll` + `vcredist/vc_redist.x64.exe` | 脱离开发机独立运行的 C/C++ 运行库 |
| `logs/`、`README.md`、`LICENSE`、`使用说明.txt` | ✅ | ✅ | 运行日志落盘目录与随包文档 |

---

## 4. 六项交付验收表

| 检查项 | 操作与核查方式 | 通过标准与实测结果 | 证据状态 |
| :--- | :--- | :--- | :--- |
| **1. Release 构建与安装规则** | 分别执行 `build.ps1 -Toolchain MinGW -BuildType Release -Deploy -Test -Package` 与 `MSVC -EnableWebEngine` 版本，并运行 `cmake --install` 到临时前缀 | 双工具链均 0 错误编过，0 调试库泄漏，已剔除 `qmltooling/qmldbg_*.dll` 调试工具插件且不含 `.svg` 测试文件；`cmake --install` 正确导出 `bin/MiniObsidian.exe`、`README.md`、`LICENSE` | ✅ 已在本机脚本实测通过 |
| **2. 干净环境（剥离 PATH）启动** | 设 `PATH=C:\Windows\System32;C:\Windows`、移除 `QT_PLUGIN_PATH`，分别启动 `dist/` 内 MinGW 与 MSVC 版 GUI | 两版均在 4s 内保持存活正常启动并写入 `logs/miniobsidian.log`，`Qt=6.8.2` 与 `SQL=[QSQLITE, ...]` 完整记录 | ✅ 已通过脚本剥离环境实测（注：交接前建议再在无 Qt/VS 的物理机上双击复验一次） |
| **3. SQLite 驱动与建表读写** | 执行 `MiniObsidian.exe --self-check`；打开任意本地 Vault 验证 `.miniobsidian/index.db` 重建 | 4/4 自检通过；`SqliteNoteRepository::openVault()` 会在缺驱动时显式提示 `drivers()` 列表而非静默失败 | ✅ 实测通过（见第 2 节日志） |
| **4. 核心功能与离线降级** | 在无 AI / 断网条件下打开知识库、编辑预览 Markdown、点击 `[[双链]]`、查看图谱、检索与导出 | 知识库核心读写、FTS5 搜索、图谱（`QThreadPool` 后台计算）与 `.base` 均纯本地离线可用；AI 请求超时或未配 Key 时给出明确状态提示，不崩溃不阻塞主流程（`StubAiBackend` 已于 `c2e0204` 移除） | ✅ 代码与本地运行时逻辑已确认 |
| **5. 版本号统一与关于信息** | 打开设置菜单 ->「关于 MiniObsidian…」与帮助弹窗 | 展示统一版本号 `v3.3.0`、Qt 运行时 `6.8.2`、构建配置 `Release`、编辑器引擎、已加载 SQL 驱动及当前日志路径 | ✅ 已合入 `MainWindow.cpp` 与 `main.cpp` |
| **6. 日志可追责与轮转** | 检查 `logs/miniobsidian.log` 内容与超过 2MB 轮转逻辑 | 启动参数、SQL 驱动、`[SELF-CHECK]` 及 Qt 运行期警告自动落盘 `logs/miniobsidian.log`（写权限受限时回退 `AppLocalDataLocation/logs`），超过 2MB 自动轮转为 `.log.1` | ✅ 已生成并读取真实日志文件 |
