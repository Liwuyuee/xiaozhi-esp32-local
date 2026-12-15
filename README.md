# xiaozhi-esp32-local — 离线语音命令 & 声纹识别扩展

[![License: MIT](https://img.shields.io/badge/License-MIT-yellow.svg)](https://opensource.org/licenses/MIT)
[![ESP-IDF](https://img.shields.io/badge/ESP--IDF-v5.4%2B-blue)](https://github.com/espressif/esp-idf)
[![Platform](https://img.shields.io/badge/Platform-ESP32--S3-orange)](https://www.espressif.com/)
[![Stars](https://img.shields.io/github/stars/Liwuyuee/xiaozhi-esp32-local)](https://github.com/Liwuyuee/xiaozhi-esp32-local)

**基于 [xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) 开源项目，适配 ICECAT K2 开发板，深度体验端云协同 AI 语音交互。**

---

## 版本与当前状态

| 项 | 说明 |
|---|---|
| 固件基线 | 上游 **xiaozhi-esp32 v2.2.2**（本仓库 `master`） |
| 硬件平台 | **ICECAT K2**（ESP32-S3 + 8MB PSRAM + 16MB Flash + OV2640） |
| 开发框架 | **ESP-IDF 5.4+**（推荐 5.5）+ FreeRTOS |
| 大模型 | DeepSeek V3.2（云端） |
| 跟进新版本 | 本仓库另有 `upgrade-to-v2.6` 分支在跟进上游 v2.6（实验性） |

> 📌 说明：上游 xiaozhi-esp32 目前已经更新到 v2.6.x；本仓库 `master` 仍以 **v2.2.2** 为基线（含下面的离线语音命令扩展）。若只需要上游最新功能，请直接看上游主线。

### 近期更新（master）
- 重写 README：补齐**已验证环境 / 硬件接线 / menuconfig 路径 / MultiNet 模型与分区 / 从零编译烧录 / 断网说明 / 常见日志**等复现所需信息。
- 把离线识别模块 `local_asr_.Initialize()` **提前到 `board.StartNetwork()` 之前**，避免无网络时初始化被拖后。
- 已知限制：「完全无 Wi-Fi 首次开机」仍会进入配网模式（见下文「完全断网 vs 服务器不可用」），欢迎 PR 改进。

---

## 已验证的开发环境

| 组件 | 版本 / 说明 |
|---|---|
| ESP-IDF | **v5.4 及以上**（上游 v2.2.2 的要求；建议 **v5.5**）。不要用 IDF 6.x（那是上游 v2.6 才切换的） |
| 目标芯片 | `esp32s3` |
| Python | 3.x（ESP-IDF 自带环境即可） |
| 依赖组件 | 由 `idf_component.yml` + Component Manager 自动拉取（含 ESP-SR） |

---

## 硬件与接线（ICECAT K2）

| 组件 | 型号 |
|---|---|
| 主控 | ESP32-S3（双核 Xtensa LX7 @ 240MHz） |
| PSRAM / Flash | 8MB PSRAM / 16MB Flash |
| 音频 ADC | ES7210（地址 0x82） |
| 音频 DAC | ES8311（默认地址） |
| IO 扩展 | PCA9557（0x19） |
| 麦克风 | ZTS6216 MEMS 硅麦 |
| 扬声器 | 8Ω / 3W |
| 电池 | 3.7V / 1000mAh 锂电池 |
| 摄像头 | OV2640 |
| 屏幕 | ST7789 320×240 |

**引脚（以 `main/boards/icecat-k2/config.h` 为准）**

| 功能 | 引脚 |
|---|---|
| I2C（codec/PCA9557） | SDA=GPIO1, SCL=GPIO2 |
| I2S 音频 | MCLK=48, WS=14, BCLK=13, DIN=12, DOUT=45 |
| 显示屏 SPI | MOSI=40, SCLK=41, DC=39, CS=NC, 背光=42 |
| 按键 | BOOT=0（对话/配网），VOL+=47，VOL−=38 |
| LED | GPIO21 |
| 摄像头 | XCLK=8, SIOD=1, SIOC=2, VSYNC=3, HREF=46, PCLK=16, D0~D7=7/5/4/6/15/17/18/9 |
| 电源检测 | GPIO11（充电/电池 ADC） |

> ⚠️ 注意：如果给**别的板子**用，请不要改已有板子的引脚；请新建自己的 board 目录 / 用 `config.json` 的 `builds` 变体（原因见上游 `docs/custom-board.md`：板型标识影响 OTA 通道）。

---

## 从零编译与烧录

```bash
# 1) 安装 ESP-IDF 5.4+（推荐 5.5，如 v5.5）
source /path/to/esp-idf/export.sh

# 2) 克隆本仓库
git clone https://github.com/Liwuyuee/xiaozhi-esp32-local.git
cd xiaozhi-esp32-local

# 3) 选择目标芯片
idf.py set-target esp32s3

# 4) menuconfig：选板 + 确认离线识别开关
idf.py menuconfig
#   Xiaozhi Assistant -> Board Type -> ICECAT K2   (CONFIG_BOARD_TYPE_ICECAT_K2)
#   Xiaozhi Assistant -> Enable Offline Voice Command Recognition (默认 y)
#   （可选）Offline listening window / Command detection confidence

# 5) 编译
idf.py build

# 6) 烧录 + 看串口日志（COM 口换成你的）
idf.py -p COM3 flash monitor
```

> 分区表使用 **v2**（`partitions/v2/16m.csv`，16MB Flash：app 6M+6M + `assets` 8M）。

### menuconfig 关键项（文字说明，代替截图）
- **Board Type**：`Xiaozhi Assistant → Board Type → ICECAT K2`（`CONFIG_BOARD_TYPE_ICECAT_K2`）
- **离线识别**：`Xiaozhi Assistant → Enable Offline Voice Command Recognition`（`CONFIG_LOCAL_ASR_ENABLE`，默认 y）
  - 窗口：`LOCAL_ASR_DURATION_MS`（默认 4000ms）
  - 阈值：`LOCAL_ASR_THRESHOLD`（默认 30）

---

## 离线语音命令（Local ASR）与 MultiNet 模型

- 实现位置：`main/local_asr/`（`LocalAsr` 类，封装 ESP-SR **MultiNet** 命令识别）。
- 支持命令（10 条）：

| 指令(拼音) | 功能 |
|---|---|
| da kai deng | 打开灯 |
| guan bi deng | 关闭灯 |
| da kai feng shang | 打开风扇 |
| guan bi feng shang | 关闭风扇 |
| zhan ting | 暂停 |
| ji xu | 继续 |
| da sheng dian | 大点声 |
| xiao sheng dian | 小点声 |
| xian zai shi jian | 现在时间 |
| guan bi | 关闭 |

### MultiNet 模型需要额外下载吗？放哪个分区？
- **通常不需要手动下载**：ESP-SR 组件由 Component Manager 自动拉取；构建脚本 `scripts/build_default_assets.py` 会把 ESP-SR 的 wakenet / multinet 模型打包成 **`srmodels.bin`**，放进 **`assets`（SPIFFS）分区**（`partitions/v2/16m.csv`：assets @ `0x800000`，8MB）。
- `LocalAsr::Initialize()` 会从 `assets` 分区读取 `srmodels.bin`（`Assets::GetAssetData("srmodels.bin")`）。
- 如果启动日志出现：
  `Offline Local ASR not available (no ESP-SR multinet model found)`
  → 说明 assets 里没有 multinet 模型。请检查：① `menuconfig` 里 ESP-SR / 唤醒词 配置是否包含 MultiNet 中文模型；② 是否为自定义 assets（自定义 assets 需要自己把 `srmodels.bin` 打进去）。

---

## 完全断网 vs 服务器不可用（重要）

| 场景 | 现象 / 行为 |
|---|---|
| 已配网，但**服务器不可用**（网络在、服务器连不上） | 唤醒后音频通道连接失败 → 自动进入**离线命令模式**（屏幕显示 `Offline`，~4s 窗口，10 条命令），超时/完成回 idle |
| **完全断网 / 从未配网首次开机** | 设备优先进入 **Wi-Fi 配网模式**（热点 `Xiaozhi-xxxx`，浏览器访问 `http://192.168.4.1`），**不会直接进入离线命令模式**；需要先配网 |

- 首次使用建议**联网接入官方服务完成激活一次**；之后服务器不可用时可用上面的离线命令。
- 本版已把 `local_asr_.Initialize()` 移到 `board.StartNetwork()` 之前（不依赖网络）；但「完全无 Wi-Fi 首启直接离线命令」仍需额外支持与真机测试 —— 已知限制，欢迎 PR/反馈。

---

## 常见故障 & 串口日志

| 日志 / 现象 | 含义与处理 |
|---|---|
| 屏幕提示「配网模式：手机连接热点 Xiaozhi-xxxx，浏览器访问 http://192.168.4.1」 | 正在 Wi-Fi 配网 AP 模式：连热点→浏览器访问→填 Wi-Fi |
| `Offline Local ASR not available (no ESP-SR multinet model found)` | assets 里没有 `srmodels.bin` / 没选 MultiNet 模型 → 见上一节 |
| `Entering offline listening mode` | 已进入离线命令模式（正常） |
| `Failed to receive server hello` | 连上 MQTT 但没收到服务端 hello（10s 超时）→ 检查网络/服务端 |
| `MQTT: Received audio packet with wrong sequence` | 偶发 UDP 包序警告，通常不影响对话 |
| `EmojiCollection: Emoji not found: xxx` | 表情资源缺失，通常不影响使用 |
| `idf.py set-target` 报找不到 `managed_components` 里的文件 | 本地组件缓存不完整 → 删 `build/`、`managed_components/`、`dependencies.lock` 后重新 `idf.py set-target` |

---

## 已实现功能 / 待开发

### 已实现（端侧）
- ESP-SR 离线语音唤醒（自定义唤醒词）
- I2S + DMA 音频采集（16kHz/16bit）、Opus 编解码
- WebSocket / MQTT 双协议通信
- **离线语音命令识别（Local ASR 扩展，10 条命令 + 断网降级）**
- 低功耗自动休眠（3 分钟超时）
- 显示 + 表情、按键/音量控制、摄像头（OV2640）

### 云侧（已实际体验，非本仓库开发）
声纹识别（3D Speaker）、声音克隆（CosyVoice）、DeepSeek V3.2、流式 TTS、SenseVoice 多语言识别。

### 待开发 / 已知限制
- **完全无 Wi-Fi 首次开机直接使用离线命令**（目前仍先进入配网模式）
- 自定义/更多离线命令词（当前为固定 10 条拼音）
- 预编译 Release 固件（见下）

---

## 系统架构

```
用户说出唤醒词
  → ESP-SR 端侧唤醒检测
  → 与云端建立 WebSocket 连接
  → I2S+DMA 采集音频 → Opus 编码 → 上传
  → 云端: ASR 转文字 → LLM 理解 → TTS 合成
  → 音频下发 → Opus 解码 → I2S 播放
  → 完成语音交互闭环
```

核心模块：`main/application.cc`（主循环/状态机）、`main/audio/`、`main/local_asr/`（新增离线 ASR）、`main/protocols/`（WebSocket/MQTT）、`main/display/`、`main/boards/`（70+ 板型）。

---

## 我的贡献

### 1. 离线语音命令识别（Local ASR）
实现代码在 `main/local_asr/`。

| 文件 | 改动内容 |
|---|---|
| `main/local_asr/local_asr.cc/h` | 新增 LocalAsr 类，封装 ESP-SR multinet 命令识别 |
| `main/audio/audio_service.h/cc` | 新增 `AS_EVENT_LOCAL_ASR_RUNNING` 事件 + 音频路由 |
| `main/application.h/cc` | 新增离线模式状态管理与命令执行逻辑 |
| `main/device_state.h` | 新增 `kDeviceStateOfflineListening` 状态 |
| `main/Kconfig.projbuild` | 新增 `LOCAL_ASR_ENABLE` 等菜单配置项 |

### 2. 配套工具：ESP32 Voice Cloner
独立开发的声音克隆工具链：「浏览器录音 → AI 克隆 → 部署到 ESP32」。
📍 [github.com/Liwuyuee/esp32-voice-cloner](https://github.com/Liwuyuee/esp32-voice-cloner)

### 3. 硬件适配与系统测试
- 完成 ICECAT K2 开发板的系统移植和驱动调试
- 完成分场景、分距离的性能测试（唤醒率/功耗/稳定性）

---

## 测试数据（开发者自测）

| 指标 | 测试结果 |
|---|---|
| 1m 安静环境唤醒率 | 99% |
| 3m 安静环境唤醒率 | 97% |
| 3m 强噪音唤醒率（优化后） | 82%+ |
| 端到端响应时间 | 650-710ms |
| 待机电流 | 8.5mA |
| 待机续航（1000mAh） | 约 117h |

---

## Release / 预编译固件

- **本仓库暂未提供预编译 Release 固件**；请按上面的「从零编译与烧录」自行构建。
- 如需预编译固件，欢迎在 Issue 里提出需求。

---

## 致谢

- [xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) — 虾哥开源项目
- [xiaozhi-esp32-server](https://github.com/xinnan-tech/xiaozhi-esp32-server) — 后端服务器
- [ESP-SR](https://github.com/espressif/esp-sr) — 乐鑫语音识别框架
- [ESP-IDF](https://github.com/espressif/esp-idf) — 乐鑫 IoT 开发框架

## License

MIT License
