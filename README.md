<h1 align="center">小智 · K2 离线语音</h1>

<p align="center">说「你好小智」在线对话，断网自动进入离线待机，支持 15 条离线指令与 12 台 Wi-Fi 网络收音机。</p>

<p align="center">
  <a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/tree/feat/k2-offline-assistant-2.6">2.6 离线+电台源码</a> ·
  <a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/releases">固件下载 (Release)</a> ·
  <a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/tree/feat/k2-offline-assistant-2.6/main/boards/icecat/icecat-k2">硬件与引脚</a> ·
  <a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/blob/feat/k2-offline-assistant-2.6/main/local_asr/local_asr.cc">离线词表</a> ·
  <a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/blob/feat/k2-offline-assistant-2.6/main/radio/radio_player.cc">电台列表</a> ·
  <a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/issues">反馈问题</a>
</p>

> **推荐使用 [K2 2.6 离线助手 + 网络电台实测版](https://github.com/Liwuyuee/xiaozhi-esp32-local/tree/feat/k2-offline-assistant-2.6)**（可直接下载 [Release 预编译固件](https://github.com/Liwuyuee/xiaozhi-esp32-local/releases)）。旧版 2.6.0 离线基线保留在 [feat/k2-local-asr-2.6](https://github.com/Liwuyuee/xiaozhi-esp32-local/tree/feat/k2-local-asr-2.6)，当前 `master` 保留早期代码，旧版接线与构建说明见 [历史文档](https://github.com/Liwuyuee/xiaozhi-esp32-local/blob/e1569fcfeb9e0f6c8b2b5b94ce562f051ff142d5/README.md)。

**2.6.0-k2 · ICECAT K2 Wi-Fi · ESP-IDF 6.1**　[上游中文文档](https://github.com/Liwuyuee/xiaozhi-esp32-local/blob/feat/k2-offline-assistant-2.6/README_zh.md) · [English](https://github.com/Liwuyuee/xiaozhi-esp32-local/blob/feat/k2-offline-assistant-2.6/README_en.md) · [日本語](https://github.com/Liwuyuee/xiaozhi-esp32-local/blob/feat/k2-offline-assistant-2.6/README_ja.md)

## 核心亮点

- **15 条中文离线语音命令**：MultiNet7 开机进入待机后后台预加载（约 1.3 s），进入离线聆听播放提示音；音量与亮度支持 3 秒连调窗口；时间与电量支持本地语音播报；内置 5 分钟离线倒计时。
- **断网优先待机与后台自重连**：已配网设备开机 10 秒内连不上 Wi-Fi 自动进入离线待机（不再强制踢回配网），网络恢复后后台自动重连并同步时间；未配网设备在配网界面**双击 BOOT**也可直接进入离线待机；断网时说「你好小智」或单击/双击 BOOT 直接进入离线聆听。
- **12 台 Wi-Fi 网络收音机**：支持 HLS `.m3u8` / MPEG-TS / ADTS AAC / MP3，内置央广、香港凤凰、广东、深圳、香港电台与轻电音共 12 个电台；支持离线语音、MCP 工具（`self.radio.play` / `next` / `stop`）以及配网页面 `192.168.4.1` 自定义电台 URL。听电台时说「你好小智」会安全先停台再进入语音对话。
- **上游 2.6.1 稳定性同步**：合入 7 项已合并上游修复（`#2534` / `#2535` / `#2544` / `#2545` / `#2546` / `#2557` / `#2558`），完整保留设备端 AEC、NSNET2 和实时插话。

## 离线语音指令（15 条）

进入待机后，**双击 BOOT**（或断网时直接说「你好小智」）进入离线聆听：

| 说什么 | K2 会做什么 |
| :--- | :--- |
| 大点声 / 小点声 | 音量 ±10（范围 0–100），支持 3 秒连续调节 |
| 静音 / 恢复音量 | 一键静音或恢复静音前音量 |
| 亮一点 / 暗一点 | 屏幕亮度 ±20，支持 3 秒连续调节 |
| 熄屏 / 亮屏 | 关闭或点亮屏幕背光 |
| 现在时间 | 屏幕显示并用内置语音播报时分；未校时给出提示 |
| 还有多少电 | 屏幕显示并用内置语音播报电量百分比 |
| 倒计时五分钟 / 取消倒计时 | 离线 5 分钟倒计时，到期响铃提醒 |
| 打开收音机 / 换个台 / 关闭收音机 | 需联网；记忆上次电台编号，支持配网页自定义 URL |

## 内置网络电台（12 个）

| 编号 | 名称 | 说明 |
| :--- | :--- | :--- |
| `0` | 中国之声 | 央广 HTTP HLS |
| `1` | 音乐之声 | 央广 HTTP HLS |
| `2` | 经济之声 | 央广 HTTP HLS |
| `3` | 环球资讯 | CRI HTTP HLS |
| `4` | 凤凰资讯 | 香港（国内 CDN HTTP HLS） |
| `5` | 凤凰卫视 | 香港（国内 CDN HTTP HLS） |
| `6` | 广东珠江经济 | 广东 HTTP HLS AAC |
| `7` | 广东交通之声 | 广东 HTTP HLS AAC |
| `8` | 深圳飞扬971 | 深圳 HTTPS HLS |
| `9` | 香港电台1台 | RTHK（需网络可直连香港源） |
| `10` | 香港电台2台 | RTHK（需网络可直连香港源） |
| `11` | 轻电音放松 | SomaFM MP3 |

## 按键交互一览

| 当前状态 | 操作 | 行为 |
| :--- | :--- | :--- |
| 待机 | 单击 BOOT | 联网进入对话；断网进入离线聆听 |
| 待机 | 双击 BOOT | 进入离线聆听 |
| 待机 | 长按 BOOT | 重新进入配网模式 |
| 配网模式 | 双击 BOOT | 退出配网，进入离线待机 |
| 收音机播放中 | 单击 BOOT | 停止收音机 |
| 收音机播放中 | 双击 BOOT | 切换下一台 |
| 收音机播放中 | 「你好小智」 | 安全停台并进入语音对话 |

## 构建与刷写中文固件

实测硬件为 **ICECAT K2 Wi-Fi**，配备 ESP32-S3、16 MiB Flash 和 8 MiB PSRAM。请在已激活的 [ESP-IDF 6.1](https://github.com/espressif/esp-idf/tree/release/v6.1) 环境中运行以下命令：

```sh
git clone --single-branch -b feat/k2-offline-assistant-2.6 https://github.com/Liwuyuee/xiaozhi-esp32-local.git k2
cd k2
python scripts/build.py icecat/icecat-k2 --name icecat-k2 --language zh-CN
```

构建完成后，`build/xiaozhi.bin` 是应用，`build/generated_assets.bin` 包含语音模型和界面资源。首次刷写请配套使用同一次构建的两个文件。

已有 2.6.0 分区与资源（`generated_assets.bin`）的 K2 可直接从 [Releases](https://github.com/Liwuyuee/xiaozhi-esp32-local/releases) 下载 `K2-2.6-offline-radio-v2.bin`，仅刷写 `ota_0`（偏移 `0x20000`），保留原有 Wi-Fi 配网与 `assets` 分区：

```sh
python -m esptool --chip esp32s3 -p COM3 -b 460800 write-flash 0x20000 K2-2.6-offline-radio-v2.bin
```

<details>
<summary>Windows 构建提示</summary>

建议把源码放在较短的英文路径下，例如 `D:\k2`。如果 Ninja 提示命令行过长，可在 PowerShell 中设置 `$env:CMAKE_NINJA_FORCE_RESPONSE_FILE = 'ON'` 后重新构建。

</details>

<details>
<summary>识别机制与实测范围</summary>

- WakeNet 负责「你好小智」，中文 MultiNet7 负责 15 条离线命令。设备端回声消除（AEC）与 NSNET2 降噪保持开启。
- 真机串口日志与自动化测试已验证：冷启动断网待机、真机断网后台自重连、15 条离线词后台预加载、央广 TS / 广东 AAC / 凤凰 TS 电台解码播放与唤醒词安全打断（待机剩余内部 SRAM ~97 KB，电台并发最低 ~68 KB）。
- 旧版 3 指令 2.6.0 离线基线分支 [`feat/k2-local-asr-2.6`](https://github.com/Liwuyuee/xiaozhi-esp32-local/tree/feat/k2-local-asr-2.6) 仍完整保留。

</details>

---

基于 [小智 ESP32](https://github.com/78/xiaozhi-esp32) 与 [ESP-SR](https://github.com/espressif/esp-sr) · [配套声音克隆工具](https://github.com/Liwuyuee/esp32-voice-cloner) · [MIT 许可](https://github.com/Liwuyuee/xiaozhi-esp32-local/blob/feat/k2-offline-assistant-2.6/LICENSE)
