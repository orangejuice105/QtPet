# QtPet

[![Windows CI](https://github.com/orangejuice105/QtPet/actions/workflows/ci.yml/badge.svg)](https://github.com/orangejuice105/QtPet/actions/workflows/ci.yml)
![C++17](https://img.shields.io/badge/C%2B%2B-17-blue)
![Qt6](https://img.shields.io/badge/Qt-6.5%2B-41CD52)
![Platform](https://img.shields.io/badge/Platform-Windows%2011%20x64-0078D6)
[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](LICENSE)

基于 C++17 与 Qt 6 开发的 Windows 桌面常驻 2D 桌宠与轻量个人效率助手。程序以无边框逐像素透明窗口常驻桌面，集成了多屏边界约束、系统托盘、番茄专注计时器、SQLite 持久化待办提醒以及支持安全校验与热切换的配置驱动角色包机制。

---

## 核心特性

- **无边框透明常驻与自动漫步**：逐像素透明绘制（每帧 `CompositionMode_Source` 清底防残影），支持左键拖动、单击问候、系统托盘隐藏（隐藏态暂停帧定时器与随机漫步，降低后台唤醒）及一键找回主屏中心。
- **多屏几何边界与状态机**：纯值几何计算支持负坐标副屏、任务栏工作区夹紧与 `50 ms` 防抖屏幕拓扑变更恢复；`Idle / Walking / Sleeping / Held` 四态互斥管理，通过单调递增 `walkId` 隔离过期动画回调。
- **番茄钟与独立助手面板**：独立顶层窗口解耦生命周期，基于 UTC 截止时刻计算剩余时间（跨系统休眠单次结算不补跑），到期同步通知助手面板、角色状态机与系统托盘。
- **SQLite 持久化待办与单实例锁**：基于 `PRAGMA user_version` 实现 `0 -> 1 -> 2` 事务迁移与 `VACUUM INTO` 升级前一致快照备份，通过 `QAbstractListModel` 绑定视图；启动阶段持有 `QLockFile` 防止同一数据目录出现多个提醒源。
- **配置驱动角色包热切换**：内置默认角色与外部 `manifest.json` + PNG 序列包统一加载，运行时无需重启或重编即可热切角色；支持脚底锚点原地对齐、拖动期间延迟切包、逐级路径与 NTFS 目录联接（junction）拦截，以及解码前像素/内存预算检查。

---

## 架构概览

项目按“纯核心逻辑 / 存储层”与“Qt 展示交互层”分层，核心模块不依赖 `QWidget`，可脱离图形界面独立编译运行自动化测试；窗口与业务服务在 `src/main.cpp` 中平级装配，避免跨窗口强耦合指针。

```mermaid
flowchart LR
    Main["main.cpp\n装配根 + QLockFile 单实例锁"]

    subgraph Core["纯核心与存储层（无 QWidget 依赖，7 套 CTest 覆盖）"]
        Bounds["ScreenBounds\n多屏工作区几何"]
        Ctrl["PetController\n四态行为状态机"]
        Prefs["Preferences\nQSettings INI 偏好"]
        Focus["FocusTimer\nUTC 番茄计时核心"]
        Repo["TaskRepository\nSQLite 迁移与事务仓储"]
        Svc["TaskService\n待办校验与定时提醒"]
        Loader["CharacterPackLoader\n角色包安全校验与解码"]
    end

    subgraph UI["展示与交互层（Qt Widgets / Model-View）"]
        Player["FramePlayer\n帧缓存与单次链式调度"]
        Pet["PetWindow\n透明桌宠窗口 + 系统托盘"]
        Model["TaskListModel\nQAbstractListModel 投影"]
        Panel["AssistantPanel\n番茄钟与待办管理面板"]
    end

    Main --> Pet
    Main --> Panel
    Main --> Focus
    Main --> Svc

    Pet --> Bounds
    Pet --> Ctrl
    Pet --> Prefs
    Pet --> Loader
    Pet --> Player

    Svc --> Repo
    Svc --> Model
    Model --> Panel
    Focus --> Panel
    Focus --> Pet
    Svc --> Panel
    Svc --> Pet
```

### 关键工程决策

- **状态隔离与动画竞态防护**：`PetController` 每次发起行走递增 64 位 `walkId`，打断行走时先作废旧编号再发 `stopWalk()`，确保迟到的 `QPropertyAnimation::finished` 回调无法误停后续新行走；手动 `Sleeping` 状态在托盘隐藏、断屏恢复和提醒送达期间均保持不被意外覆盖。
- **SQLite 升级安全与并发锁语义**：`TaskRepository` 将所有 `QSqlDatabase` 访问封装在 `.cpp` 内部并采用独立 UUID 命名连接；文件库版本升级前先用 `VACUUM INTO` 生成一致备份并通过 `PRAGMA quick_check` 校验；写操作均在显式事务内完成参数化绑定并在 `commit()` 前释放活动语句，锁冲突时自动回滚并保留内存状态不变。
- **待办提醒一致性**：区分“任务完成”与“提醒确认（`ack_utc_ms`）”，单次进程驻留按 `(id, due_utc_ms)` 去重；修改提醒时间会同步清空确认记录与去重键，同时 `acknowledgeReminder()` 核对调用方携带的 `expectedDueUtcMs`，拦截旧界面迟到确认（`StaleAck`）。
- **外部角色包安全边界与原子热切**：`CharacterPackLoader` 在解码前先执行逐段路径校验（禁止 `..`、绝对路径、盘符/冒号/URL 协议、UNC、符号链接与 Windows NTFS 目录联接，并按规范路径前缀防止 `pack` / `pack2` 绕过），再通过 `QImageReader::size()` 强制拦截单边超过 `1024 px`、整包超过 `128` 帧或累计 RGBA 超过 `64 MiB` 的候选包；热切换严格先验证并解码到候选对象再一次性原子替换，失败时保留当前角色、状态与已保存偏好。

---

## 快速开始

### 环境要求

- **操作系统**：Windows 11（64 位）
- **编译器**：Visual Studio 2022（MSVC x64 工具链，C++17）
- **构建工具**：CMake 3.19+、Ninja（推荐，避免中文 MSVC 下 `JOM` 丢失头文件依赖）
- **Qt 版本**：Qt 6.5+（推荐 6.8 LTS 或 6.12，需包含 `Core`、`Gui`、`Widgets`、`Sql`、`Test`）

### 编译与运行测试

在 **x64 Native Tools Command Prompt for VS 2022** 中执行（将 `E:\Qt\6.12.0\msvc2022_64` 替换为本机 Qt 安装路径）：

```powershell
cmake -S . -B build/release -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_CXX_COMPILER=cl -DCMAKE_PREFIX_PATH="E:\Qt\6.12.0\msvc2022_64"
cmake --build build/release
ctest --test-dir build/release --output-on-failure -V
```

### 一键构建并打包 Windows 便携版

项目提供 [scripts/package_release.ps1](scripts/package_release.ps1)，自动完成 Release 编译、全套 CTest 校验、`windeployqt --release` 依赖收集、随包角色目录复制与 `.zip` 压缩：

```powershell
powershell -NoProfile -ExecutionPolicy Bypass -File .\scripts\package_release.ps1 -Version v1.0
```

打包输出位于 `dist/QtPet-v1.0-win64/` 与 `dist/QtPet-v1.0-win64.zip`（约 `15.7 MB` 压缩包 / `35.0 MB` 解压目录，已包含 `pets/bocchi` 外部角色包与 `qgif.dll` / `qsqlite.dll` / `qwindows.dll` 插件）。

> 便携包默认启用 `--no-compiler-runtime` 以控制分发体积；若目标电脑未安装 Visual Studio，需先安装 [Microsoft Visual C++ 2015–2022 Redistributable (x64)](https://learn.microsoft.com/cpp/windows/latest-supported-vc-redist)。

### 常用交互

- **左键单击**：弹出问候气泡；**左键拖动**：移动桌宠位置并在松手后夹紧到所在屏幕可用工作区。
- **右键桌宠 / 右键系统托盘图标**：打开共享菜单，支持 **番茄助手**、**切换角色**、**隐藏/显示桌宠**、**找回桌宠**、**置顶**、**自动漫步**、**睡觉/唤醒** 与 **退出**。
- **本地数据目录**：
  - 偏好设置：`%LOCALAPPDATA%\QtPet\QtPet\settings.ini`（`AppConfigLocation`）
  - 待办数据库与单实例锁：`%LOCALAPPDATA%\QtPet\QtPet\tasks.db`、`qtpet.lock`（`AppLocalDataLocation`）
  - 自定义外部角色目录：`%LOCALAPPDATA%\QtPet\QtPet\pets\` 或可执行程序同级 `pets\`

---

## 自动化测试与构建验证

项目包含 **7 套独立无 GUI 测试目标**（`Qt Test` + `CTest`），均在 Windows MSVC 2022 Release 模式下实测通过（总耗时 `1.45 s`），并由 [GitHub Actions Windows CI](.github/workflows/ci.yml) 自动执行构建、测试与打包：

| 测试目标 | 覆盖范围 | 链接依赖 |
| :--- | :--- | :--- |
| `test_screenbounds` | 负坐标副屏夹紧、超大窗口缩放、最大交叠恢复、断屏居中回主屏与空隙兜底 | `Qt::Core`, `Qt::Test` |
| `test_petcontroller` | 四态优先级、过期 `walkId` 拦截、`Sleeping` 跨隐藏/断屏/提醒保留与重入安全 | `Qt::Core`, `Qt::Test` |
| `test_preferences` | INI 缺失默认值、多级目录自动创建、损坏坐标降级与选中角色 ID 持久化 | `Qt::Core`, `Qt::Test` |
| `test_focustimer` | 专注/手动休息/取消闭环、毫秒向上取整边界、跨休眠单次结算与同步重入 | `Qt::Core`, `Qt::Test` |
| `test_tasks` | SQLite CRUD、200 码点 Unicode 校验、`v1 -> v2` `VACUUM INTO` 备份迁移、双连接锁冲突回滚、提醒去重与 `StaleAck` | `Qt::Core`, `Qt::Sql`, `Qt::Test` |
| `test_tasklistmodel` | 挂载 Qt 官方 `QAbstractItemModelTester` 验证插删改重排、`dataChanged` 精确角色与写失败零变更 | `Qt::Core`, `Qt::Sql`, `Qt::Test` |
| `test_characterpack` | 内置包与 `pets/bocchi` 加载、坏 JSON / 未知版本、路径穿越与真实 Windows `mklink /J` 联接拦截、预算超限、可选动作降级与同 ID 冲突扫描 | `Qt::Core`, `Qt::Gui`, `Qt::Test` |

更多分里程碑实机验收、异常排查与资源占用记录见 [docs/verification.md](docs/verification.md)。

---

## 自定义外部角色包格式

将符合下方结构的目录放入程序同级 `pets/` 或 `%LOCALAPPDATA%\QtPet\QtPet\pets/`，右键打开 **「切换角色」** 即可自动发现并切换，无需重新编译。

<details>
<summary>展开查看 <code>manifest.json</code> 协议与目录示例</summary>

```text
pets/your_character/
├── manifest.json
├── idle/0001.png ...
├── walk/0001.png ...    # 可选，缺失或含坏帧时整段回退为 idle 并提示告警
└── sleep/0001.png ...   # 可选，缺失或含坏帧时整段回退为 idle 并提示告警
```

```json
{
  "manifestVersion": 1,
  "id": "bocchi",
  "name": "波奇酱",
  "canvas": { "width": 136, "height": 136 },
  "anchor": { "x": 68, "y": 130 },
  "defaultFacing": "left",
  "allowMirror": true,
  "clips": {
    "idle": {
      "fps": 10,
      "loop": true,
      "frames": ["idle/0001.png", "idle/0002.png"]
    },
    "walk": {
      "fps": 18,
      "loop": true,
      "frames": ["walk/0001.png", "walk/0002.png"]
    },
    "sleep": {
      "fps": 12,
      "loop": true,
      "frames": ["sleep/0001.png", "sleep/0002.png"]
    }
  }
}
```

**约束规则**：
- `manifestVersion` 固定为 `1`；`id` 仅允许 `1~64` 位字母、数字、下划线与连字符，与已有包或内置 `xiaohei` 冲突时忽略后者并在菜单中提供诊断详情。
- `fps` 范围为 `1~30` 的整数；单帧尺寸上限 `1024 × 1024`，单包总帧数上限 `128`，整包累计解码 RGBA 内存上限 `64 MiB`。
- 所有帧路径必须为包目录内的相对 `.png` 普通本地文件，禁止包含 `..`、盘符、协议、UNC、符号链接或 Windows 目录联接。

</details>

---

## 限制与非目标

- **目标平台**：当前仅面向 Windows 11 x64 设计并验证；Linux/macOS 下的无边框穿透、托盘与路径联接行为未作为支持目标。
- **渲染范围**：仅支持基于 `QPainter` 的 2D 帧序列（内置 GIF 与外部 PNG 序列），不内置 Live2D、Spine 或 3D 骨骼渲染引擎。
- **纯本地架构**：所有配置与待办仅存储在本地文件与 SQLite 数据库中，不提供云同步、联网服务或 AI 对话后端。
- **系统横幅通知依赖系统开关**：当 Windows 系统通知总开关关闭或处于勿扰模式时，系统托盘横幅不会弹出，但独立助手面板与桌宠气泡提醒仍正常送达。

---

## 素材与版权声明

- **源代码许可**：本仓库源代码基于 [MIT License](LICENSE) 开源。
- **角色美术素材声明**：本仓库中的内置角色动画（`resources/pets/`）与示例外部角色包素材（`pets/bocchi/`）均收集整理自公开网络，**仅用于开源项目功能展示与非商业交流**，不包含在源代码的 MIT 许可范围内，其相关形象与素材版权均归原作者或对应版权方所有。若相关素材侵犯了您的合法权益，请通过 GitHub Issue 联系，我们将在收到通知后第一时间删除或替换对应素材。

---

## 文档索引

- [里程碑验收与测试记录](docs/verification.md)
- [Windows Release 一键打包脚本](scripts/package_release.ps1)
- [GitHub Actions CI 配置](.github/workflows/ci.yml)
- [开源许可证（MIT）](LICENSE)
