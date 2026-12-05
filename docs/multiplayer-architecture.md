# 《勇者之路》多人联机框架设计文档

> 目标平台：Nintendo Switch（Horizon OS / libnx）与 PC（Windows / Linux SDL2），统一覆盖 **本地双人（Local Co-op）**、**局域网（LAN / Switch Wi-Fi）** 与 **互联网（Internet Room / NAT 穿透 + 中继）**。

---

## 1. 现状盘点与核心约束

基于当前迁移工程 [hero-road-switch](file:///D:/WorkSpace/switch-wsl/projects/hero-road-switch) 的现有结构：

1. **已具备的联机友好特性**
   - **核心逻辑与 SDL 完全解耦**：`game/`（[battle.hpp](file:///D:/WorkSpace/switch-wsl/projects/hero-road-switch/game/battle.hpp)、[source_scene.hpp](file:///D:/WorkSpace/switch-wsl/projects/hero-road-switch/game/source_scene.hpp)）无任何图形/系统 API 依赖。
   - **固定 24 Hz 逻辑步长**：`kLogicHz = 24`（每 tick 41.67 ms），相比 60 Hz 格斗游戏对网络抖动容忍度高出 2.5 倍。
   - **输入帧模型就绪**：`InputFrame`（13 个布尔槽：`left`, `right`, `jumpPressed`, `attackPressed`, `jumpHeld`, `attackHeld`, `up`, `down`, `skillHeld`, `fast1..4`）可压缩进 **2 字节位掩码**。
   - **确定性哈希基础设施就绪**：已有 `Battle::stateHash()` 与 `7200-tick` 回放一致性回归（[core_tests.cpp](file:///D:/WorkSpace/switch-wsl/projects/hero-road-switch/tests/core_tests.cpp)）。
   - **外置资源包校验就绪**：`ResourcePack::headerCrc()`（目录 CRC-32）可在联机握手阶段低成本校验两端素材版本一致性。

2. **需要补齐的结构缺口**
   - `SourceScene` 当前只有单主角实例与单套背包/技能/成长槽；[entry_menu.hpp](file:///D:/WorkSpace/switch-wsl/projects/hero-road-switch/game/entry_menu.hpp) 中的 `EntryPage::Two` 仍为空占位。
   - Switch 端 [npdm.json](file:///D:/WorkSpace/switch-wsl/projects/hero-road-switch/packaging/npdm.json) 已声明 `service_access: ["*"]`，但 [host.cpp](file:///D:/WorkSpace/switch-wsl/projects/hero-road-switch/platform/switch/host.cpp) 尚未初始化 `socketInitializeDefault()`（`bsd:u` / `nifm`）。

---

## 2. 总体分层架构

```
+-------------------------------------------------------------------------+
|                           UI / 会话编排层 (platform)                      |
|  EntryPage::Two (本地双人 / 局域网 / 互联网)  |  双人选角  |  断线重连弹窗   |
+------------------------------------+------------------------------------+
                                     |
                                     v
+-------------------------------------------------------------------------+
|                         联机会话层 (game/net_session)                    |
|  模式: LocalCoop  |  LanHost / LanClient  |  InternetHost / Client       |
|  输入缓冲(1-2 tick) | 房主权威校验 / 失配快照纠偏 | RTT 统计与抖动平滑      |
+------------------------------------+------------------------------------+
                                     |
          +--------------------------+--------------------------+
          |                                                     |
          v                                                     v
+-----------------------------+               +-----------------------------+
|  核心仿真层 (game/)          |               |  传输抽象层 (net/transport)  |
|  SourceScene::players_[2]   |               |  LoopbackTransport (单测)   |
|  Battle::tick(inputs[2])    |               |  UdpTransport (BSD/WinSock) |
|  stateHash() / Snapshot     |               |  SwitchLdnTransport (预留)  |
+-----------------------------+               |  RelayClient (TCP/WSS/UDP)  |
                                              +-----------------------------+
```

---

## 3. 三种联机模式的同步策略对比与选型

| 维度 | 本地双人 (Local Co-op) | 局域网 (LAN) | 互联网 (Internet) |
| --- | --- | --- | --- |
| **物理连接** | 同机双控制器 / 双 Joy-Con 横握 / 键盘分键 | 同一局域网 UDP 广播发现 + 房主直连 | 6 位房间码信令 + STUN/ICE NAT 穿透，失败走 Relay 中继 |
| **典型延迟** | 0 ms | 1 ~ 15 ms | 35 ~ 150 ms（带丢包与抖动） |
| **同步模式** | 直接双输入推进同一 `SourceScene` | **确定性输入帧同步（1 tick 缓冲）+ 周期 `stateHash` 校验** | **房主权威 24 Hz 模拟 + 客机本地预测渲染 + 差量快照纠偏** |
| **卡顿隔离** | 无 | 局域网丢包率极低，帧锁可保持严丝合缝 | 客机网络波动不卡死房主；支持丢包后快照平滑追帧 |
| **单人兼容性** | 单人即 `playerCount = 1` 特例 | 保持原有 `tick(InputFrame)` 7200-tick 哈希完全不变 | 同左 |

> **关键设计原则**：所有联机逻辑统一抽象成向仿真引擎喂入 `std::array<InputFrame, 2>`，确保渲染层只面向统一的 `SourceScene::players()`，不感知网络存在。

---

## 4. 核心引擎层改造规范 (`game/`)

### 4.1 双人状态扩展 (`SourceScene`)
1. 将原单主角成员变量收拢为结构体 `PlayerSlot`：
   - `SourceActor actor;`（含动作、连击、受击、技能冷却、MP）
   - `GrowthState growth;`、`std::vector<Equipment> equipment;`、`std::vector<Equipment> inventory;`、`std::array<int, ...> materials_`
   - 独立外观与职业：`bool female; int appearance; bool mage;`
   - 独立战宠槽或共享规则：每名玩家最多携带 1 只出战宠物（最多同屏 2 主角 + 2 战宠）。
2. **双人协作规则**：
   - **摄像机**：跟随两存活玩家外接矩形中点，同时限制两位玩家最大水平间距不超过 `kStageWidth - 96`（防一人卡出视野导致另一人脱屏）。
   - **村庄 / 选关 / 切场景**：以 P1（房主）进入关卡门或确认地图为场景切换指令；全员准备就绪后统一切换 `useSourceLevel()`。
   - **掉落与经验**：击杀怪物经验共享（或等额发放）；掉落物先拾取者入对应玩家背包，避免抢包冲突。
   - **死亡与复活**：一人 HP 归零进入“倒地等待复活（10 秒或消耗复活/等待队友清完当前波次恢复 30% HP）”；两人同时倒地才触发 `SourceEventType::Defeat`。

### 4.2 确定性快照与哈希 (`SceneSnapshot`)
- 新增 `SourceScene::captureSnapshot(std::vector<uint8_t>& out)` 与 `applySnapshot(...)`：
  - 序列化内容：`ticks_`, `rngState_`, `players_[0..1]` 状态, `enemies_`（ID/HP/坐标/动作阶段）, `items_`（掉落物）, 当前波次计数。
  - 用途 1：局域网每 `24 ticks`（1 秒）核对一次 `stateHash()`，若罕见分歧则由 Host 下发一次 `SCENE_SNAPSHOT` 静默纠偏。
  - 用途 2：互联网模式下客机重连与权威纠偏。

---

## 5. 网络传输协议设计 (`HRMP/1`)

### 5.1 协议包头（固定 20 字节，小端字节序）

| 偏移 | 长度 | 字段 | 说明 |
| --- | --- | --- | --- |
| `0x00` | 4 | `magic` | 固定 `'HRMP'` (`0x504D5248`) |
| `0x04` | 1 | `version` | 协议版本号，当前 `1` |
| `0x05` | 1 | `msgType` | 消息类型枚举（控制面/数据面） |
| `0x06` | 2 | `flags` | `bit0=RELIABLE`, `bit1=COMPRESSED`, `bit2=RELAY_WRAPPED` |
| `0x08` | 2 | `seq` | 发送方包序号（单调递增） |
| `0x0A` | 2 | `ack` | 最新确认收到的对端包序号 |
| `0x0C` | 4 | `ackBits` | 之前 32 个包的接收位图（选择重传） |
| `0x10` | 4 | `sessionToken` | 房间会话令牌（防串房/伪造包） |

*校验策略*：UDP 本身带传输层校验和；对控制面与快照载荷额外附带 `crc32Ieee` 校验完整性。

### 5.2 核心消息类型

| `msgType` | 方向 | 可靠性 | 载荷与语义 |
| --- | --- | --- | --- |
| `0x01 LAN_DISCOVER` | Client -> Broadcast(`255.255.255.255:24024`) | 不可靠 | 探测局域网房间 |
| `0x02 LAN_ADVERTISE` | Host -> Client | 不可靠 | 房主名、关卡进度、人数(`1/2`)、游戏服务端口、资源包 `headerCrc` |
| `0x03 JOIN_REQ` | Client -> Host | 可靠 | 协议版本、角色外观/职业/昵称、资源包 `headerCrc` |
| `0x04 JOIN_ACK` | Host -> Client | 可靠 | 分配 `slot=1`、`sessionToken`、房主角色外观；若 `headerCrc` 或协议不匹配直接返回错误码拒绝 |
| `0x05 LOBBY_SYNC` | Host -> Client | 可靠 | 双方准备状态、目标模式与关卡选择 |
| `0x06 START_GAME` | Host -> Client | 可靠 | 初始随机种子 `rngSeed`、起始关卡 ID、初始 `SaveGame` 摘要 |
| `0x10 INPUT_BUNDLE` | 双向 (`24 Hz`) | 不可靠+冗余 | 当前 `tick` 及最近 3 个 `tick` 的 `InputFrame`（每帧 2 字节 `uint16_t` 位掩码，共 ~10 字节，天然容忍 2 连丢包） |
| `0x11 HASH_CHECK` | Host -> Client | 不可靠 | `(tick, uint64_t stateHash)`，每 24 ticks 发送一次 |
| `0x12 STATE_SNAPSHOT` | Host -> Client | 可靠分片 | 权威全量或关键帧状态快照（用于互联网纠偏 / 掉线重连 / 哈希分歧恢复） |
| `0x13 PING / PONG` | 双向 | 不可靠 | 毫秒单调时间戳，计算平滑 RTT 与动态调整 `inputDelayTicks` |
| `0x1F LEAVE` | 双向 | 可靠 | 主动退房 / 解散房间 |

### 5.3 打包格式：`InputFrame` 2 字节编码
与 `sdl_main.cpp` 现有 `--record/--replay` 位布局保持 1:1 一致（直接复用）：
- `bit0`: `left`、`bit1`: `right`、`bit2`: `jumpPressed`、`bit3`: `attackPressed`
- `bit4`: `jumpHeld`、`bit5`: `attackHeld`、`bit6`: `up`、`bit7`: `down`
- `bit8`: `skillHeld`、`bit9`: `fast1`、`bit10`: `fast2`、`bit11`: `fast3`、`bit12`: `fast4`

---

## 6. NAT 穿透、中继与 Switch 联网细节

### 6.1 互联网房间与 NAT 穿透流程
```
  [房主 Switch/PC]             [信令与中继服务器]             [客机 Switch/PC]
        |                              |                              |
        |-- 1. REGISTER_ROOM --------->| (分配 6 位房间码 "A7K9M2"     |
        |<-- ROOM_CREATED + 公网EP ----|  并记录房主 STUN 映射地址)     |
        |                              |                              |
        |                              |<-- 2. RESOLVE_ROOM "A7K9M2"--|
        |<-- PEER_ENDPOINT (客机EP) ---|--- PEER_ENDPOINT (房主EP) -->|
        |                                                             |
        |=========== 3. 并发 UDP NAT_PUNCH (最长 2.5 秒) =============>|
        |<============================================================|
        |                              |                              |
        | [若对称型 NAT 打洞超时 -> 4. 自动无缝切换为 Relay 封装传输]     |
        |--- RELAY(token, HRMP包) ---->|--- RELAY(token, HRMP包) ---->|
```

- **带宽估算**：
  - 纯帧同步 `INPUT_BUNDLE`：24 pkt/s × ~36 bytes（含 IP/UDP 头）≈ **0.86 KB/s**，中继服务器极低成本即可支撑大量并发房间。
  - 互联网权威关键帧快照（每 4 tick 一次增量同步 ~300 bytes）：24/4 × 320 bytes ≈ **1.9 KB/s**。

### 6.2 Switch 真机平台接入要点
1. **Socket 生命周期**（[host.cpp](file:///D:/WorkSpace/switch-wsl/projects/hero-road-switch/platform/switch/host.cpp)）：
   - 按需（进入联机界面时或初始化阶段）调用 `socketInitializeDefault()` 与 `nifmInitialize(NifmServiceType_User)` 检查 Wi-Fi 连通性，退出时于 `ResourceStore::closePack()` 之后对称调用 `nifmExit()` / `socketExit()`。
   - **禁止使用阻塞式 `recv`**，全部使用 `O_NONBLOCK` / `poll` 在主循环帧边界拉包，保证睡眠切换与 `HOME` 键响应（`appletMainLoop()`）不被阻塞。
2. **本地双人控制器拆分**：
   - 使用 libnx `hidSetNpadJoyHoldType(HidNpadJoyHoldType_Horizontal)` 支持一对 Joy-Con 横握分成 P1 / P2（或两个完整 Pro 手柄），对应到 SDL2 的 `SDL_GameControllerFromPlayerIndex(0/1)`。
3. **跨平台兼容**：
   - 全部整数仿真无浮点不确定性；所有网络数据包强制小端编码；握手校验 `ResourcePack::headerCrc()`，保证 Switch 与 PC 联机时关卡数据与怪物波次表完全一致。

---

## 7. 推荐落地里程碑

> 进度（2026-12）：M1、M2、M3、M4 均已完成。PC 双进程无头实测（6000 tick 两端同 tick、同 `coopStateHash`、零重同步）覆盖局域网与互联网两条路径；互联网模式含房间码撮合、NAT 打洞直连与服务器中继降级。Switch 端已随全量构建打包进 NSP，待真机双机实测。

1. **M1 — 多主角核心与本地双人**：改造 `SourceScene` 支持 `players_[2]`，保持单人 `stateHash()` 回归不变；接入 `EntryPage::Two -> 本地双人` 与双设备输入分配。
2. **M2 — 传输层抽象与环回压测**：实现 `INetTransport`（`LoopbackTransport` + `UdpTransport`），在 CTest 中注入 10% 丢包 / 80ms 抖动测试 `INPUT_BUNDLE` 与 `SCENE_SNAPSHOT` 恢复。
3. **M3 — 局域网联机**：打通 UDP 24024 房间广播发现、Switch `bsd:u` 组网及 PC↔Switch 跨端同局域网游玩。
4. **M4 — 互联网房间码与中继服务**：`game/net_rooms`（房间码 + 信令编解码）、`game/net_relay`（`RelayPunch` NAT 打洞 + `RelayTransport` 直连/中继双路径）、`game/net_relay_server`（`RelayServerCore` 房间撮合与按角色转发）、`tools/relay_server.cpp`（独立中继服务器）。已实测：PC 双进程经 `relay_server` 撮合，先并发 UDP 打洞直连；对称 NAT 打洞超时则自动降级服务器中继，两条路径均收敛到同一哈希。上线部署：在公网主机运行 `relay_server --port 24025` 即可，Switch 端通过 `--net-host SERVER` / `--net-client SERVER CODE` 接入。
