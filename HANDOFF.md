# 《勇者之路》Nintendo Switch 移植版（hero-road-switch）项目交接文档

> 最后更新：2026-12-05  
> 工程目录：`D:\WorkSpace\switch-wsl\projects\hero-road-switch`  
> 发行标识：Title ID `0100f0e0d0c0c000` / 标题 `勇者之路` / 发行商 `无言独上西楼` / Version `0.0.1`

---

## 1. 项目概述与当前状态

本项目是 2D 横版动作 RPG《勇者之路》基于 **C++17 + SDL2** 的 Nintendo Switch（Horizon OS）与 PC 跨平台原生移植工程，已从原工程迁移至 `switch-wsl` 工具链体系中统一编译、打包和校验。

### 当前已完成状态
- **Switch 编译与 NSP 打包**：通过 `build_switch.py` 生成 `NRO` / `NSO` / `NPDM` / 签名 `NSP`，并经 `hactool` 验证 `Program / Control / Meta` 三枚 NCA 完整。
- **核心模拟与单元测试**：PC 端 CMake + MinGW64 编译通过，`ctest`（`core_replay_collision_combat`、`source_level_timing_replay`）100% 通过。
- **Switch 真机兼容性与控制体系**：
  - 修复真机启动/进村崩溃与退出卡死（`sdmc:` 复用挂载、`ResourceStore::closePack()` 顺序、`fsdevUnmountDevice` 延迟至 `__appExit`）。
  - 修正 Switch 原生控制器 A/B/X/Y 反转，补全左摇杆菜单步进、`swkbd` 系统软键盘输入、全局触屏（`SDL_FINGER*`）及选角/地图/装备/宠物界面的手柄闭环控制。
  - **自由按键映射系统**：`game/input_mapping.hpp`（15 项动作键盘 + 手柄/ZL/ZR 绑定），并在界面内按当前活跃设备（手柄/键盘）优先呈现对应页签。
- **`+` 键全局系统设置**：`game/settings.hpp` + `sdl_main.cpp` 中的 `SettingsUiState`，支持任何阶段（主菜单/选角/局内）按 `+`（PC 可按 `F1` / `F10`）进入设置页，默认语言为简体中文并支持切换英文。
- **多账号 SD 卡压缩存档与映射表**：
  - `game/save_compress.hpp`：4KB 窗口 `HRLZ`（LZSS / Raw 自动回退 + FNV-1a 校验）。
  - `game/save_repository.hpp`：`accounts.map`（`YONGZHE_MAP_V1`）映射表管理账号、SD 卡子目录、槽位路径与压缩体积元信息，使用 `.tmp/.bak` 原子替换与 `fsdevCommitDevice("sdmc")` 落盘，可从设置页直接进入管理。
- **多人联机（M1 本地双人 + M2 传输层/帧同步 + M3 局域网）**：
  - **M1 本地双人**：`SourceScene` 支持第二主角（`hero2_` + `growth2_`），`tickCoop(PlayerInputs)` 同帧驱动两位玩家；单人 `stateHash()` 保持逐字节不变（7200 tick 金样本回归通过）；主菜单“双人游戏”子菜单已接通本地双人开局。
  - **M2 传输抽象与帧同步**：`game/net_transport.hpp`（`INetTransport` / `LoopbackTransport`，带丢包/延迟/抖动的确定性链路）、`platform/net_udp.hpp`（Windows Winsock2 / POSIX / Switch libnx bsd）、`game/net_session`（输入延迟确定性帧同步 + 回滚快照 + 哈希校验）、`game/snapshot_io.hpp`（`SourceScene` 完整状态序列化）。CTest 覆盖 10% 丢包 + 抖动链路下两端收敛到同一 `coopStateHash()`。
  - **M3 局域网联机**：`game/net_lan`（HRMP/1 之上的 LAN 编排层）：UDP 24024 广播发现、两阶段握手（JOIN_ACK → START_GAME，START_GAME 每 500ms 重发直至收到对端输入）、输入包冗余窗口、每 24 tick 权威哈希校验、每 96 tick（及每 2 秒兜底）完整快照下发与客机按需采纳、快照按 1200 字节分片重组。菜单新增“局域网：创建房间 / 查找房间”，PC 两端 `--lan-host PORT` / `--lan-client HOST PORT` 已实测 6000 帧同 tick 同哈希且零重同步。
  - **M4 互联网房间码与中继**：`game/net_rooms`（6 位房间码与信令消息编解码）、`game/net_relay`（`RelayPunch` NAT 打洞状态机 + `RelayTransport` 直连/中继双路径传输层）、`game/net_relay_server`（`RelayServerCore` 房间撮合：登记→房间码、解析→双方公网端点、RelayForward 按角色转发，TTL 过期清理）、`tools/relay_server.cpp`（独立 `relay_server` 中继服务器，`--port`/`--ttl`）。互联网模式（`lanMode` 3/4）把 LAN 编排层原样跑在 `RelayTransport` 上，菜单新增“互联网：创建房间 / 输入房间码加入”，Switch 端用系统软键盘输入房间码。PC 双进程 `--net-host SERVER`/`--net-client SERVER CODE` 已实测 6000 tick 两端同 tick、同 `coopStateHash`、零重同步（直连与中继路径均验证）。修复了客机晚建会话时开局输入被丢导致的死锁（会话前缓冲输入/快照，`sendSnapshotNow` 补发输入历史）。

