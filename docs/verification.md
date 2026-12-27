# QtPet 里程碑验收记录

本文档按开发里程碑记录各版本在真实环境下的构建、实机验收结果与后续待补项。

---

## v0.0.1 — 透明窗口原型

### 测试环境
- **操作系统**：Microsoft Windows 11 家庭中文版（Build 22631）
- **Qt Kit**：Desktop Qt 6.12.0 MSVC2022 64bit
- **构建方式**：CMake（Qt Creator）
- **当前验证素材**：内置资源 `:/pet/placeholder.gif`（`resources/pets/Luoxiaohei1.gif`，`QPixmap` 静态首帧绘制）

### 已实现范围
- 无边框逐像素透明窗口（`Qt::FramelessWindowHint` + `Qt::WA_TranslucentBackground`）
- 固定逻辑画布尺寸 `180 × 180`，在中间 `120 × 120` 区域绘制内置占位图
- 右键菜单（父对象为 `PetWindow`），支持可勾选的“置顶”切换与“退出”
- 运行时切换 `Qt::WindowStaysOnTopHint` 前记录 `isVisible()` 与 `pos()`，切换后恢复显示与原逻辑位置

### 实机验收清单
- [x] 无边框透明窗口正常显示，无系统边框与背景底色
- [x] 右键点击角色主体可正常弹出菜单
- [x] 透明外沿区域点击可穿透至下层窗口（原生分层窗口透明命中生效，暂无需额外 `setMask`）
- [x] 切换“置顶”开关生效，切换后窗口保持可见且停留在原位置
- [x] 点击“退出”可正常退出应用并结束进程
- [ ] 待补充：高 DPI（150% 缩放）专项复测记录与实机截图（截图可放至 `docs/images/` 目录并在本节引用）

### 结论与备忘
- 当前项目后续规划以 GIF 素材为主，首版已确认原生透明点击穿透正常；动画播放（`QMovie` / `FramePlayer`）、每帧透明清底与鼠标交互（单击、拖动）按计划进入 `v0.0.2`。

---

## v0.0.2 — 交互与帧播放

### 测试环境
- **操作系统**：Microsoft Windows 11 家庭中文版（Build 22631）
- **Qt Kit**：Desktop Qt 6.12.0 MSVC2022 64bit
- **构建方式**：CMake（Qt Creator / Clean Ninja+MSVC 验证构建）
- **内置素材**：
  - `:/pet/idle.gif`（`resources/pets/idle.gif`，`240 × 240`，10 帧）
  - `:/pet/walk.gif`（`resources/pets/walk.gif`，`480 × 480`，12 帧）
  - `:/pet/sleep.gif`（`resources/pets/sleep.gif`，`190 × 190`，34 帧；原素材为伪 `.gif` 后缀 WebP，已转为标准透明 `GIF89a`）

### 已实现范围
- 抽出独立动画模块 `src/animation/FramePlayer`（继承 `QObject`，不依赖窗口）：
  - 使用 `QImageReader` 逐帧解码预缓存为 `QPixmap` 与帧间隔列表，并对异常过小帧间隔做下限兜底
  - 单次链式 `QTimer` 调度（`setSingleShot(true)`），切换片段先停旧定时器再重置第 0 帧，单帧片段停表省电
  - 状态先于 `frameChanged()` 信号更新，避免同线程同步槽读到旧状态或越界索引
- `PetWindow` 绘制升级：
  - 每帧先以 `QPainter::CompositionMode_Source` 清成全透明，再切回 `CompositionMode_SourceOver` 绘制当前帧（防残影）
  - 引入统一逻辑画布上限 `120 × 120`（`Qt::KeepAspectRatio` 等比缩放）与底部居中脚底锚点 `(90, 156)`
- 鼠标手势与单击问候：
  - 左键按下记录全局坐标与窗口偏移，移动超 `QApplication::startDragDistance()` 后进入拖动（且不因拖回原点附近触发死区卡顿），松手单次结算
  - 单击在窗口顶部留白区叠加半透明圆角问候气泡，单次 `QTimer` 2 秒自动收起
