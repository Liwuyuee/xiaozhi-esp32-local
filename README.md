<h1 align="center">小智 · K2 离线语音</h1>

<p align="center">说「你好小智」在线对话，双击 BOOT 在本机调音量、查时间。</p>

<p align="center">
  <a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/tree/feat/k2-local-asr-2.6">2.6.0 源码</a> ·
  <a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/tree/feat/k2-local-asr-2.6/main/boards/icecat/icecat-k2">硬件与引脚</a> ·
  <a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/tree/feat/k2-local-asr-2.6/main/local_asr/local_asr.cc">离线词表</a> ·
  <a href="https://github.com/Liwuyuee/xiaozhi-esp32-local/issues">反馈问题</a>
</p>

> **推荐使用 [K2 2.6.0 实测版](https://github.com/Liwuyuee/xiaozhi-esp32-local/tree/feat/k2-local-asr-2.6)**。当前 `master` 保留旧版代码。下面的命令会直接下载新版，旧版用户可查看[原有接线与构建说明](https://github.com/Liwuyuee/xiaozhi-esp32-local/blob/e1569fcfeb9e0f6c8b2b5b94ce562f051ff142d5/README.md)。

## 试一句

首次开机先完成配网。进入待机后，**双击 BOOT** 打开离线聆听，第一次等约 1.5 秒让模型加载完，再说一句。之后双击即可说话。每次聆听 4 秒，执行完成或超时后回到待机。

| 说什么 | K2 会做什么 |
| :--- | :--- |
| 小点声 | 音量降低 10，最低为 0 |
| 大点声 | 音量提高 10，最高为 100 |
| 现在时间 | 屏幕显示时分。设备还没校时会给出提示 |

联网时也能使用这三条本地指令。想继续聊天，说「你好小智」或单击 BOOT 即可。长按 BOOT 可重新配网。

## 构建中文固件

实测硬件为 **ICECAT K2 Wi-Fi**，配备 ESP32-S3、16 MiB Flash 和 8 MiB PSRAM。请在已激活的 [ESP-IDF 6.1](https://github.com/espressif/esp-idf/tree/release/v6.1) 环境中运行以下命令。

```sh
git clone --single-branch -b feat/k2-local-asr-2.6 https://github.com/Liwuyuee/xiaozhi-esp32-local.git k2
cd k2
python scripts/build.py icecat/icecat-k2 --name icecat-k2 --language zh-CN
```

构建完成后，`build/xiaozhi.bin` 是应用，`build/generated_assets.bin` 包含语音模型和界面资源。更新时请配套使用同一次构建的两个文件。

<details>
<summary>Windows 构建提示</summary>

建议把源码放在较短的英文路径下，例如 `D:\k2`。如果 Ninja 提示命令行过长，可在 PowerShell 中设置 `$env:CMAKE_NINJA_FORCE_RESPONSE_FILE = 'ON'` 后重新构建。

</details>

<details>
<summary>识别机制与实测范围</summary>

- WakeNet 负责「你好小智」，中文 MultiNet7 负责离线命令。设备端回声消除保持开启。
- 词表共 10 条。上表 3 条已在 K2 上执行成功，灯、风扇、暂停、继续和关闭相关的其余 7 条尚未绑定动作。
- 在线语音通道打开失败时会转入本地聆听。这条路径经过模拟测试，首次开机仍需配网。
- 真机验证了在线唤醒、对话、离线命令和超时返回。部分在线对话仍有 UDP 序号跳跃，暂未确定原因。

</details>

---

基于 [小智 ESP32](https://github.com/78/xiaozhi-esp32) 与 [ESP-SR](https://github.com/espressif/esp-sr) · [配套声音克隆工具](https://github.com/Liwuyuee/esp32-voice-cloner) · [MIT 许可](LICENSE)
