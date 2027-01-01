<div align="center">

<h1>小智 · ICECAT K2 离线语音 & 网络电台</h1>

<p><strong>说「你好小智」在线对话 · 断网自动离线待机 · 15 条中文离线指令 · 12 台 Wi-Fi 网络收音机</strong></p>

<p>
  <a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/tree/feat/k2-offline-assistant-2.6/main/boards/icecat/icecat-k2"><img src="https://img.shields.io/badge/ESP32--S3-ICECAT_K2-2563EB?style=flat-square" alt="ESP32-S3 ICECAT K2" /></a>
  <a href="https://github.com/espressif/esp-idf/tree/release/v6.1"><img src="https://img.shields.io/badge/ESP--IDF-6.1-0EA5E9?style=flat-square" alt="ESP-IDF 6.1" /></a>
  <a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/releases/tag/v2.6.0-k2-offline-radio-v3"><img src="https://img.shields.io/badge/Release-v2.6.0--k2--offline--radio--v3-10B981?style=flat-square" alt="Release" /></a>
  <a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/blob/feat/k2-offline-assistant-2.6/main/local_asr/local_asr.cc"><img src="https://img.shields.io/badge/MultiNet7-15_Commands-8B5CF6?style=flat-square" alt="MultiNet7 15 Commands" /></a>
  <a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/blob/feat/k2-offline-assistant-2.6/main/radio/radio_player.cc"><img src="https://img.shields.io/badge/Radio-12_Stations_HLS%2FAAC%2FMP3-F59E0B?style=flat-square" alt="12 Radio Stations" /></a>
  <a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/blob/feat/k2-offline-assistant-2.6/LICENSE"><img src="https://img.shields.io/badge/License-MIT-64748B?style=flat-square" alt="MIT License" /></a>
</p>

<p>
  <a href="#核心特性">✨ 核心特性</a> ·
  <a href="#运行流程">🧭 运行流程</a> ·
  <a href="#离线指令">🎙️ 离线指令</a> ·
  <a href="#网络电台">📻 网络电台</a> ·
  <a href="#按键交互">🎛️ 按键交互</a> ·
  <a href="#刷写与构建">🚀 刷写与构建</a> ·
  <a href="#实测基准">📊 实测基准</a>
</p>

<p><sub><a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/blob/feat/k2-offline-assistant-2.6/README_zh.md">上游中文文档</a> · <a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/blob/feat/k2-offline-assistant-2.6/README_en.md">English</a> · <a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/blob/feat/k2-offline-assistant-2.6/README_ja.md">日本語</a> · <a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/issues">反馈问题</a></sub></p>

</div>