- 右键菜单支持手动切换“待机 / 行走 / 睡觉”，并保留“置顶”与“退出”

### 实机验收清单
- [x] 单击角色稳定弹出问候气泡，2 秒后自动消失，不触发窗口位移
- [x] 拖动角色流畅跟手，不误触发单击问候；拖出轮廓外松手后仍可继续响应后续交互
- [x] 连续切换“待机 / 行走 / 睡觉”三种动画片段，角色显示完整、脚底位置稳定、帧率不翻倍
- [x] 置顶切换（保持可见与原位置）与退出结束进程均正常回归
- [x] 从干净构建目录配置并编译 MSVC x64 目标通过

### 结论与备忘
- `v0.0.2` 交互与帧播放里程碑验收通过；四态行为控制器（`PetController`）、多屏边界约束（`ScreenBounds`）、当前屏自动漫步、系统托盘与用户偏好持久化（`QSettings`）按计划进入 `v0.1`。

---

## v0.1 — 常驻桌宠

### 测试环境
- **操作系统**：Microsoft Windows 11 家庭中文版（Build 22631）
- **Qt Kit**：Desktop Qt 6.12.0 MSVC2022 64bit（CMake 3.30.5 + Ninja + MSVC 19.42）
- **自动化测试**：Qt Test + CTest（3 套独立无 GUI 测试目标，仅链接 `Qt::Core` 与 `Qt::Test`）

### 已实现范围
- **纯值多屏几何模块**（`src/core/ScreenBounds`，零 GUI 依赖）：
  - 画布过大先等比缩至工作区可容纳（`fitSizeToWorkArea`），单屏安全夹紧（`clampTopLeft`，兼容负坐标与防 `QRect::right()` 差 1 像素）
  - 主屏工作区兜底查找（`primaryWorkArea`）与工作区居中（`centerInWorkArea`）
  - 启动/断屏位置恢复（`restoreTopLeft`：最大交叠面积选屏，打平时优先偏好屏再主屏，零交叠居中回主屏）与拖放后优先光标屏收回（`clampAfterDrag`，空隙自动兜底）
- **四态行为控制器**（`src/pet/PetController`，零 GUI 依赖）：
  - 集中管理互斥状态 `Idle / Walking / Sleeping / Held`，单调递增 `quint64 walkId` 防止旧行走完成回调误停新行走
  - 严格优先级：`Held` 不受睡眠/提醒/漫步抢占；手动 `Sleeping` 在隐藏、断屏、提醒期间保留，仅显式唤醒或直接按住解除；无移动空间保持 `Idle` 并维持单次决策接力
  - 信号发射保持重入安全（状态更新与 `activeWalkId_` 作废先于信号发出）
- **动画与交互升级**（`src/animation/FramePlayer` + `src/ui/PetWindow`）：
  - `FramePlayer` 预扫描 Alpha 通道计算整段统一归一化脚底锚点（消除切换动作上下跳动），预缓存水平镜像帧（`QImage::flipped(Qt::Horizontal)`），并确保 `frameChanged()` 重入安全
  - `PetWindow` 接入 `QPropertyAnimation` 平滑漫步（按 `walk.gif` 默认朝左正确映射水平翻转）、行走中按下立即停步跟手、拖完松手安全收回
- **系统托盘与屏幕拓扑监听**（`PetWindow`）：
  - 托盘可用时启用 `QApplication::setQuitOnLastWindowClosed(false)`，右键与托盘通过 `QMenu::aboutToShow` 共享同一组 `QAction`
  - 支持隐藏桌宠（停帧、停漫步与决策）、托盘单击/双击唤回（强制重启帧播放）、一键找回主屏中心
  - 通过 `50ms` 防抖定时器监听 `screenRemoved`、`screenAdded`、`primaryScreenChanged` 与 `QScreen::availableGeometryChanged`
- **偏好持久化**（`src/settings/Preferences`，零 GUI 依赖）：
  - 使用 `QSettings::IniFormat` 写入用户可写配置目录（`QStandardPaths::AppConfigLocation`），持久化置顶、自动漫步、上次窗口坐标与屏幕名；自动创建缺失目录并对损坏坐标做安全降级
  - 启动恢复偏好与位置（结合 `ScreenBounds::restoreTopLeft`），关键交互即时落盘并挂接 `QCoreApplication::aboutToQuit` 兜底