---

## 2. 目录与核心模块结构

```text
D:\WorkSpace\switch-wsl\projects\hero-road-switch\
├── CMakeLists.txt                # PC 桌面端（MinGW64 + SDL2）与单元测试构建配置
├── Makefile                      # Switch 端（devkitA64 + libnx + SDL2）ELF/NRO/NSO/NPDM 构建
├── build_switch.py               # Switch 全流程一键打包与 hactool 三 NCA 校验脚本
├── HANDOFF.md                    # 本文档（项目交接文档）
├── docs/
│   └── multiplayer-architecture.md  # 多人联机架构设计文档（本地双人 / LAN / 互联网 HRMP/1）
├── engine/
│   ├── fixed_clock.hpp           # 24Hz 固定逻辑步长时钟
│   └── pause_state.hpp           # 聚焦与手动暂停状态
├── game/
│   ├── battle.hpp / .cpp         # 战斗核心状态机与重放哈希（stateHash）
│   ├── level.hpp / .cpp          # 关卡脚本解析
│   ├── level1_waves.hpp / level_data.hpp / map_progress.hpp / progress.hpp
│   ├── village.hpp               # 村落交互（宠物/强化/装备/大地图）
│   ├── entry_menu.hpp / role_selection.hpp
│   ├── equipment.hpp / pets.hpp / pet_battle.hpp / tip_frames.hpp / word_frames.hpp / light_frames.hpp
│   ├── source_scene.hpp / .cpp   # 场景对象、角色移动、战斗碰撞与持久化对接
│   ├── save_game.hpp             # 核心存档结构 SaveGame 及基础序列化
│   ├── save_compress.hpp         # HRLZ 存档无损压缩容器（LZSS + Raw fallback + FNV-1a）
│   ├── save_repository.hpp       # 多账号映射表 AccountMappingTable 与 SD 仓储 SaveRepository
│   ├── input_mapping.hpp         # 15 动作键盘+手柄/ZL/ZR 映射表与 .keymap 持久化
│   └── settings.hpp              # AppLanguage（默认 ZhCn）与 .settings 持久化
│   ├── net_protocol.hpp / .cpp   # HRMP/1 线上协议：20 字节包头、CRC32、INPUT_BUNDLE 编解码
│   ├── net_transport.hpp / .cpp  # INetTransport 抽象 + LoopbackTransport（丢包/延迟/抖动确定性链路）
│   ├── net_session.hpp / .cpp    # 输入延迟确定性帧同步、回滚快照、权威哈希校验
│   ├── net_lan.hpp / .cpp        # 局域网编排：广播发现、JOIN/START 握手、输入冗余、哈希校验、快照分片
│   ├── net_rooms.hpp / .cpp      # 6 位房间码与信令消息（REGISTER/RESOLVE/PUNCH/RELAY_FORWARD 等）编解码
│   ├── net_relay.hpp / .cpp      # RelayPunch NAT 打洞状态机 + RelayTransport 直连/中继双路径传输层
│   ├── net_relay_server.hpp / .cpp  # RelayServerCore：房间登记/解析/按角色转发/TTL 过期清理
│   └── snapshot_io.hpp           # SnapshotWriter/SnapshotReader（LEB128 + zigzag）
├── platform/
│   ├── host.hpp                  # 跨平台宿主接口（SD 初始化、swkbd、ensureDirTree、commitStorage、boot.log）
│   ├── pc/host.cpp               # PC 空实现 + std::filesystem 目录创建
│   ├── switch/host.cpp           # Switch sdmc 挂载、boot.log、swkbd、fsdevCommitDevice("sdmc")
│   ├── net_udp.hpp / .cpp        # UdpTransport：Windows Winsock2 / POSIX / Switch libnx bsd（socketInitializeDefault）
│   ├── audio.hpp / audio_limit.hpp
│   ├── font.hpp / font.cpp       # TrueType 字体渲染
│   ├── resource_pack.hpp / .cpp  # HRRS 外置资源包读取（resources.bin，含 64 位文件偏移与 CRC 校验）
│   └── sdl_main.cpp              # SDL 主循环、UI 渲染、触屏/手柄/键盘、+设置与多账号存档界面、联机菜单
├── tools/
│   ├── relay_server.cpp          # 独立互联网中继/信令服务器（relay_server.exe，--port/--ttl）
│   └── check_switch_net.sh       # Switch 交叉语法检查（net_udp/net_lan/source_scene）
├── packaging/
│   ├── npdm.json                 # Switch 进程权限描述
│   ├── logo.jpg                  # 原始游戏图标备份
│   ├── icon.jpg                  # Switch 256x256 Baseline JPEG 图标（Makefile 与 build_switch.py 使用）
│   └── README.md
├── tests/
│   ├── core_tests.cpp            # 7200-tick 回放、碰撞战斗、入口菜单、按键映射、设置、HRLZ 与多账号仓储测试
│   ├── net_tests.cpp             # 协议/帧同步/回滚/场景快照/传输层/LAN 握手与丢包同步测试
│   └── source_tests.cpp          # 原版关卡时序回放测试
├── dist/                         # 本地构建产物（resources.bin、hero-road.nsp、hero-road.nro 等）
└── target/                       # hacBrewPack 中间产物与 verification hactool 日志
```

