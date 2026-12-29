#pragma once

#include <esp_mn_iface.h>
#include <esp_mn_models.h>
#include <model_path.h>
#include <vector>

class LocalAsr {
public:
    enum CommandId : int {
        kCmdVolumeUp = 1,
        kCmdVolumeDown = 2,
        kCmdMute = 3,
        kCmdUnmute = 4,
        kCmdBrightnessUp = 5,
        kCmdBrightnessDown = 6,
        kCmdScreenOff = 7,
        kCmdScreenOn = 8,
        kCmdCurrentTime = 9,
        kCmdBatteryLevel = 10,
        kCmdTimer5Min = 11,
        kCmdTimerCancel = 12,
        kCmdRadioPlay = 13,
        kCmdRadioNext = 14,
        kCmdRadioStop = 15,
    };

    struct CommandDef {
        int id;
        const char* phrase;
        const char* display;
    };
    static const CommandDef kCommands[];
    static const int kCommandCount;
    static constexpr int kTimeout = 0;
    static constexpr int kPending = -1;
    static constexpr int kUnavailable = -2;

    LocalAsr() = default;
    LocalAsr(const LocalAsr&) = delete;
    LocalAsr& operator=(const LocalAsr&) = delete;
    ~LocalAsr();
    bool Preload(srmodel_list_t* models);
    bool Start(srmodel_list_t* models, int duration_ms = CONFIG_LOCAL_ASR_DURATION_MS);
    bool IsReady() const { return data_ != nullptr && samples_ > 0; }
    int GetFeedSize() const { return samples_; }
    int Feed(std::vector<int16_t>& pcm);

private:
    const esp_mn_iface_t* model_ = nullptr;
    model_iface_data_t* data_ = nullptr;
    int samples_ = 0;
    int64_t deadline_ = 0;
};
