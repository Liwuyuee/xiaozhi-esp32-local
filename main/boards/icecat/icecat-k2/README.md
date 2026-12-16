# Icecat K2

ESP32-S3 AI voice assistant board (Wi-Fi variant).

## Hardware

- MCU: ESP32-S3 (with PSRAM)
- Audio: ES8311 (speaker) + ES7210 (dual mic) over I2S, PCA9557 IO expander (addr 0x19)
- Display: ST7789 320x240 over SPI3 (DC=39, MOSI=40, SCLK=41, backlight=42, active-low)
- Camera: DVP parallel camera
- Buttons: BOOT (GPIO0), volume up (GPIO47), volume down (GPIO38)
- LED: GPIO21
- Power: charging detect on GPIO11 (active-low), battery ADC channel 9

Port notes: this board was carried over from the vendor's v2.2.2 tree and adapted to
the current `Board` interface (Wi-Fi only). Device-side AEC is enabled.

## Build

```
python scripts/build.py icecat/icecat-k2 --name icecat-k2 --language zh-CN
```

## Local voice commands

Use the Chinese build above. At idle, double-click BOOT to listen locally for
four seconds. A failed attempt to open the audio channel also starts local
listening. Single click and long press keep their original functions.
WakeNet handles “你好小智”. MultiNet recognizes “大点声”, “小点声” and
“现在时间” locally. The clock must have synchronized once. The other seven
phrases have no actuator binding and return an unsupported message.
Flash the matching application and assets together.
