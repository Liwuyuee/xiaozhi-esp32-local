#include "local_asr.h"

#include <esp_log.h>
#include <esp_mn_speech_commands.h>
#include <esp_timer.h>

#define TAG "LocalAsr"

const LocalAsr::CommandDef LocalAsr::kCommands[] = {
    {kCmdVolumeUp, "da dian sheng", "大点声"},
    {kCmdVolumeDown, "xiao dian sheng", "小点声"},
    {kCmdMute, "jing yin", "静音"},
    {kCmdUnmute, "hui fu yin liang", "恢复音量"},
    {kCmdBrightnessUp, "liang yi dian", "亮一点"},
    {kCmdBrightnessDown, "an yi dian", "暗一点"},
    {kCmdScreenOff, "xi ping", "熄屏"},
    {kCmdScreenOn, "liang ping", "亮屏"},
    {kCmdCurrentTime, "xian zai shi jian", "现在时间"},
    {kCmdBatteryLevel, "hai you duo shao dian", "还有多少电"},
    {kCmdTimer5Min, "dao ji shi wu fen zhong", "倒计时五分钟"},
    {kCmdTimerCancel, "qu xiao dao ji shi", "取消倒计时"},
    {kCmdRadioPlay, "da kai shou yin ji", "打开收音机"},
    {kCmdRadioNext, "huan ge tai", "换个台"},
    {kCmdRadioStop, "guan bi shou yin ji", "关闭收音机"},
};

const int LocalAsr::kCommandCount = sizeof(kCommands) / sizeof(kCommands[0]);

LocalAsr::~LocalAsr() {
    if (data_) {
        esp_mn_commands_free();
        model_->destroy(data_);
    }
}

bool LocalAsr::Preload(srmodel_list_t* models) {
    // The audio input task owns this instance. WakeNet never uses the global MN registry.
    if (data_ && samples_ > 0) {
        return true;
    }
    const int64_t start_us = esp_timer_get_time();
    auto name = models ? esp_srmodel_filter(models, ESP_MN_PREFIX, "cn") : nullptr;
    if (!name || !(model_ = esp_mn_handle_from_name(name))) {
        ESP_LOGE(TAG, "Missing Chinese MultiNet model");
        return false;
    }
    data_ = model_->create(name, CONFIG_LOCAL_ASR_DURATION_MS);
    if (!data_) {
        ESP_LOGE(TAG, "Failed to create MultiNet model %s", name);
        return false;
    }
    model_->set_det_threshold(data_, CONFIG_LOCAL_ASR_THRESHOLD / 100.0f);
    if (esp_mn_commands_alloc(model_, data_) != ESP_OK) {
        ESP_LOGE(TAG, "Failed to allocate MultiNet commands");
        model_->destroy(data_);
        data_ = nullptr;
        return false;
    }
    for (const auto& cmd : kCommands) {
        if (esp_mn_commands_add(cmd.id, cmd.phrase) != ESP_OK) {
            ESP_LOGE(TAG, "Invalid command id=%d phrase=%s", cmd.id, cmd.phrase);
            esp_mn_commands_free();
            model_->destroy(data_);
            data_ = nullptr;
            return false;
        }
    }
    if (esp_mn_commands_update() != nullptr) {
        ESP_LOGE(TAG, "MultiNet rejected the local command list");
        esp_mn_commands_free();
        model_->destroy(data_);
        data_ = nullptr;
        return false;
    }
    samples_ = model_->get_samp_chunksize(data_);
    if (samples_ <= 0) {
        ESP_LOGE(TAG, "Invalid MultiNet chunk size: %d", samples_);
        esp_mn_commands_free();
        model_->destroy(data_);
        data_ = nullptr;
        samples_ = 0;
        return false;
    }
    ESP_LOGI(TAG, "Preloaded %d commands in %lld ms (chunk=%d samples)", kCommandCount,
             static_cast<long long>((esp_timer_get_time() - start_us) / 1000), samples_);
    return true;
}

bool LocalAsr::Start(srmodel_list_t* models, int duration_ms) {
    if (!Preload(models)) {
        return false;
    }
    const int effective_duration_ms = duration_ms > 0 ? duration_ms : CONFIG_LOCAL_ASR_DURATION_MS;
    model_->clean(data_);
    ESP_LOGI(TAG, "Ready: %d commands, %d samples, %d ms", kCommandCount, samples_,
             effective_duration_ms);
    deadline_ = esp_timer_get_time() + effective_duration_ms * 1000LL;
    return true;
}

int LocalAsr::Feed(std::vector<int16_t>& pcm) {
    if (esp_timer_get_time() >= deadline_) {
        return kTimeout;
    }
    if (pcm.size() != static_cast<size_t>(samples_)) {
        return kPending;
    }
    auto state = model_->detect(data_, pcm.data());
    if (state == ESP_MN_STATE_DETECTED) {
        auto result = model_->get_results(data_);
        if (result && result->num > 0) {
            int id = result->command_id[0];
            if (id >= 1 && id <= kCommandCount) {
                ESP_LOGI(TAG, "Matched id=%d prob=%.3f", id, result->prob[0]);
                return id;
            }
        }
        model_->clean(data_);
    } else if (state == ESP_MN_STATE_TIMEOUT) {
        return kTimeout;
    }
    return kPending;
}
