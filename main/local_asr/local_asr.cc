#include "local_asr.h"

#include <esp_log.h>
#include <esp_mn_speech_commands.h>
#include <esp_timer.h>

#define TAG "LocalAsr"

const LocalAsr::CommandDef LocalAsr::kCommands[] = {
    {1,  "da kai deng",    "打开灯"},
    {2,  "guan bi deng",   "关闭灯"},
    {3,  "da kai feng shan", "打开风扇"},
    {4,  "guan bi feng shan","关闭风扇"},
    {5,  "zhan ting",      "暂停"},
    {6,  "ji xu",          "继续"},
    {7,  "da dian sheng",  "大点声"},
    {8,  "xiao dian sheng","小点声"},
    {9,  "xian zai shi jian", "现在时间"},
    {10, "guan bi",        "关闭"},
};

const int LocalAsr::kCommandCount = sizeof(kCommands) / sizeof(kCommands[0]);

LocalAsr::~LocalAsr() {
    if (data_) {
        esp_mn_commands_free();
        model_->destroy(data_);
    }
}

bool LocalAsr::Start(srmodel_list_t* models) {
    // The audio input task owns this instance. WakeNet never uses the global MN registry.
    if (!data_) {
        auto name = models ? esp_srmodel_filter(models, ESP_MN_PREFIX, "cn") : nullptr;
        if (!name || !(model_ = esp_mn_handle_from_name(name))) {
            ESP_LOGE(TAG, "Missing Chinese MultiNet model");
            return false;
        }
        data_ = model_->create(name, CONFIG_LOCAL_ASR_DURATION_MS);
        if (!data_) {
            return false;
        }
        model_->set_det_threshold(data_, CONFIG_LOCAL_ASR_THRESHOLD / 100.0f);
        if (esp_mn_commands_alloc(model_, data_) != ESP_OK) {
            return false;
        }
        for (const auto& cmd : kCommands) {
            if (esp_mn_commands_add(cmd.id, cmd.phrase) != ESP_OK) {
                ESP_LOGE(TAG, "Invalid command id=%d", cmd.id);
                return false;
            }
        }
        if (esp_mn_commands_update() != nullptr) {
            ESP_LOGE(TAG, "MultiNet rejected the local command list");
            return false;
        }
        samples_ = model_->get_samp_chunksize(data_);
    }
    if (samples_ <= 0) {
        return false;
    }
    model_->clean(data_);
    ESP_LOGI(TAG, "Ready: %d commands, %d samples, %d ms", kCommandCount, samples_,
             CONFIG_LOCAL_ASR_DURATION_MS);
    deadline_ = esp_timer_get_time() + CONFIG_LOCAL_ASR_DURATION_MS * 1000LL;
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