### 自动化测试结果（CTest）
- [x] `test_screenbounds`：负坐标副屏夹紧、过大窗口缩放夹紧、最大交叠与打平权重、断屏回主屏居中、跨屏光标与逻辑空隙兜底、无主屏标记兜底 —— **Passed**
- [x] `test_petcontroller`：行走 A 被按下打断后启动 B 再投递 A 迟到回调（B 毫发无损）、`Held` 优先级与单次松手终态、手动 `Sleeping` 跨越隐藏/提醒/断屏保留、无空间维持 `Idle`、信号重入拦截过期 `startWalk` —— **Passed**
- [x] `test_preferences`：首次缺文件默认偏好、缺失多级目录自动创建与负坐标读写往返、原点 `(0, 0)` 区分首次未保存、损坏坐标文本安全降级 —— **Passed**
- [x] 干净构建目录完整构建 `[27/27]`（`QtPet.exe` + 3 套测试目标）通过，`ctest` `3/3 (100%)` 通过

### 实机验收清单
- [x] 启动落位与自动漫步流畅，左右行走自动镜像转身，脚底锚点稳定无跳动
- [x] 行走中左键按住立即刹停跟手，松手后恢复待机与自动漫步
- [x] 拖动至屏幕边缘/任务栏外松手自动收回可用工作区内，不掉入任务栏
- [x] 隐藏桌宠后停帧停漫步且进程常驻托盘，托盘图标可一键恢复显示与“找回桌宠”回主屏正中
- [x] 修改置顶、自动漫步与窗口位置后退出并重启，各项偏好与位置均准确恢复
- [ ] 待补充：双物理显示器热拔插与混合 DPI（100% + 150%）实机复测（逻辑与边界已由 `test_screenbounds` 自动化用例覆盖）

### 结论与备忘
- `v0.1` 常驻桌宠里程碑验收通过，可作为稳定常驻版本打标签发布；番茄专注计时器（`FocusTimer`）、简易助手面板与角色提醒联动按计划进入 `v0.2`。

---

## v0.2 — 番茄钟与角色联动

### 测试环境
- **操作系统**：Microsoft Windows 11 家庭中文版（Build 22631）
- **Qt Kit**：Desktop Qt 6.12.0 MSVC2022 64bit（CMake 3.30.5 + Ninja + MSVC 19.42）
- **自动化测试**：Qt Test + CTest（4 套独立无 GUI 测试目标，仅链接 `Qt::Core` 与 `Qt::Test`）

### 已实现范围
- **纯核心番茄计时模块**（`src/assistant/FocusTimer`，零 GUI 依赖）：
  - 维护四个互斥阶段：`Idle / Focusing / WaitingForBreak / Breaking`，遵循“先更新内部状态、再对外发出信号”的重入安全顺序
  - 统一基于 UTC 截止时刻（`QDateTime::currentDateTimeUtc()`，支持注入 `nowUtc` 用于确定性单测）计算剩余整秒数（向上取整且下限为 `0`），内部 `500ms` 周期 `QTimer` 仅作低频检查心跳
  - 专注到期停表、清空截止时刻、进入 `WaitingForBreak` 后发出一次 `breakDue()`；休息须由用户手动 `startBreak()` 确认并按实际确认时刻计算休息截止时间；跨休眠越过多个周期仅单次结算不补跑
- **独立简易助手面板**（`src/ui/AssistantPanel`，独立顶层窗口，与桌宠生命周期解耦）：
  - 纯代码 `QVBoxLayout` / `QHBoxLayout` 布局，展示当前阶段、28pt 加粗 `MM:SS` 倒计时、自动换行提醒文案、可调专注/休息秒数框（默认 `1500s / 300s`，空闲修改专注时长实时预览）与三个按阶段启停的按钮
  - 仅向外发出业务意图信号（`startFocusRequested` / `startBreakRequested` / `cancelRequested`），不持有业务对象或桌宠窗口指针；收到提醒时自动 `show() + raise() + activateWindow()`