> [!TIP]
> **推荐使用 [K2 2.6 离线助手 + 网络电台实测版](https://github.com/Liwuyuee/xiaozhi-esp32-local/tree/feat/k2-offline-assistant-2.6)**（可直接下载 [Release 预编译固件](https://github.com/Liwuyuee/xiaozhi-esp32-local/releases/tag/v2.6.0-k2-offline-radio-v3)）。旧版 2.6.0 离线基线保留在 [`feat/k2-local-asr-2.6`](https://github.com/Liwuyuee/xiaozhi-esp32-local/tree/feat/k2-local-asr-2.6)，当前 `master` 保留早期代码，旧版接线与构建说明见 [历史文档](https://github.com/Liwuyuee/xiaozhi-esp32-local/blob/e1569fcfeb9e0f6c8b2b5b94ce562f051ff142d5/README.md)。

## 核心特性

<table>
  <tr>
    <td width="50%" valign="top">
      <strong>🎙️ 15 条中文离线语音</strong><br /><br />
      MultiNet7 中文模型在开机进入待机后后台预加载（约 1.3 s），进入离线聆听播提示音；音量与亮度支持 3 秒连调窗口；内置语音播报时间与电量；自带 5 分钟离线倒计时。
    </td>
    <td width="50%" valign="top">
      <strong>📡 断网优先待机 & 自动重连</strong><br /><br />
      已配网设备开机 10 秒内连不上 Wi-Fi 自动进入离线待机，不再强制踢回配网热点；网络恢复后后台无感重连并校时；配网界面双击 <code>BOOT</code> 也可直接进离线模式。
    </td>
  </tr>
  <tr>
    <td width="50%" valign="top">
      <strong>📻 12 台 Wi-Fi 网络收音机</strong><br /><br />
      原生支持 HLS <code>.m3u8</code> / MPEG-TS / ADTS AAC / MP3，内置央广、香港凤凰、广东、深圳与轻电音；支持语音、MCP 工具和配网页自定义 URL；唤醒词可安全停台并无缝切入对话。
    </td>
    <td width="50%" valign="top">
      <strong>🛡️ 上游 11 项稳定性同步 & 电台加固</strong><br /><br />
      合入 11 项已合并上游修复（<code>#2534</code>–<code>#2582</code>），覆盖唤醒编码缓冲泄漏、MultiNet 边界防护、空分区下载守卫与 WebSocket 握手复位；并加固收音机断线自动重连、帧缓冲上限与同步取消。
    </td>
  </tr>
</table>

## 运行流程

```mermaid
flowchart LR
    Boot["开机启动"] --> Check{"10s 内连上 Wi-Fi?"}
    Check -->|"是"| Online["在线待机"]
    Check -->|"否"| Offline["离线待机"]
    Online --> Cloud["云端语音对话"]
    Online --> Radio["12 台网络电台"]
    Online --> LocalA["15 条离线指令"]
    Offline --> LocalB["15 条离线指令"]
    Offline -->|"后台定时扫描恢复"| Online
    Radio -->|"唤醒词「你好小智」"| Stop["安全停台 (~60 ms)"]
    Stop --> Cloud
```

## 离线指令

待机状态下**双击 `BOOT`**，或断网时直接说「你好小智」，即可进入离线聆听（每次聆听 4 秒）：

| 分类 | 语音口令 | 执行效果 |
| :--- | :--- | :--- |
| **音量控制** | `大点声` / `小点声` | 音量 ±10（范围 0–100），支持 3 秒连续调节 |
| **静音切换** | `静音` / `恢复音量` | 一键静音或恢复静音前的音量 |
| **屏幕亮度** | `亮一点` / `暗一点` | 屏幕亮度 ±20，支持 3 秒连续调节 |
| **背光开关** | `熄屏` / `亮屏` | 关闭或点亮 LCD 屏幕背光 |
| **时间查询** | `现在时间` | 屏幕显示并用内置语音播报时分（未校时会提示） |
| **电量查询** | `还有多少电` | 屏幕显示并用内置语音播报电量百分比 |
| **离线计时** | `倒计时五分钟` / `取消倒计时` | 离线 5 分钟倒计时，到期响铃提醒 |
| **网络电台** | `打开收音机` / `换个台` / `关闭收音机` | 需联网；自动记忆上次电台编号，支持配网页自定义 URL |

> 完整词表与拼音映射见 [`main/local_asr/local_asr.cc`](https://github.com/Liwuyuee/xiaozhi-esp32-local/blob/feat/k2-offline-assistant-2.6/main/local_asr/local_asr.cc)。

## 网络电台

| 编号 | 电台名称 | 地区 / 类型 | 音频流 | 备注 |
| :---: | :--- | :--- | :--- | :--- |
| `0` | 中国之声 | 央广 · 新闻综合 | HTTP HLS (TS) | 实测秒开 |
| `1` | 音乐之声 | 央广 · 流行音乐 | HTTP HLS (TS) | 央广直连 |
| `2` | 经济之声 | 央广 · 财经资讯 | HTTP HLS (TS) | 央广直连 |
| `3` | 环球资讯 | CRI · 国际资讯 | HTTP HLS | 国际台直连 |
| `4` | 凤凰资讯 | 香港 · 新闻资讯 | HTTP HLS (TS) | 国内 CDN 实测秒开 |
| `5` | 凤凰卫视 | 香港 · 综合电视伴音 | HTTP HLS (TS) | 国内 CDN 实测 |
| `6` | 广东珠江经济 | 广东 · 粤语财经 | HTTP HLS (AAC) | 实测秒开 |
| `7` | 广东交通之声 | 广东 · 交通广播 | HTTP HLS (AAC) | 蜻蜓 CDN |
| `8` | 深圳飞扬971 | 深圳 · 音乐综合 | HTTPS HLS | 喜马拉雅源 |
| `9` | 香港电台1台 | 香港 · RTHK | HTTP 流 | 需网络可直连香港源 |
| `10` | 香港电台2台 | 香港 · RTHK | HTTP 流 | 需网络可直连香港源 |
| `11` | 轻电音放松 | SomaFM · 国际电台 | HTTP MP3 | 海外源 |

> [!NOTE]
> - 支持通过配网页面 `192.168.4.1` 的 **`radio_url`** 字段自定义电台流地址。
> - 同时暴露 3 个 MCP 工具：`self.radio.play`、`self.radio.next`、`self.radio.stop`，联网对话时也可以直接叫 AI 换台或关台。

## 按键交互

| 当前状态 | 按键 / 语音操作 | 行为 |
| :--- | :--- | :--- |
| **待机** | 单击 `BOOT` | 联网进入对话；断网进入离线聆听 |
| **待机** | 双击 `BOOT` | 直接进入离线聆听 |
| **待机** | 长按 `BOOT` | 重新进入 Wi-Fi 配网模式 |
| **配网模式** | 双击 `BOOT` | 退出配网，进入离线待机 |
| **收音机播放中** | 单击 `BOOT` | 停止收音机播放 |
| **收音机播放中** | 双击 `BOOT` | 切换到下一台 |
| **收音机播放中** | 说「你好小智」 | 安全停台并进入语音对话 |

## 刷写与构建

### 方式一：下载预编译固件（推荐）

已有 2.6.0 分区与 `assets` 资源（`0x800000`）的 ICECAT K2，可直接从 [Releases](https://github.com/Liwuyuee/xiaozhi-esp32-local/releases/tag/v2.6.0-k2-offline-radio-v3) 下载 `K2-2.6-offline-radio-v3.bin`，仅刷写应用分区 `ota_0`（保留 Wi-Fi 配网与现有资源）：

```sh
python -m esptool --chip esp32s3 -p COM3 -b 460800 write-flash 0x20000 K2-2.6-offline-radio-v3.bin
```

- **大小**：`3,338,992` bytes（`ota_0` 剩余 19.1% / 771 KB）
- **SHA-256**：`10C2AE3652DB4D7C1CAD2D5EC474A28D69649A73301909A9C6237A99FEB5037E`

### 方式二：从源码完整构建

实测硬件为 **ICECAT K2 Wi-Fi**（ESP32-S3 / 16 MiB Flash / 8 MiB PSRAM）。请在已激活的 [ESP-IDF 6.1](https://github.com/espressif/esp-idf/tree/release/v6.1) 环境中运行：

```sh
git clone --single-branch -b feat/k2-offline-assistant-2.6 https://github.com/Liwuyuee/xiaozhi-esp32-local.git k2
cd k2
python scripts/build.py icecat/icecat-k2 --name icecat-k2 --language zh-CN
```

构建完成后，`build/xiaozhi.bin` 为应用固件，`build/generated_assets.bin` 包含语音模型与界面资源。首次刷写请配套使用同一次构建的两个文件。

<details>
<summary>Windows 构建提示</summary>

- 建议将源码放在较短的英文路径下（例如 `D:\k2`），避免触发 Windows 路径长度限制。
- 如果 Ninja 提示命令行过长，可在 PowerShell 中先执行：

```powershell
$env:CMAKE_NINJA_FORCE_RESPONSE_FILE = 'ON'
```

</details>

## 实测基准

以下数据均来自 **ICECAT K2 实机串口日志与自动化测试**（不含主观听感/观感结论）：

| 指标 | 实测结果 | 说明 |
| :--- | :--- | :--- |
| 冷启动 Wi-Fi 连接 | `2.64 s` | `v3` 干净启动实测 |
| 启动至进入 `idle` | `3.88 s` | 含音频 / 相机 / AEC / NSNET2 初始化 |
| MultiNet7 预加载 | `1274 ms` | 后台异步加载 15 条中文指令 |
| HLS TS / AAC 起播 | `0.19 – 0.27 s` | 中国之声 / 凤凰资讯 / 广东珠江经济 |
| 唤醒词安全打断 | `~60 ms` | 电台播放中说「你好小智」切回云端对话 |
| 待机内部 SRAM | `97.2 KB` 空闲 / `90.7 KB` 最低 | 启用 AEC + NSNET2 + 15 条离线词（13 s） |
| 电台并发最低 SRAM | `68.0 KB` | HLS 播放 + 唤醒词打断压测 |
| `ota_0` 分区余量 | `19.1%`（`771 KB`） | `K2-2.6-offline-radio-v3.bin` |

### 分支说明

| 分支 | 状态 | 用途 |
| :--- | :--- | :--- |
| [`feat/k2-offline-assistant-2.6`](https://github.com/Liwuyuee/xiaozhi-esp32-local/tree/feat/k2-offline-assistant-2.6) | 推荐最新 | 离线助手 v2 + 断网优先待机 + 12 台网络电台 |
| [`feat/k2-local-asr-2.6`](https://github.com/Liwuyuee/xiaozhi-esp32-local/tree/feat/k2-local-asr-2.6) | 保留基线 | 早期 3 指令 2.6.0 离线语音稳定版 |
| [`master`](https://github.com/Liwuyuee/xiaozhi-esp32-local/tree/master) | 主页文档 | 同步新版 README，保留历史源码 |

<div align="center">

---

基于 <a href="https://github.com/78/xiaozhi-esp32">小智 ESP32</a> 与 <a href="https://github.com/espressif/esp-sr">ESP-SR</a> · <a href="https://github.com/Liwuyuee/esp32-voice-cloner">配套声音克隆工具</a> · <a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/blob/feat/k2-offline-assistant-2.6/LICENSE">MIT 许可</a>

</div>
