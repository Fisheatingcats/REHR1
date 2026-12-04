# 勇者之路：启动器 + 资源包（NSP 与 SD 资源分离）

从仓库根目录执行：

```powershell
.\scripts\package-hero-road.ps1
```

脚本用 Windows devkitPro（默认 `D:\Program\devkitPro`）生成 ELF/NSO/NPDM/NRO，
再通过 `Ubuntu-24.04` WSL 调用 hacBrewPack 生成 Program + Control + Meta 的
NSP。输入是已导出的本地素材、`key/prod.keys` 与 hacBrewPack；脚本不会打印
密钥内容，打包器输出里的密钥诊断会被脱敏。

## 产物与安装

| 产物 | 说明 |
| --- | --- |
| `dist/hero-road/hero-road.nsp` | 启动器，约 4.5 MB，安装到主机 |
| `dist/hero-road/resources.bin` | 全部图片/音频/文本，约 600 MB |
| `dist/hero-road/hero-road.nro` | Homebrew Menu 用的单文件版本（含 RomFS，仅为兼容保留） |

安装步骤：

1. 用 DBI 等安装器安装 `hero-road.nsp`（Title ID `0100F0E0D0C0C000`）。
2. 把 `resources.bin` 复制到 `sdmc:/switch/hero-road/resources.bin`。
3. 启动器只创建 `sdmc:/switch/hero-road/save`，不会解包或改写资源包。

主机菜单显示名称为 `勇者之路`，发布者 `无言独上西楼`，版本 `0.1.0`。
NACP 由 `hptnacp` 从 UTF-8 XML 生成，再按已验证可安装的布局校正标题 ID、
支持语言位域（美式/英式英语、日语、繁中、简中）与截图/录像开关；
`nacptool` 在中文 Windows 上会按 ANSI 代码页把名称写成 GBK，不要改回去。

## 资源包格式

`tools/asset_pipeline/pack_resources.py` 把素材目录打成单一 `resources.bin`：

```
magic "HRRS" | version u32 | header_bytes u32 | entry_count u32
payload_offset u64 | payload_bytes u64 | directory_crc u32 | payload_crc u32 | reserved u32
entries: { name_len u16, flags u16, reserved u32, offset u64, size u64, crc32 u32, reserved u32 }
names:   拼接后的 UTF-8 键名
payload: 按条目顺序拼接的素材
```

- 打包顺序固定：音频（`.wav`）→ 图片（`.bmp`）→ 文本（`.txt`/`.json`/`.yzlevel`），
  组内按相对路径升序，因此同样的输入会得到逐字节相同的输出。
- 头部记录目录 CRC（条目表 + 名称表）与载荷 CRC；每条目另有独立 CRC。
  运行时会校验目录 CRC，读取条目时逐条校验内容 CRC，截断或被改写的包
  会直接报错而不是渲染错误像素。
- 运行时 `--resource-pack <path>` 打开归档；路径先按规范化后的最长后缀匹配
  包内键，未命中才回退到文件系统。Switch 默认参数为
  `--resource-pack sdmc:/switch/hero-road/resources.bin`。

## 验证边界

PC 构建可用 SDL dummy 驱动直接读取 `resources.bin` 回归菜单、关卡、首领、
宠物与失败流程；`test-hero-road.ps1` 覆盖这些冒烟项。交叉编译、NSP 结构
校验（PFS0 三项、NACP 标题/标题 ID）与真机安装运行是不同层级的证据，
当前报告里的 `hardwareTested` 仍为 `false`。

`-SkipBuild` 只复用现有二进制重新打包；`-SkipPack` 只重打 NSP。
暂存目录 `_local/hero-road/nsp-package` 每次运行都会重建。