- **角色联动与顶层多接收者装配**（`src/ui/PetWindow` + `src/main.cpp`）：
  - `PetWindow` 共享右键/托盘菜单新增“番茄助手”入口（发出 `openAssistantRequested()`），并提供 `handleAssistantReminder()`：先转告 `PetController::onAssistantReminder()` 维持手势与睡眠优先级，仅在桌宠可见时冒泡（保证隐藏态零重绘），并在托盘支持消息时调用 `QSystemTrayIcon::showMessage()`
  - `src/main.cpp` 作为装配根平级创建 `FocusTimer`、`PetWindow`、`AssistantPanel`，通过 10 条 `QObject::connect` 实现 `breakDue` 与 `breakFinished` 的多接收者广播

### 自动化测试结果（CTest）
- [x] `test_screenbounds` / `test_petcontroller` / `test_preferences` 全量回归 —— **Passed**
- [x] `test_focustimer`（6 组无 GUI 用例）：非法时长与非法阶段拦截、完整专注与手动确认休息周期（含 `1ms` 向上取整边界与按确认时刻计算休息截止时间）、重复检查与跨休眠 3 小时单次结算、手动校时更新剩余时间与越界结算、各活跃阶段 `cancel()` 干净重置、阶段先变再通知与同步重入防覆盖 —— **Passed**
- [x] 干净构建目录完整构建 `[34/34]`（`QtPet.exe` + 4 套测试目标）通过，`ctest` `4/4 (100%)` 通过（总耗时 `0.45s`）

### 实机验收清单
- [x] 通过右键与托盘菜单打开“番茄助手”，短时长（5 秒专注 / 3 秒休息）跑通完整专注 → 等待手动开始休息 → 休息结束闭环，倒计时与按钮状态联动正确
- [x] 隐藏桌宠并关闭面板后番茄照常到期，面板自动弹回前台提醒，桌宠维持隐藏且可从托盘正常恢复
- [x] 三种角色状态送达提醒均符合优先级：`Walking` 立即停步回 `Idle` 并冒泡；`Sleeping` 保持睡眠不吵醒并冒泡；`Held` 拖动中继续流畅跟手并冒泡
- [x] 专注中取消、等待休息时跳过休息、休息中取消均正确回空闲且无误报提醒
- [ ] 备注：本次实测环境 Windows 系统通知总开关关闭，未观察到系统右下角横幅，但独立面板自动前台弹窗与角色气泡联动正常送达；休眠越过截止点单次结算已由 `test_focustimer` 确定性覆盖

### 结论与备忘
- `v0.2` 番茄钟与角色联动里程碑验收通过，可打标签发布；SQLite 持久化待办与一次性定时提醒（`TaskRepository`、`TaskService`、`TaskListModel`、`QLockFile`）按计划进入 `v0.3`。

---

## v0.3 — 待办与持久化提醒

### 测试环境
- **操作系统**：Microsoft Windows 11 家庭中文版（Build 22631）
- **Qt Kit**：Desktop Qt 6.12.0 MSVC2022 64bit（CMake 3.30.5 + Ninja + MSVC 19.42，启用 `Qt6::Sql` 与 `qsqlite.dll`）
- **自动化测试**：Qt Test + CTest（6 套独立无 GUI 测试目标，其中 `test_tasks`、`test_tasklistmodel` 仅链接 `Qt::Core`、`Qt::Sql` 与 `Qt::Test`）

### 已实现范围
- **纯值任务契约与统一错误码**（`src/tasks/taskitem.h`）：
  - 定义 `TaskErrorCode`（含 `InvalidInput`、`NotFound`、`StaleAck`、`DriverUnavailable`、`SchemaTooNew`、`DatabaseLocked`、`StorageError`）、`StorageError` 与 `TaskItem`（`std::optional<qint64>` 精确对应可空 UTC 毫秒列 `due_utc_ms` / `ack_utc_ms`）