---

## 3. 构建、测试与打包

### 3.1 PC 构建与单元测试（PowerShell + MinGW64）
> 若需要完整配置新构建目录，先确认 `SDL2` 位于 `D:\WorkSpace\switch\_local\sdl2\SDL2-2.32.10\x86_64-w64-mingw32`。

```powershell
$env:PATH = "D:\Program\mingw64\bin;$env:PATH"
cmake --build D:\WorkSpace\switch-wsl\projects\hero-road-switch\build-pc
ctest --test-dir D:\WorkSpace\switch-wsl\projects\hero-road-switch\build-pc --output-on-failure
```

当前测试项（`3/3 Passed`）：
1. `core_replay_collision_combat`（含 `SettingsConfig`、`HRLZ`、`SaveRepository` 与 `accounts.map` 恢复）
2. `source_level_timing_replay`
3. `net_protocol_lockstep`（输入位掩码/CRC32/HRMP 包头、本地双人、单人逐帧回归、帧同步收敛、10% 丢包容错、回滚、场景快照、传输层、LAN 握手 + 同步、丢包 LAN）

### 3.2 Switch 编译与 NSP/NRO 打包（WSL2 `Ubuntu-24.04`）
依赖 `D:\WorkSpace\switch-wsl\toolchains\switch` 与签名密钥 `D:\WorkSpace\switch-wsl\.switch\prod.keys`：

```powershell
wsl -d Ubuntu-24.04 -- python3 /mnt/d/WorkSpace/switch-wsl/projects/hero-road-switch/build_switch.py
```

