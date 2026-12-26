# neon-ra2

基于 [ra2new](https://github.com/MiaoGua/ra2new) 与《命令与征服：红色警戒 2 – 尤里的复仇》（`gamemd.exe` 1.001）完整反编译源码独立演进的**超大规模 4K 现代化 C++20 多线程引擎与原版心灵终结 3.3.6 解压即用加速/修复插件**。

本项目以 [ra2-decomp](https://github.com/gibbo101/ra2-decomp) 100% 字节级匹配的反编译代码树为基座：所有现代化改造均隔离在 `#ifdef RA2_MODERN_BUILD` 条件编译分支内，而 `#else` 分支完整保留原版零售二进制语义与类内存布局（`sizeof` / 虚表 / 字段偏移严格对齐）。

---

## 核心特性

### 1. 原生 x64 / x86 C++20 现代工具链构建
- 支持 **MSVC（Visual Studio 2022 / 2026）+ CMake + Ninja** 直接编译原生 **64 位（x64）** 与 **32 位（x86）** `gamemd.exe`，默认纯 C++20 构建无需依赖 32 位旧版 MASM 或 VC6。
- 默认启用 `/LARGEADDRESSAWARE`，x64 原生构建彻底解除 32 位地址空间上限。
- 若存在 `orig/gamemd.exe`，构建脚本自动提取原版窗口图标与指针资源；若不存在，则自动生成合法占位资源以保证独立编译通过。

### 2. D3D11 / DXGI Flip-Model 呈现器与 144–240 FPS 插值渲染
- **现代显示后端**（`src/present_dxgi.cpp`、`src/gpu_render.cpp`）：使用 DXGI Flip-Model 交换链与 D3D11 HLSL 着色器完成 RGB565 表面零拷贝绑定上传与硬件光标局部合成，失败时自动无感回退至 GDI。
- **高刷子帧姿态插值**（`src/mt_interp.cpp`）：在传统模拟逻辑帧之间对单位坐标、朝向、炮塔旋转及弹体轨迹进行平滑插值，支持 `144–240+ FPS` 画面输出。
- **高回报率鼠标防饿死消息泵**（`src/msgloop.cpp`、`src/winstub.cpp`、`src/wwmous.cpp`）：针对 `1,000–8,000 Hz` 现代电竞鼠标实现严格保序的连续 `WM_MOUSEMOVE` 合并、单次调用时间片/消息数双上限控制，并将战术帧循环中的光标重绘与 Win32 `WM_PAINT` 解耦，彻底消除移动鼠标导致的帧循环与主线程饥饿卡死。

### 3. 独立异步模拟线程（`AsyncSimThread`）与双线程池（`MTRuntime`）
- **逻辑与 UI 解耦**（`src/mt_async_sim.cpp`、`src/mt_runtime.cpp`）：模拟主循环（`Logic.AI()`）运行在专用 `SimThread` + `SimPool` 工作线程池上；主线程（Thread 0）与独立的 `RenderPool` 在模拟帧执行期间持续响应键盘/鼠标输入、平滑卷屏、框选预览与异步快照重放（Option A+ / Option B 双缓冲回退），即使在 **4K 2000v2000** 超大规模交战下界面依然保持高帧率丝滑响应。
- **确定性主线程检查点与输入对账**：世界锚定的框选/点击/滚轮队列在帧屏障处与实时镜头位移精确对账，跨线程 UI/音频调用通过协作式检查点安全执行。

### 4. 超大规模战场优化（`SmoothScale`）
- **流场宏观导航 + 配额预算寻路队列 + 分层波前 A\***（`src/mt_flowfield.cpp`、`src/mt_pathfind.cpp`）：反向 Dijkstra 共享流场（`MTFlowField`）配合每帧配额预算队列（`MTPathQueue`）与多线程波前寻路，消除数千单位同时拥堵寻路时的单帧尖峰。
- **多线程空间分桶索敌**（`src/mt_combat.cpp`）：按阵营与 4×4 空间网格分桶并行预筛地面威胁目标，支持扩展至 **128 阵营**（`EnableExtendedHouses`）位集同盟关系与燃料计量沙盒扩展 C ABI（`src/ra2_ext_host.cpp`）。
- **4,096 槽体素姿态缓存与并行地表/迷雾准备**（`src/mt_render.cpp`）：缓存 VXL 体素渲染姿态切片并并行化地面图层、表面位块拷贝与视野揭开计算。
- **每对象独立确定性随机数与深度空闲休眠**（`src/mt_world_opt.cpp`）：基于 `SplitMix64` 的每对象回合 RNG、深度 Idle Sleep 与共享弹体动画索引，大幅降低静止或待机单位的每帧轮询开销。

### 5. Ares 3.0 / Phobos / 心灵终结（Mental Omega 3.3.6）即装即用插件（`RA2ModernMT.dll`）
- x86 构建生成独立的 Syringe 插件 **`RA2ModernMT.dll` v1.8.7**（静态 `/MT`），适用于依赖原版 32 位 `gamemd.exe` 地址的 Mod。插件共 **75 个钩子**，选址避开 Ares 3.0、Phobos 和 MOTrainer 的钩子，钩子覆盖的原版指令不含相对调用或分支。
- **解压即用**。直接将 `RA2ModernMT.dll`、`RA2ModernMT.dll.inj` 与可选的 `RA2ModernMT.ini` 解压到**原版心灵终结根目录**即可通过 `MentalOmegaClient.exe` 自动加载，无需修改 `RA2MO.ini` 或 `ddraw.ini`。默认启用的 `EnableAutoMultiCore=true` 会解除 `cnc-ddraw` 单核锁并开启 1 ms Windows 高精度定时器。
- **通用 Syringe 跳板优化**（`EnableFastSyringeHooks=true`）默认开启。插件识别标准 Syringe 跳板链，按原顺序调用钩子，用普通指令保存寄存器和捕获算术标志，避开 `PUSHAD`、`PUSHFD`、`POPFD` 和 `POPAD` 的微码开销。对于始终跳转到固定地址的钩子，插件直接跳到目标地址，省去跳板调用。
- **已内置性能优化与原版顽疾修复**（均可在 `RA2ModernMT.ini` 中独立开关，原生 `neon-ra2` 引擎亦同步修复）：
  - **29 种 16 位 SSE2 位块传输器**（`EnableFastBlitters`）覆盖 `Bit_Blit`（`0x437878`）的 10 种模式和 `RLE_Blit`（`0x437D8F`）的 19 种模式。支持着色精灵、体素阴影、写入 Z 缓冲的建筑，以及 25%、50%、75% 半透明特效。每张图只选择一次传输器，深度或透明度缓冲区回绕时按像素处理。
  - **SSE2 光照贴图加速**（`EnableFastAlphaShapes`）在 Ares 的三个钩子之后接入 `AlphaShapeClass::Draw_All`（`0x421579`）。每次处理 8 个像素，按原版规则计算 `min(255, 像素值 × 透明度 / 127)` 并向下取整。连续 8 个像素值均为 127 时跳过该组 A 缓冲区读写，缓冲区回绕时逐像素处理。
  - **4K 大部队并行绘制**（`EnableParallelBlitQueue`）在已锁定的 16 位合成表面上收集绘制命令。8 核配置最多同时调度 16 条水平带，每条带内按原顺序绘制单位、阴影和特效。命令不足 24 条、覆盖高度不足 64 行或深度数据可能跨带冲突时串行执行。
  - **按目标表面刷新队列**。`ParallelBlitQueue` 记录当前 `CompositeSurface` 及其像素地址范围。图层切换时仍会刷新队列。填充、画线和位块传输仅在涉及当前目标时提前刷新，体素坦克在独立的 8 位 `LogicalSurface` 上清空临时区域和绘图时可保留合成队列。
  - **小矩形填充加速**（`EnableSyringeSurfaceFill`）在 `XSurface::Fill_Rect` 中对未达到并行阈值的矩形逐行填充。8 位表面使用 `memset`，16 位表面使用 SSE2，保留每行末尾的填充字节。
  - **半透明特效叠层限制**（`EnableFxOverdrawDedup`）在并行绘制队列生效时，对同一帧内起点落在同一 4×4 像素区块、源图和调色表相同的半透明 RLE 特效，最多绘制 6 层。第 7 层起跳过绘制可能改变最终颜色。需要逐像素保留所有叠层时可设为 `false`。
  - **激光与拖尾加速**（`EnableFastLasers`）在 `DrawRGBMultiplyingLine`（`0x4BDF00`）中仅当绘图表面与队列目标相同时先刷新队列，随后在已锁定的 16 位表面上直接写入裁剪后的线段与高光溢出像素，适用于 `IsLaser` 武器、Phobos `LaserTrail` 与电弧/辐射光束。
  - **雷达脏格去重**（`EnableFastRadar`）通过 512×512 的代次表以 O(1) 时间识别重复格子。雷达切换或列表缩短时重新标记已有格子，容量不足或坐标越界时交由原版处理。
  - 以上渲染优化默认开启，均受 `EnableMultithreadedRender` 控制。关闭 `EnableFastBlitters` 也会关闭并行绘制队列与半透明特效叠层限制。
  - **卷屏缓冲区清理**（`EnableFastBufferClear`）使用 SSE2 每次填充 8 个 16 位 Z 或 A 缓冲区元素。单次填充达到 65,536 个元素时可由渲染线程池并行处理。体素姿态缓存每次可跳过 16 个连续透明像素。
  - **脏矩形登记加速**（`EnableFastDirtyArea`）在 `Tactical::Register_Dirty_Area` 中先用包围盒排除不相交的区域，保留原版矩形合并与迷雾刷新规则。空间不足时由原版代码扩容。
  - **地面索敌**按阵营共享每帧的 32×32 空间位图与区域缓存（`EnableGroundFrameCache`）。警戒螺旋扫描（`EnableGroundSpiralFast`）先通过空间位图跳过无目标区域并按包围盒过滤，配合 4×4 区块共享的前四名候选目标缓存（`EnableGroundTileCache`）大幅降低索敌开销。
  - **常规寻路加速**（`EnableFastRegularPath=true`）默认开启。在 `AStarClass::Find_Path_Regular`（`0x429A90`）中，插件在检查通行条件前跳过已访问的格子，用二叉最小堆直接存放分数和节点下标。插件使用原版快速平方根表（`0x008650BC`）和 4096 项查找表计算启发值，结果与原版逐位一致。平地移动成本直接计算，无需调用额外函数。每次寻路用代次标记缓存平地上的 `MOVE_NO` 结果，避免在同一高度重复检查同一格。
  - **按阵营轮转寻路**（`EnableSmoothPathBudget=false`）默认关闭，开启后仅在单人任务和遭遇战中生效。默认每帧预算为 4 ms（`SmoothPathBudgetUs=4000`），最低配额为 12 次（`SmoothPathMinQuota=12`）。插件按上一帧的活跃阵营数均分预算和配额，每个阵营的配额至少为 4 次。各阵营根据自身寻路耗时独立调整轮转步长。没有路径的单位（`PathDelay1`）步长为 1–4 帧，被移动单位挡住的单位（`PathDelay2`）为 1–12 帧，新指令和刚出厂单位的首次寻路步长最多为 2 帧。
  - **寻路顺序公平性**。同一步长下，单位地址的哈希值和当前帧号决定下次寻路时机，调度与 `Logic[]` 下标和遍历顺序无关，地图上半区和下半区的单位享有相同机会。玩家与 AI 遵循相同规则。步长为 1 时，若本帧寻路次数达到阵营配额且耗时达到预算的两倍，后续请求也会开始轮转。已获准寻路的单位在同一帧内可立即重试。
  - **分层寻路加速**（`EnableFastHierPath=true`）在 `AStarClass::Find_Path_Hierarchical`（`0x42C290`）中用二叉最小堆直接存放分数和节点下标。三级 `HierPathCache` 分别按地图拓扑版本缓存寻路结果，子区域连接变化、寻路器重置或帧号回退时缓存失效。需要规避威胁时逐次计算，遇到禁用边时交由原版寻路。
  - **长路线复用**（`EnableLongRouteCache=true`）仅在单人任务和遭遇战中启用 Carbon B+ M1。插件从 `FootClass::Basic_Path` 的 512 步平滑路径缓冲区保留最多 511 个方向，每次复用前用 `Can_Enter_Cell` 逐格验证接下来的最多 23 步。地图拓扑变化、读档导致帧号回退、单位 `UniqueID` 或目标变化时，旧路线失效。若前方 32 步内无法唯一定位当前格、途经桥梁或验证失败，插件会丢弃路线并恢复原版寻路。
  - **SSE2 指针查找**（`EnableFastVectorFind`）默认随 `EnableMultithreadedCombat` 开启。`DynamicVectorClass<AbstractClass *>::ID`（`0x4E0550`）每次比较 8 个指针，末尾不足 8 个时逐个比较。返回首个匹配项的下标，未找到时返回 `-1`。
  - **动画解绑加速**（`EnableDetachAnimFast`）由 `MTDetachAnimFast`（`0x725A2E`）独立串行扫描 `AnimPtrTracker`，提前 4 项预取动画数据，用 SSE2 检查建筑的动画槽，并检查其余动画引用。跳过未引用目标动画的建筑，仅在调用 `Detach` 后重新读取列表长度和存储地址。
  - **对象解绑并行预筛**（`EnableDetachObjectFast`）依赖 `EnableSyringeDetachBulletFast`。`ObjectPtrTracker` 达到 2,048 项时可由多个工作线程并行预筛。主线程按原顺序调用 `Detach`，列表长度或存储地址变化时恢复串行筛选。
    - 从 v1.8.7 起，`ObjectNeedsDetach` 也会检查 `MindControlledBy`（`0x2C0`）和 `SlaveOwner`（`0x2DC`）。当心灵控制者失效时，预筛会保留受控单位的 `Detach` 回调，让 Ares 的 `ResetMindControl` 钩子（`0x707B09`）和 Phobos 清理心灵控制关系。
  - **与 `MOTrainer.dll` 兼容的对象预筛**始终保留弹体的 `BulletClass::Detach` 回调，让 `MOTrainer.dll` 在 `0x4684F7` 处理失效的导弹指针。`ParticleSystemClass` 快速解绑优先通知来源对象，来源为空时只通知持有该粒子系统的单位或建筑。
  - 2,048 槽单位与弹体体素姿态缓存、并行 `DSurface`/`XSurface` 位块传输与填充、离地判断加速（`MTInfantryDrawFast`）、高密度子母弹/冲击波渲染与对象解绑加速。
  - **突破大部队操作与框选上限**：解除 `OutList`（128）每帧指令丢弃上限与 `Tactical::SelectableObjects`（500 → 32,768）同屏框选上限（`EnableUnlimitedControl` / `EnableUnlimitedSelect`）。
  - **修复 `Arcing=yes` 低打高落点偏移**：移除原版 `height > 0` 硬编码 45° 与离散欧拉下坠误差，低打高自动补足初速并从高台上方落弹（`EnableArcingFix`）。
  - **修复高速步兵 / 机甲原地抽搐鬼畜**：动态扩展到达阈值并夹紧单帧步长，彻底消除高速步兵/机甲跨越子格点来回振荡（`EnableFastWalkFix`）。
  - **修复威胁值更新越界**（`EnableThreatBoundsFix=true`）在 `HouseClass::Adjust_Threat`（`0x4FA307`）中跳过越界的区域下标，防止写入 `Regions[-1]` 时覆盖 `HouseClass::AIGeneral`，导致游戏在 `0x4F855D` 处崩溃。
  - **`EnableHuntRetentionFix=true`**（默认开启）在单人战役和遭遇战中修复任务丢失问题。此修复不会拆队、移动站岗单位或干预战役小队脚本、触发器和玩家的正常指令。
    - 连续还击时，`FootClass::Override_Mission`（`0x4D8F45`）会保留首次还击前挂起的任务，避免覆盖 `SuspendedMission`。
    - 对于无编队且无触发标签的猎杀（`MISSION_HUNT`）单位，若没有新指令排队，`FootClass::Is_Docked_For_Repair`（`0x4DB9B0`）和 `UnitClass::Enter_Idle_Mode`（`0x738CFA`）会保留猎杀任务，避免单位意外退回警戒（`Guard`）。
    - 从 v1.8.6 起，`MTTechnoGuardKeepHunt`（`0x70F86B`）也由此开关控制。单位受击触发 `TechnoClass::Guard()` 时，插件会保留当前的 `MISSION_HUNT`，或恢复因攻击（`Attack`）而挂起的猎杀任务。此钩子仅对无编队、无触发标签且没有排队指令的地面车辆（`Unit`）和步兵（`Infantry`）生效，跳过受心灵控制的单位、奴隶、乘客和处于 `InLimbo` 状态的单位。
  - **`EnableAIUnstuckFix=false`**（默认关闭）控制 AI 小队和单个单位的激进脱困行为。即使手动开启，也仅在单机遭遇战（`Session.Type == 5`）中生效，单人战役与联机永久禁用。
    - `MTTeamAIUnstuck` 可让长期等不到补员的小队出发，疏通堵在狭窄通道的小队，将阻碍行军的掉队成员移出小队并下达猎杀指令，或在进攻停滞时清除射程外的目标。
    - `MTDriveAIUnstuck` 处理车辆达到扫描上限后停滞的问题。`SweepStuckAIFoot` 每 30 个逻辑帧检查一次 AI 地面作战单位，让长期受阻的单位分散或清除目标，也会让无小队、无目标且无移动目的地的长期警戒单位转入猎杀。
    - `MTBasicPathKeepHunt` 在 `FootClass::Basic_Path`（`0x4D4156`）寻路失败时保留猎杀任务。

---

## 快速编译与测试

### 环境要求
- Windows 10 / 11（64 位）
- Visual Studio 2022 或 Visual Studio 2026（含 C++ 桌面开发工作负载、MSVC `cl.exe`、CMake 3.24+、Ninja）
- Python 3.9+
- 正版《红色警戒 2：尤里的复仇》1.001 游戏资源文件（编译期无需游戏资源；运行游戏需将编译产物放入游戏目录，或可选将原版 `gamemd.exe` 置于 `orig/gamemd.exe` 以提取原版图标/光标）

### 编译原生 x64 版本（推荐独立运行与大规模战役/遭遇战测试）

在已加载 MSVC x64 环境的终端（或通过 `vcvars64.bat`）中执行：

```powershell
cmake --preset x64-release
cmake --build --preset x64-release
ctest --test-dir build/modern-x64-release --output-on-failure
```

产出文件：`build/modern-x64-release/gamemd.exe`。

### 编译 x86 版本与 `RA2ModernMT.dll`（用于 Syringe / Ares / Phobos / 心灵终结）

在已加载 MSVC x86 环境的终端（或通过 `vcvars32.bat`）中执行：

```powershell
cmake --preset x86-release
cmake --build --preset x86-release
ctest --test-dir build/modern-x86-release --output-on-failure
```

产出文件：
- `build/modern-x86-release/gamemd.exe`（现代 C++20 32 位主程序）
- `build/modern-x86-release/RA2ModernMT.dll`（原版 1.001 + Syringe 兼容多线程插件）

---

## 配置说明（`RA2MD.INI` / `RA2MO.INI`）

在游戏目录的 `RA2MD.INI`（心灵终结为 `RA2MO.INI`）中添加或调整 `[MultiThreading]` 段即可控制所有多线程与高刷特性（所有选项默认均已开启最优值）：

```ini
[Video]
ScreenWidth=3840
ScreenHeight=2160

[MultiThreading]
; 0 = 自动按 CPU 硬件线程数分配模拟与渲染线程池
WorkerThreads=0
RenderWorkerThreads=0

; 独立异步模拟线程 + 高刷插值呈现（原生现代 gamemd.exe）
EnableAsyncSim=true
EnableRenderInterpolation=true
MaxRenderFPS=144
EnableGpuRender=true

; 并行子系统开关
EnableMultithreadedRender=true
EnableMultithreadedPathfinding=true
EnableMultithreadedCombat=true
EnableParallelSight=true
EnableIdleSleep=true

; 超大规模战场平滑缩放模式（单机默认开启；联机/录像回放自动门控保证确定性）
SmoothScaleMode=true
SmoothPathQuota=256
SmoothJamMaxNodes=4096
SmoothFlowField=true
EnableTurnRNG=true
EnableDeepIdleSleep=true
AllowMultiplayerSmoothScale=false

; 128 阵营扩展与沙盒扩展燃料预算
EnableExtendedHouses=true
ExtensionFuelBudget=100000
```

常用环境变量覆盖（便于基准测试与脚本启动）：
- `RA2_WORKER_THREADS`、`RA2_RENDER_WORKERS`、`RA2_MAX_RENDER_FPS`
- `RA2_ASYNC_SIM=0|1`、`RA2_SMOOTH_SCALE=0|1`、`RA2_STRICT_RETAIL=1`

---

## 在原版心灵终结（Mental Omega 3.3.6）中解压即用

1. 从 [Releases](https://github.com/MiaoGua/neon-ra2/releases) 下载 **`RA2ModernMT-MentalOmega.zip`**，或在本地运行 `.\package-mo-release.ps1` 自动构建并打包。
2. 将压缩包内的文件（`RA2ModernMT.dll`、`RA2ModernMT.dll.inj`、`RA2ModernMT.ini`）**直接解压到原版心灵终结根目录**（与 `Syringe.exe`、`Ares.dll`、`gamemd.exe` 同级）。
3. 直接双击 `MentalOmegaClient.exe` 启动游戏即可生效：
   - 无需覆盖或修改原有的 `RA2MO.ini`、`ddraw.ini`、`Ares.dll` 或任何 `.mix` 文件（不触发客户端文件校验，删除上述 3 个文件即可无痕卸载）。
   - 插件会在启动后自动解除 `cnc-ddraw` 的单核亲和性锁定（`EnableAutoMultiCore=true`）；如需解锁高于 60 FPS 的帧率上限，可按需在 `ddraw.ini` 中调高 `maxfps`。
   - 所有子系统开关均可在 `RA2ModernMT.ini` 中单独关闭，启动后可在 `syringe.log` 中确认 `Recognized DLL: "RA2ModernMT.dll"` 握手成功。

---

## 目录结构

- `src/`、`include/`：完整引擎与现代多线程子系统源码（`mt_runtime`、`mt_async_sim`、`mt_render`、`mt_interp`、`mt_pathfind`、`mt_flowfield`、`mt_combat`、`mt_world_opt`、`present_dxgi`、`gpu_render`、`ra2_ext_host`）。
- `plugins/syringe/`：原版 1.001 + Ares / Phobos 兼容的 `RA2ModernMT.dll` Syringe 插件实现。
- `tests/`：多线程确定性、异步模拟/高频输入风暴、流场寻路、空间索敌、渲染插值、DXGI 呈现器、Syringe 插件 ABI 及 ASM 差分测试套件（11+ 项 CTest 测试目标）。
- `cmake/`：构建输入与资源准备脚本。
- `tools/`、`data/`、`docs/`：上游字节级反编译校验工具（`check.py`、`checkall.py`、`exelink`）、符号映射表与提交安全守卫（`tools/hooks/guard.sh`）。

---

## 需自备正版游戏资源（You need your own copy of the game）

本仓库**仅包含源代码与构建工具**，不包含也不会分发任何受版权保护的原版游戏二进制文件、`.mix` 资源包、美术、音频、地图或文本资产。编译后的程序需要配合你合法拥有的《命令与征服：红色警戒 2》及《尤里的复仇》（如 Steam / EA App 版本）安装目录方可运行。

## 非 EA 官方项目（Not affiliated with EA）

本项目为独立的非官方技术项目，与 Electronic Arts Inc.（艺电）无任何隶属、授权或支持关系。*Command & Conquer*、*Red Alert* 与 *Yuri's Revenge* 均为 Electronic Arts Inc. 的商标。

## 上游致谢（Upstream Credits）

本项目的完整反编译基座源自 [ra2-decomp](https://github.com/gibbo101/ra2-decomp) 及其贡献者与上游社区成果：
- [gibbo101/ra2-decomp](https://github.com/gibbo101/ra2-decomp) 维护者及贡献者：[dk8827](https://github.com/dk8827)、[meastes](https://github.com/meastes)（[meastes/redalert2-decomp](https://github.com/meastes/redalert2-decomp)）、[r-melvin](https://github.com/r-melvin)（[r-melvin/gagarin](https://github.com/r-melvin/gagarin) / `tools/exelink/`）、[mischa85](https://github.com/mischa85)（[mischa85/RedAlert2](https://github.com/mischa85/RedAlert2)）、[RobinDigitalPro](https://github.com/RobinDigitalPro)（[RobinDigitalPro/ra2-1001-decomp](https://github.com/RobinDigitalPro/ra2-1001-decomp)）。
- [OpenTS](https://github.com/OpenTS-Developers)、[YRpp](https://github.com/Phobos-developers/YRpp)（仅作名称与布局参考）以及 [Byte Tactics](https://github.com/HectorBailey/byte-tactics) 工具链。

## 许可证（Licence）

- **MiaoGua 原创文档及独立测试**适用 [MITNC-1.1](LICENSE.MITNC)（MIT + No Capture）。在共同撰写的文档中，仅涵盖 MiaoGua 有权单独授权的原创部分。5 个适用该许可的 Python 测试列在 [LICENSE](LICENSE) 中。
- **引擎与游戏源码**（`src/`、`include/`、`plugins/`）：遵循 **GNU GPL v3 或更高版本**（详见 `COPYING.md`）。部分源码派生自 Electronic Arts 依据 GPL 发布的开源代码（Command & Conquer、Red Alert、Renegade、Generals）及 [OpenTS](https://github.com/OpenTS-Developers)，适用 `COPYING.md` 末尾所列的 EA GPL 第 7 条附加条款。
- **上游文档、工具和数据**沿用 [MIT 许可证](LICENSE)。另有许可声明的文件及第三方材料按各自条款使用。已发布版本的授权保持不变。