- **SQLite 持久化仓储层**（`src/storage/TaskRepository`，零 GUI 依赖，头文件无 `QSql*` 泄露）：
  - 默认持久化至 `QStandardPaths::AppLocalDataLocation/tasks.db`，支持 `:memory:` 与临时文件库路径注入及可配置短锁超时上限（`QSQLITE_BUSY_TIMEOUT` + `PRAGMA busy_timeout` 双保险）
  - 唯一 UUID 命名连接与局部块级作用域释放句柄（`close()` 与失败路径注销连接零警告）
  - 基于 `PRAGMA user_version` 实现 `0 -> 1 -> 2` 两级事务迁移（`v1` 建 `tasks` 主表与约束、`v2` 建 `(done, due_utc_ms)` 联合索引），旧版文件库升级前执行 `VACUUM INTO` 一致快照备份并通过 `PRAGMA quick_check` 验证健康；高版本库返回 `SchemaTooNew` 停止写入
  - 所有读操作按 `(created_utc_ms ASC, id ASC)` 稳定排序；所有写操作使用参数化绑定、显式事务、提交前 `finish()` 与 `numRowsAffected()` 检查，失败统一回滚并返回精准错误分类
- **待办业务与定时提醒中枢**（`src/tasks/TaskService`，零 GUI 依赖）：
  - 标题去首尾空白后按 Unicode 码点（`toUcs4().size()`）校验 1–200 字符并拒绝内嵌 NUL
  - 严守“先校验 → 仓储落盘提交 → 成功后更新缓存并发布 `tasksLoaded` / `taskInserted` / `taskUpdated` / `taskRemoved`”提交顺序；失败保留原缓存且零成功信号
  - 区分“完成”与“确认提醒”；改期或清提醒同一事务重置 `ack_utc_ms` 并清除驻留去重表；`acknowledgeReminder` 校验携带的原提醒时刻 `expectedDueUtcMs`，拦截迟到旧确认返回 `StaleAck`
  - 单低频 `1000ms` 定时器按需启停（无待守候提醒停表省电），一次驻留按 `(id, due_utc_ms)` 去重，启动时汇总离线逾期未确认项
- **Qt Model/View 列表模型与助手面板升级**（`src/ui/TaskListModel` + `src/ui/AssistantPanel`）：
  - `TaskListModel` 继承 `QAbstractListModel`（纯 `Qt::Core`），使用 `Qt::DisplayRole` 展示状态与本地化提醒时刻，提供 `IdRole` / `TitleRole` / `DoneRole` / `HasDueRole` / `DueUtcMsRole` / `IsAcknowledgedRole` / `AckUtcMsRole` / `CreatedUtcMsRole` 自定义角色；精确上报 `dataChanged` 角色列表
  - `AssistantPanel` 新增 `QListView`（禁用原位双击委托编辑）、待确认提醒暖橙色摘要、标题输入框、本地日期时间选择器（提交转 UTC 毫秒）、5 个联动按钮与红字错误区（写失败保留输入草稿；提醒弹窗支持从最小化还原）
- **单实例进程锁与总装配**（`src/main.cpp`）：
  - 在启用服务前于同一用户数据目录长持有 `QLockFile`（`setStaleLockTime(0)`），真实占用弹出“QtPet 已在运行”并正常退出，目录不可写/权限不足单独告警退出
  - 装配层先连通全部信号并显示桌宠后再调用 `taskService.initialize()`，实现待办到期与启动逾期汇总同步通知面板与小黑桌宠

### 自动化测试结果（CTest）
- [x] `test_screenbounds` / `test_petcontroller` / `test_preferences` / `test_focustimer` 全量回归 —— **Passed**
- [x] `test_tasks`（8 组无 GUI 用例 + 10 轮连续压测 10/10 通过）：`:memory:` CRUD 与稳定排序、200 个 Emoji Unicode 码点与 NUL 校验、临时文件库重启持久化、`v1 -> v2` 带 `VACUUM INTO` 备份迁移与坏库迁移失败回滚、`SchemaTooNew` 高版本拒写与只读库写失败保旧值、双连接回滚日志读事务持锁制造 `DatabaseLocked` 回滚且零成功信号、提醒去重/改期清去重与 `StaleAck` 迟到旧确认拦截、启动逾期汇总与去重 —— **Passed**
- [x] `test_tasklistmodel`（挂载 Qt 官方 `QAbstractItemModelTester` + `QSignalSpy`）：乱序插入精准落行、第 0 行防重、仅改标题/完成/确认时精确 `dataChanged` 角色断言、删行与重载、空标题与双连接锁冲突写失败零模型变更与零信号 —— **Passed**
- [x] 干净构建目录完整构建 `[50/50]`（`QtPet.exe` + 6 套测试目标）通过，`ctest` `6/6 (100%)` 通过