成功标准：
- `hactool` 验证输出 `NSP verified OK: Program/Control/Meta, Title ID 0100f0e0d0c0c000`
- 产物自动同步至：
  - `D:\WorkSpace\switch-wsl\projects\hero-road-switch\dist\hero-road.nsp` / `.nro` / `.nso` / `.npdm`
  - `D:\WorkSpace\switch-wsl\outputs\hero-road-switch\`（含 `.sha256` 校验文件）

> 注：`build_switch.py` 采用 `--noromfs --nologo --keygeneration 1 --sdkversion 000C1100`，`NACP` 开启 `StartupUserAccount=1`、`SupportedLanguageFlag` 保留默认 `0x0BFF` 并写入 UTF-8 中文标题。

---

## 4. Switch SD 卡部署与存档目录规范

安装 `hero-road.nsp`（或通过 Homebrew Menu 启动 `hero-road.nro`）后，SD 卡上的全部运行时路径如下：

```text
sdmc:/switch/hero-road/
├── resources.bin                  # 必填：外部打包资源（约 616 MB，可从项目 dist/ 拷贝）
├── boot.log                       # 启动与挂载阶段中文诊断日志（每次启动覆盖刷新并即时 fflush）
├── save/
│   ├── slot.player.a / .b         # 旧版单账号冗余槽（首次运行 SaveRepository 时自动迁移）
│   ├── slot.keymap                # 按键自由映射配置文件（YONGZHE_KEYMAP_V1 + FNV-1a）
│   ├── slot.settings              # 全局设置配置（语言 ZhCn/EnUs）
│   └── slot.progress.a / .b       # 关卡通关全局进度
└── saves/                         # 多账号压缩存档根目录（参考 vera20k-switch 规范）
    ├── accounts.map               # 映射表（YONGZHE_MAP_V1 + 校验和）：记录激活账号/槽位、目录、压缩统计
    ├── acc_0001/
    │   ├── slot_01.hrz            # HRLZ 压缩存档文件
    │   └── slot_02.hrz
    └── acc_0002/
        └── slot_01.hrz
```

### 存档原子写入与 Horizon 特性说明
1. **Horizon OS `rename` 限制**：libnx/Horizon 下目标文件已存在时 `rename` 会失败（参考 `vera20k-switch` 的 `replace_published_file`）。`SaveRepository` 通过先写 `.tmp`、将旧目标暂移为 `.bak`、再重命名 `.tmp` 为正式文件并删 `.bak` 来保证安全替换。
2. **FS 提交**：写入/删除操作完成后调用 `host::commitStorage(...)`，在 Switch 上执行 `fsdevCommitDevice("sdmc")`。

---

## 5. 关键 Switch 适配踩坑记录（后续修改务必遵守）

1. **手柄键位覆盖（`sdl_main.cpp`）**：devkitPro SDL2 内置将 `000038f853776974636820436f6e7400`（Switch Controller）按 Xbox 布局映射（`a:b1,b:b0`），必须在 `SDL_Init` 之后调用 `SDL_GameControllerAddMapping` 恢复 Switch 原生 `a:b0,b:b1,x:b2,y:b3,start:b10,back:b11...`。
2. **`sdmc` 生命周期顺序**：
   - `host::initialize()` 中检查 `fsdevGetDeviceFileSystem("sdmc") != nullptr` 后直接复用（因 libnx `__appInit` 可能已预先挂载）。
   - `sdl_main.cpp` 退出前必须先执行 `ResourceStore::instance().closePack()` 再调用 `host::shutdown()`；`host::shutdown()` **严禁**提前调用 `fsdevUnmountDevice("sdmc")`，统一交由 `__appExit` 在所有全局 C++ 对象析构后卸载。
3. **触屏与鼠标隔离**：设置 `SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0")`，统一在 `SDL_FINGERDOWN/MOTION/UP` 中通过 `fingerToLogical()` 转换为 `960x600` 舞台逻辑坐标并路由给 `handlePointerDown/Motion/Up`，避免触屏重复生成合成鼠标事件。
4. **NSP 图标规格限制**：`packaging/icon.jpg`（打包为 `control/icon_AmericanEnglish.dat`）必须为 **256×256 非渐进式（Baseline）RGB JPEG，无 Alpha 通道**，否则真机 Home 菜单无法显示或报错。
5. **编译器选项约束**：Switch `Makefile` 启用 `-fno-rtti -fno-exceptions`，所有跨端头文件（`game/*`、`engine/*`、`platform/*`）不得引入 `try/catch`、`throw` 或 `dynamic_cast`。

---

## 6. 已实现的输入与菜单流转