### 实机验收清单
- [x] 在助手面板完成待办新建、非法空标题红字拦截且保留草稿、改期、标记完成、确认提醒与删除，列表顺位稳定不跳动
- [x] 到期提醒弹出助手面板、顶部展示待确认摘要且小黑同步冒泡响应；退出并重新启动后待办数据、完成状态与确认状态完整读回
- [x] 留存未确认的过期提醒重启后触发“启动逾期汇总”并主动弹出面板，点击确认提醒后再重启不再重复弹出
- [x] 启动第二个 QtPet 实例时被 `QLockFile` 拦截，弹出“QtPet 已在运行”提示后自动退出，维持单一提醒源
- [ ] 备注：助手面板作为普通非常驻置顶窗口，Windows 11 在其他应用持有前景焦点时遵循系统防抢焦点规则仅还原并高亮任务栏，不强行覆盖其他软件置顶层；提醒弹窗已补齐最小化还原（`showNormal()`）

### 结论与备忘
- `v0.3` 待办与持久化提醒里程碑验收通过，可打标签发布；配置驱动角色包加载器（`CharacterPackLoader`）、第二套角色素材热切换与四组性能测量按计划进入 `v0.4`。

---

## v0.4 — 配置驱动角色包

### 测试环境
- **操作系统**：Microsoft Windows 11 家庭中文版（Build 22631）
- **Qt Kit**：Desktop Qt 6.12.0 MSVC2022 64bit（CMake 3.30.5 + Ninja + MSVC 19.42，启用 `Qt6::Gui` 图像解码支持）
- **自动化测试**：Qt Test + CTest（7 套独立无 GUI 测试目标，其中 `test_characterpack` 使用 `QTEST_GUILESS_MAIN` 仅链接 `Qt::Core`、`Qt::Gui` 与 `Qt::Test`）

### 已实现范围
- **第二套外部 PNG 角色包**（`pets/bocchi/`）：
  - 基于透明 PNG 序列打包外部角色包 `bocchi`（显示名 `波奇酱`）：`idle` 17 帧（`450×260`，10 fps）、`walk` 15 帧（`240×140`，18 fps）、`sleep` 15 帧（`300×409`，12 fps），共 47 帧、累计 RGBA 解码约 `16.53 MiB`（远低于 `128` 帧 / `64 MiB` 预算上限），配置 `manifest.json`（`manifestVersion: 1`、`canvas: 136×136`、`anchor: (68, 130)`、`defaultFacing: "left"`、`allowMirror: true`）
- **配置驱动角色包加载器**（`src/assets/CharacterPackLoader`，脱离窗口可单测）：
  - 内置 `罗小黑`（`:/pet/*.gif`）与外部 PNG 序列统一收敛为 `CharacterPack` 值结构，默认扫描路径按规范路径去重覆盖用户数据目录、可执行文件同级与开发源码上级 `pets/`
  - 逐级路径安全校验：仅允许包根目录内的普通本地 `.png`，拦截 `..` 穿越、盘符/冒号/URL 协议、UNC/绝对路径、相似前缀目录绕过（`pack` vs `pack2`）、符号链接与 Windows NTFS 目录联接（`junction`），任何安全违规整包拒绝
  - 解码前元数据预算检查：通过 `QImageReader::size()` 在解码像素前强制拦截单边 `> 1024px`、整包 `> 128` 帧或累计 RGBA `> 64 MiB`；解码后二次校验真实尺寸与同动作帧尺寸一致性
  - 分级容错与冲突扫描：必需动作 `idle` 异常整包拒绝；可选 `walk`/`sleep` 缺失或含坏帧时整段回退为 `idle` 并输出含具体动作与文件名的诊断告警；`scanPacks()` 轻量扫描并上报同 ID 冲突（含与内置 `xiaohei` 冲突）及损坏 `manifest.json`
- **帧播放器与偏好升级**（`src/animation/FramePlayer` + `src/settings/Preferences`）：
  - `FramePlayer::replaceClips()` 原子替换 `idle/walk/sleep` 帧缓存，支持 `loop` 非循环尾帧停表与 `allowMirror` 镜像开关；`Preferences` 新增 `pet/selectedCharacterId` 持久化（默认与空白均回退 `xiaohei`）
- **热切换、延迟切包与兜底绘制**（`src/ui/PetWindow`）：
  - 共享右键/托盘菜单新增动态刷新的“切换角色”子菜单及异常包诊断入口
  - 先完整校验并解码候选包再原子提交：失败保留旧角色、旧状态与旧偏好并弹窗提示；换包按脚底锚点原地对齐并夹紧到当前屏幕工作区；按 `allowMirror_ && (facingLeft != defaultFacingLeft_)` 决定行走水平镜像；保留 `Sleeping` 与隐藏态（隐藏态换包不弹窗且保持 `FramePlayer` 暂停）；`Held` 拖动期间暂存最新切换请求并在松手后自动切换；极端资产全失效时绘制可见可拖动的占位图形

### 自动化测试结果（CTest）
- [x] `test_screenbounds` / `test_petcontroller` / `test_focustimer` / `test_tasks` / `test_tasklistmodel` 全量回归 —— **Passed**
- [x] `test_preferences`：补充 `selectedCharacterId` 默认值 `"xiaohei"`、`"bocchi"` 读写往返与空白值安全回退断言 —— **Passed**
- [x] `test_characterpack`（8 组无 GUI 用例）：内置 `xiaohei` 加载、仓库实包 `pets/bocchi` 加载、坏 JSON / 未知 `manifestVersion` / 越界锚点拒绝、路径穿越 / 协议 / UNC / 相似前缀 / 真实 Windows `mklink /J` 目录联接拦截、`>1024px` / `>128` 帧 / `>64 MiB` 解码预算拦截、坏 `idle` 拒绝、可选 `walk`/`sleep` 降级回退与告警、`scanPacks` 同 ID 冲突与根目录去重 —— **Passed**
- [x] 干净构建目录完整构建 `[58/58]`（`QtPet.exe` + 7 套测试目标，0 错误、0 警告）通过，`ctest` `7/7 (100%)` 通过（总耗时 `2.41s`）

### 实机验收与资源占用记录
- [x] 右键/托盘“切换角色”在“罗小黑（内置）”与“波奇酱”间热切换流畅，脚底原地对齐、左右漫步朝向与托盘图标/提示同步正确
- [x] 睡眠态与隐藏态切换角色均保持原状态不误唤醒、不误弹窗，重启后准确恢复上次选中的角色包
- [x] 任务管理器实测（Debug 构建常驻进程 `QtPet.exe`）：**CPU `0%`**、**内存 `62.7 MB`**、**磁盘 `0 MB/秒`**、**网络 `0 Mbps`**（Release 发布包资源占用将在 `v1.0` 洁净环境部署时复测归档）
- [x] 排查记录：定位并解决 Qt Creator 下 `NMake Makefiles JOM` 对中文 MSVC `/showIncludes` 头文件依赖缺失导致的 `main.cpp.obj` 增量编译 ABI 错位问题（全量重编后运行稳定；后续推荐使用 `Ninja` 生成器）

### 结论与备忘
- `v0.4` 配置驱动角色包里程碑验收通过，可打标签发布；GitHub Actions Windows 自动构建与测试、`windeployqt --release` 独立打包、洁净 Win11 验证与最终 README / 演示材料按计划进入 `v1.0`。

---

## v1.0 — 正式发布工程化、CI 与便携打包