| 入口 / 按键 | 作用 | 说明 |
| :--- | :--- | :--- |
| **触屏点击** | 全菜单/UI 通用 | 支持主菜单、角色创建（含名字框调用 `swkbd`）、背包、设置页与多账号管理 |
| **`+` 键（`START`）** / PC `F1`·`F10` | 打开全局设置页 | 主菜单、选角页、局内战斗/村落均可用；局内打开时自动暂停 |
| **设置 → 语言** | `简体中文` ↔ `English` | 默认简体中文，实时切换设置/键位/多账号界面文本 |
| **设置 → 按键设置** | 自由重绑键位 | 按当前 `gamepadMode` 默认打开“手柄”或“键盘”页，也可按 `L/R`、`Tab` 或点击顶部页签切换 |
| **设置 → 多账号与存档管理** | 切换/新建/保存压缩存档 | 浏览 `accounts.map`，新建账号自动建 `acc_XXXX/` 目录并可用 `swkbd` 命名 |
| **`-` 键 / `B` / `ESC`** | 返回上一级 | 各浮层逐级关闭并返回 |

---

## 7. 待办交接清单（Next Steps）

1. **真机装机实测新版功能**（最高优先级）：
   - 将最新 [hero-road.nsp](file:///D:/WorkSpace/switch-wsl/outputs/hero-road-switch/hero-road.nsp) 安装到 Switch，确认 `sdmc:/switch/hero-road/resources.bin` 就位后实测：
     - 主界面、选角与局内按 `+` 打开设置页与中英文切换；
     - 多账号管理内新建账号（测试 `swkbd` 中文输入）、创建多槽位、写入压缩存档并重启游戏验证 `accounts.map` 恢复；
     - 检查 `sdmc:/switch/hero-road/boot.log` 确认无异常路径或写入失败日志。
2. **替换最终游戏图标**：
   - 将您的 GPT 终版方图转换为 256×256 Baseline JPEG 覆盖 `packaging/icon.jpg`（备份覆盖 `packaging/logo.jpg`），重新运行 `build_switch.py`。
3. **多人联机后续工作**：
   - M1（本地双人）、M2（传输层 + 帧同步）、M3（局域网）、M4（互联网房间码与中继）已完成，见 [multiplayer-architecture.md](file:///D:/WorkSpace/switch-wsl/projects/hero-road-switch/docs/multiplayer-architecture.md) 路线图。
   - **待真机联调（M3/M4 收尾）**：两台 Switch 之间、以及 PC ↔ Switch 跨端同 Wi-Fi 实测 24024 广播发现与整局同步；公网经 `relay_server` 实测互联网房间码加入与 NAT 打洞/中继。Switch 端依赖 `platform/net_udp.cpp` 中的 `socketInitializeDefault()`，应在 `host::initialize()` 之后、进入局域网菜单前完成初始化，退出时 `socketExit()`。
   - **M4 部署**：公网主机运行 `tools/relay_server.cpp` 编译出的 `relay_server --port 24025`（默认 TTL 120s），Switch 端 `--net-host SERVER:PORT` / `--net-client SERVER:PORT CODE` 接入；打洞成功走 P2P 直连，失败自动降级服务器中继。
   - **PC 双进程自测命令**（无头冒烟，验证端到端同步）：
     ```text
     hero-road.exe --resource-pack dist/resources.bin --levels-dir <关卡目录> --smoke-ticks 2000 --lan-host 24100
     hero-road.exe --resource-pack dist/resources.bin --levels-dir <关卡目录> --smoke-ticks 2000 --lan-client 127.0.0.1 24100
     ```
     建议用 `--smoke-ticks`（按共同仿真 tick 收尾）而不是 `--smoke-frames`：两端场景载入时机不同，
     按帧数收尾会留下 0~3 个 tick 的启动偏差，容易被误判成不同步。以 tick 收尾时两端末行的
     `ticks=` / `hash=` 必须逐字节一致，且 `lan_session ... resynced=0 failed=0`。
   - **互联网房间码自测（M4）**：先起中继服务器，再分别起主机与客机（房间码从主机 stderr 的
     `net_room_created code=XXXXXX` 取，须在 120s TTL 内让客机加入）：
     ```text
     relay_server --port 24025
     hero-road.exe --resource-pack dist/resources.bin --levels-dir <关卡目录> --smoke-ticks 2000 --net-host 127.0.0.1:24025
     hero-road.exe --resource-pack dist/resources.bin --levels-dir <关卡目录> --smoke-ticks 2000 --net-client 127.0.0.1:24025 <CODE>
     ```
     两端末行同样必须同 tick 同 hash；主机 stderr 里 `net_punch_done direct=1` 表示直连成功，
     `direct=0` 表示对称 NAT 降级中继（两条路径都已验证收敛）。