### 测试环境
- **操作系统**：Microsoft Windows 11 家庭中文版（Build 22631）
- **Qt Kit**：Desktop Qt 6.12.0 MSVC2022 64bit（CMake 3.30.5 + Ninja + MSVC 19.42，Release 模式）
- **CI 环境**：GitHub Actions `windows-2022`（Qt 6.8.3 MSVC 2022 x64 + Ninja + MSVC `/utf-8`）

### 已实现范围
- **跨 Qt 6.5–6.12 编译兼容性加固**：
  - `CMakeLists.txt` 针对 MSVC 启用 `/utf-8`，保证中文 `QStringLiteral` 在中英文区域设置下与 UTF-8 `manifest.json` 完全一致；补齐 `pets/` 安装规则
  - `FramePlayer` 水平镜像兼容 Qt 6.9+ `QImage::flipped()` 与 Qt 6.5–6.8 `QImage::mirrored()`
- **Release 一键构建与便携打包脚本**（`scripts/package_release.ps1`）：
  - 自动定位 Qt6 与 Visual Studio 2022 `vcvars64.bat`，完成干净 Release 编译、全套 CTest 运行、`windeployqt --release` 依赖收集、随包 `pets/bocchi` 复制、关键 DLL/插件完整性断言与 `.zip` 归档
- **GitHub Actions Windows 持续集成**（`.github/workflows/ci.yml`）：
  - 覆盖 `push`（`main` 及 `v*` 标签）与 `pull_request`，自动执行 Release 构建、7 套 CTest 与便携压缩包产物上传
- **开源工程文档与许可**（`README.md`、`LICENSE`）：
  - 补充工程风 `README.md`（CI/环境徽章、Mermaid 分层架构图、关键工程决策、快速构建与打包命令、7 套测试清单、外部角色包协议、限制与非目标，以及明确的源代码 MIT 许可与网络角色素材版权/侵删声明）

### 自动化测试与打包验证结果
- [x] Release 模式干净构建 `[58/58]`（0 错误、0 警告），`ctest --output-on-failure -V` **`7/7 (100%)` 通过**（总耗时 `1.45s`）
- [x] `scripts/package_release.ps1 -Version v1.0` 生成便携目录 `dist/QtPet-v1.0-win64/`（`35.02 MB`）与压缩包 `dist/QtPet-v1.0-win64.zip`（`15.72 MB`）
- [x] `dumpbin /dependents` 核验 `QtPet.exe`、`imageformats/qgif.dll` 与 `sqldrivers/qsqlite.dll` 均无任何 Debug 运行库（`*d.dll`）残留，关键插件 `platforms/qwindows.dll`、`imageformats/qgif.dll`、`sqldrivers/qsqlite.dll`、`styles/qmodernwindowsstyle.dll` 与 `pets/bocchi/manifest.json` 齐全
- [x] 剥离 `PATH` 中的 Qt 路径（仅保留 `C:\Windows\System32;C:\Windows`）实机运行 `dist/QtPet-v1.0-win64/QtPet.exe` 验收通过：
  - 进程已加载模块核验：`QtInstallLeakCount = 0`（零依赖本机 `E:\Qt`），全部模块自便携目录加载（`Qt6Core.dll`、`Qt6Gui.dll`、`Qt6Widgets.dll`、`Qt6Sql.dll`、`qwindows.dll`、`qmodernwindowsstyle.dll`、`qgif.dll`、`qsqlite.dll`）
  - 启动及常驻 5 秒累计 CPU `0.06 s`，私有提交内存 `72.7 MB`（含角色帧与水平镜像预缓存），功能完整（罗小黑、波奇酱热切、番茄助手与 SQLite 待办均正常）
- [x] GitHub Actions `Windows CI`（`windows-2022` + Qt 6.8.3 MSVC 2022 x64）首跑全绿通过（Run `#52077667129`）：Release 构建、7 套 CTest 与便携压缩包产物上传全部 `success`

### 结论与备忘
- **`v1.0` 正式版本全部里程碑（`v0.0.1` → `v0.0.2` → `v0.1` → `v0.2` → `v0.3` → `v0.4` → `v1.0`）验收完成，正式打标签发布。**
