#include "radio_player.h"

#include <esp_ae_rate_cvt.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <esp_mp3_dec.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>

#include "board.h"
#include "http.h"
#include "ota.h"
#include "settings.h"

namespace {
constexpr const char* TAG = "RadioPlayer";
constexpr size_t kRingBufferSize = 128 * 1024;
constexpr size_t kPrebufferBytes = 12 * 1024;
constexpr size_t kHttpChunkSize = 2048;
constexpr size_t kDecodeStagingSize = 4096;
constexpr size_t kInitialPcmBufferBytes = 8192;
constexpr int kHttpTimeoutMs = 8000;
constexpr int kMaxRedirects = 3;
constexpr uint32_t kHttpTaskStackSize = 6144;
constexpr uint32_t kDecodeTaskStackSize = 8192;
constexpr UBaseType_t kHttpTaskPriority = 2;
constexpr UBaseType_t kDecodeTaskPriority = 3;

const RadioStation kBuiltinStations[] = {
    {"轻电音放松", "http://ice1.somafm.com/groovesalad-128-mp3"},
    {"助眠白噪音", "http://ice1.somafm.com/dronezone-128-mp3"},
    {"抒情轻音乐", "http://ice1.somafm.com/lush-128-mp3"},
    {"古典音乐台", "http://stream.srg-ssr.ch/m/rsc_de/mp3_128"},
    {"爵士音乐台", "http://stream.srg-ssr.ch/m/rsj/mp3_128"},
    {"英语新闻台", "http://stream.live.vc.bbcmedia.co.uk/bbc_world_service"},
};

std::string ResolveRedirectUrl(const std::string& base_url, const std::string& location) {
    if (location.empty()) {
        return {};
    }
    if (location.rfind("http://", 0) == 0 || location.rfind("https://", 0) == 0) {
        return location;
    }
    if (location.front() == '/') {
        auto scheme_end = base_url.find("://");
        if (scheme_end == std::string::npos) {
            return {};
        }
        auto path_start = base_url.find('/', scheme_end + 3);
        if (path_start == std::string::npos) {
            return base_url + location;
        }
        return base_url.substr(0, path_start) + location;
    }
    return {};
}

size_t SkipId3TagOrGarbage(const uint8_t* data, size_t len) {
    if (len >= 10 && data[0] == 'I' && data[1] == 'D' && data[2] == '3') {
        size_t tag_size = (static_cast<size_t>(data[6] & 0x7f) << 21) |
                          (static_cast<size_t>(data[7] & 0x7f) << 14) |
                          (static_cast<size_t>(data[8] & 0x7f) << 7) |
                          static_cast<size_t>(data[9] & 0x7f);
        return std::min(len, tag_size + 10);
    }
    for (size_t i = 1; i + 1 < len; ++i) {
        if (data[i] == 0xFF && (data[i + 1] & 0xE0) == 0xE0) {
            return i;
        }
    }
    return len > 0 ? len : 0;
}

}  // namespace

RadioPlayer::Session::Session(AudioService& svc, std::string n, std::string u, ErrorCallback cb)
    : audio_service(svc), name(std::move(n)), url(std::move(u)), on_error(std::move(cb)) {}

RadioPlayer::Session::~Session() {
    if (ring_buf != nullptr) {
        if (ring_in_spiram) {
            heap_caps_free(ring_buf);
        } else {
            std::free(ring_buf);
        }
        ring_buf = nullptr;
    }
}

bool RadioPlayer::Session::InitRingBuffer(size_t capacity) {
    ring_buf = static_cast<uint8_t*>(
        heap_caps_malloc(capacity, MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT));
    if (ring_buf != nullptr) {
        ring_in_spiram = true;
    } else {
        ring_buf = static_cast<uint8_t*>(std::malloc(capacity));
        ring_in_spiram = false;
    }
    if (ring_buf == nullptr) {
        return false;
    }
    ring_cap = capacity;
    ring_read = 0;
    ring_write = 0;
    ring_size = 0;
    return true;
}

size_t RadioPlayer::Session::WriteRing(const uint8_t* data, size_t len) {
    size_t written = 0;
    while (written < len) {
        std::unique_lock<std::mutex> lock(buf_mutex);
        buf_cv.wait(lock, [this]() {
            return cancelled.load() || eof.load() || ring_size < ring_cap;
        });
        if (cancelled.load() || eof.load()) {
            break;
        }
        const size_t space = ring_cap - ring_size;
        const size_t to_copy = std::min(space, len - written);
        const size_t first = std::min(to_copy, ring_cap - ring_write);
        std::memcpy(ring_buf + ring_write, data + written, first);
        if (to_copy > first) {
            std::memcpy(ring_buf, data + written + first, to_copy - first);
        }
        ring_write = (ring_write + to_copy) % ring_cap;
        ring_size += to_copy;
        written += to_copy;
        buf_cv.notify_all();
    }
    return written;
}

size_t RadioPlayer::Session::ReadRing(uint8_t* dst, size_t max_len, size_t min_start_bytes) {
    std::unique_lock<std::mutex> lock(buf_mutex);
    buf_cv.wait(lock, [this, min_start_bytes]() {
        return cancelled.load() || eof.load() ||
               ring_size >= (min_start_bytes > 0 ? min_start_bytes : 1);
    });
    if (cancelled.load() || ring_size == 0) {
        return 0;
    }
    const size_t to_copy = std::min(max_len, ring_size);
    const size_t first = std::min(to_copy, ring_cap - ring_read);
    std::memcpy(dst, ring_buf + ring_read, first);
    if (to_copy > first) {
        std::memcpy(dst + first, ring_buf, to_copy - first);
    }
    ring_read = (ring_read + to_copy) % ring_cap;
    ring_size -= to_copy;
    buf_cv.notify_all();
    return to_copy;
}

void RadioPlayer::Session::NotifyError(const std::string& reason) {
    if (cancelled.load() || error_reported.exchange(true)) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(state_mutex);
        error_reason = reason;
    }
    if (on_error) {
        on_error(reason);
    }
}

RadioPlayer::RadioPlayer(AudioService& audio_service) : audio_service_(audio_service) {
    Settings settings("wifi", false);
    current_index_ = settings.GetInt("radio_idx", 0);
}

RadioPlayer::~RadioPlayer() { Stop(400); }

std::vector<RadioStation> RadioPlayer::GetStations() const {
    std::vector<RadioStation> stations;
    Settings settings("wifi", false);
    std::string custom_url = settings.GetString("radio_url");
    if (!custom_url.empty() && Ota::IsValidUrl(custom_url)) {
        stations.push_back({"自定义电台", std::move(custom_url)});
    }
    for (const auto& s : kBuiltinStations) {
        stations.push_back(s);
    }
    return stations;
}

int RadioPlayer::GetCurrentIndex() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return current_index_;
}

std::string RadioPlayer::GetCurrentName() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return current_name_;
}

std::string RadioPlayer::GetCurrentUrl() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return current_url_;
}

uint32_t RadioPlayer::GetDecodedFrames() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return session_ ? session_->decoded_frames.load() : 0;
}

bool RadioPlayer::IsPlaying() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return session_ != nullptr && !session_->cancelled.load() &&
           session_->active_tasks.load() > 0;
}

bool RadioPlayer::StartStation(int index, ErrorCallback on_error) {
    auto stations = GetStations();
    if (stations.empty()) {
        return false;
    }
    if (index < 0) {
        index = GetCurrentIndex();
    }
    const int normalized = ((index % static_cast<int>(stations.size())) +
                            static_cast<int>(stations.size())) %
                           static_cast<int>(stations.size());
    Settings settings("wifi", true);
    settings.SetInt("radio_idx", normalized);
    return StartInternal(normalized, stations[normalized].name, stations[normalized].url,
                         std::move(on_error));
}

bool RadioPlayer::StartCustomUrl(const std::string& name, const std::string& url,
                                 ErrorCallback on_error) {
    if (url.empty() || !Ota::IsValidUrl(url)) {
        return false;
    }
    return StartInternal(-1, name.empty() ? "自定义电台" : name, url, std::move(on_error));
}

bool RadioPlayer::NextStation(ErrorCallback on_error) {
    auto stations = GetStations();
    if (stations.empty()) {
        return false;
    }
    const int next = (GetCurrentIndex() + 1) % static_cast<int>(stations.size());
    return StartStation(next, std::move(on_error));
}

void RadioPlayer::Stop(int wait_ms) {
    std::shared_ptr<Session> old_session;
    {
        std::lock_guard<std::mutex> lock(mutex_);
        old_session = std::move(session_);
    }
    if (!old_session) {
        return;
    }
    old_session->cancelled.store(true);
    old_session->buf_cv.notify_all();
    audio_service_.ResetDecoder();

    int waited = 0;
    while (old_session->active_tasks.load() > 0 && waited < wait_ms) {
        vTaskDelay(pdMS_TO_TICKS(10));
        waited += 10;
    }
    if (old_session->active_tasks.load() > 0) {
        ESP_LOGW(TAG, "Radio tasks still unwinding after %d ms (remaining=%d)", waited,
                 old_session->active_tasks.load());
    }
}

bool RadioPlayer::StartInternal(int index, const std::string& name, const std::string& url,
                                ErrorCallback on_error) {
    Stop(400);

    auto session = std::make_shared<Session>(audio_service_, name, url, std::move(on_error));
    if (!session->InitRingBuffer(kRingBufferSize)) {
        ESP_LOGE(TAG, "Failed to allocate %u-byte radio ring buffer",
                 static_cast<unsigned>(kRingBufferSize));
        return false;
    }

    session->active_tasks.store(2);
    {
        std::lock_guard<std::mutex> lock(mutex_);
        session_ = session;
        if (index >= 0) {
            current_index_ = index;
        }
        current_name_ = name;
        current_url_ = url;
    }

    auto* http_holder = new std::shared_ptr<Session>(session);
    auto* dec_holder = new std::shared_ptr<Session>(session);

    BaseType_t http_ok = xTaskCreate(HttpTaskEntry, "radio_http", kHttpTaskStackSize, http_holder,
                                     kHttpTaskPriority, nullptr);
    if (http_ok != pdPASS) {
        delete http_holder;
        session->active_tasks.fetch_sub(1);
    }

    BaseType_t dec_ok = xTaskCreate(DecodeTaskEntry, "radio_dec", kDecodeTaskStackSize, dec_holder,
                                    kDecodeTaskPriority, nullptr);
    if (dec_ok != pdPASS) {
        delete dec_holder;
        session->active_tasks.fetch_sub(1);
    }

    if (http_ok != pdPASS || dec_ok != pdPASS) {
        ESP_LOGE(TAG, "Failed to create radio tasks (http=%d dec=%d)", static_cast<int>(http_ok),
                 static_cast<int>(dec_ok));
        Stop(400);
        return false;
    }

    ESP_LOGI(TAG, "Starting radio [%d] %s -> %s (ring=%u %s)", index, name.c_str(), url.c_str(),
             static_cast<unsigned>(kRingBufferSize), session->ring_in_spiram ? "PSRAM" : "HEAP");
    return true;
}

void RadioPlayer::HttpTaskEntry(void* arg) {
    auto* holder = static_cast<std::shared_ptr<Session>*>(arg);
    auto session = *holder;
    delete holder;
    RunHttpTask(std::move(session));
    vTaskDelete(nullptr);
}

void RadioPlayer::DecodeTaskEntry(void* arg) {
    auto* holder = static_cast<std::shared_ptr<Session>*>(arg);
    auto session = *holder;
    delete holder;
    RunDecodeTask(std::move(session));
    vTaskDelete(nullptr);
}

void RadioPlayer::RunHttpTask(std::shared_ptr<Session> session) {
    std::string current_url = session->url;
    bool opened_ok = false;
    std::unique_ptr<Http> http;

    auto network = Board::GetInstance().GetNetwork();
    if (!network) {
        session->http_failed.store(true);
        session->eof.store(true);
        session->buf_cv.notify_all();
        session->NotifyError("网络不可用");
        session->active_tasks.fetch_sub(1);
        return;
    }

    for (int redirect = 0; redirect <= kMaxRedirects && !session->cancelled.load(); ++redirect) {
        http = network->CreateHttp(0);
        if (!http) {
            break;
        }
        http->SetTimeout(kHttpTimeoutMs);
        http->SetHeader("Icy-MetaData", "0");
        http->SetHeader("Accept", "audio/mpeg, */*");
        http->SetHeader("User-Agent", "XiaozhiRadio/1.0");
        auto opened = http->Open("GET", current_url);
        if (!opened) {
            ESP_LOGE(TAG, "Radio HTTP open failed: %s", opened.error().ToString().c_str());
            break;
        }
        auto status = http->GetStatusCode();
        if (!status) {
            ESP_LOGE(TAG, "Radio HTTP status failed: %s", status.error().ToString().c_str());
            break;
        }
        if (*status == 301 || *status == 302 || *status == 307 || *status == 308) {
            std::string location = http->GetResponseHeader("Location");
            http->Close();
            http.reset();
            std::string next_url = ResolveRedirectUrl(current_url, location);
            if (next_url.empty() || !Ota::IsValidUrl(next_url)) {
                ESP_LOGE(TAG, "Invalid redirect location: %s", location.c_str());
                break;
            }
            ESP_LOGI(TAG, "Radio redirect (%d) -> %s", *status, next_url.c_str());
            current_url = std::move(next_url);
            continue;
        }
        if (*status < 200 || *status >= 300) {
            ESP_LOGE(TAG, "Radio HTTP status %d", *status);
            break;
        }
        ESP_LOGI(TAG, "Radio HTTP %d connected (%s)", *status,
                 http->GetResponseHeader("Content-Type").c_str());
        opened_ok = true;
        break;
    }

    if (!opened_ok || !http) {
        if (http) {
            http->Close();
            http.reset();
        }
        session->http_failed.store(true);
        session->eof.store(true);
        session->buf_cv.notify_all();
        session->NotifyError("电台连接失败");
        session->active_tasks.fetch_sub(1);
        return;
    }

    std::vector<uint8_t> chunk(kHttpChunkSize);
    while (!session->cancelled.load()) {
        auto read_res = http->Read(reinterpret_cast<char*>(chunk.data()), chunk.size());
        if (!read_res) {
            if (!session->cancelled.load()) {
                ESP_LOGW(TAG, "Radio HTTP read error: %s", read_res.error().ToString().c_str());
                session->http_failed.store(true);
            }
            break;
        }
        if (*read_res == 0) {
            ESP_LOGI(TAG, "Radio HTTP stream ended");
            break;
        }
        if (session->WriteRing(chunk.data(), static_cast<size_t>(*read_res)) == 0 &&
            session->cancelled.load()) {
            break;
        }
    }

    http->Close();
    http.reset();
    session->eof.store(true);
    session->buf_cv.notify_all();
    session->active_tasks.fetch_sub(1);
}

void RadioPlayer::RunDecodeTask(std::shared_ptr<Session> session) {
    void* mp3_dec = nullptr;
    esp_ae_rate_cvt_handle_t resampler = nullptr;
    uint32_t resampler_src_rate = 0;
    const uint32_t target_rate =
        static_cast<uint32_t>(session->audio_service.GetOutputSampleRate());

    auto cleanup = [&]() {
        if (resampler != nullptr) {
            esp_ae_rate_cvt_close(resampler);
            resampler = nullptr;
        }
        if (mp3_dec != nullptr) {
            esp_mp3_dec_close(mp3_dec);
            mp3_dec = nullptr;
        }
    };

    if (esp_mp3_dec_open(nullptr, 0, &mp3_dec) != ESP_AUDIO_ERR_OK || mp3_dec == nullptr) {
        ESP_LOGE(TAG, "Failed to open MP3 decoder");
        session->cancelled.store(true);
        session->buf_cv.notify_all();
        session->NotifyError("MP3解码器初始化失败");
        session->active_tasks.fetch_sub(1);
        return;
    }

    std::vector<uint8_t> staging(kDecodeStagingSize);
    size_t staging_len = 0;
    std::vector<uint8_t> pcm_buf(kInitialPcmBufferBytes);
    bool prebuffered = false;
    uint32_t consecutive_errors = 0;

    while (!session->cancelled.load()) {
        if (staging_len < staging.size()) {
            const size_t min_bytes = prebuffered ? 1 : kPrebufferBytes;
            const size_t got = session->ReadRing(staging.data() + staging_len,
                                                 staging.size() - staging_len, min_bytes);
            if (got > 0) {
                prebuffered = true;
                staging_len += got;
            } else if (staging_len == 0) {
                if (session->eof.load()) {
                    if (!session->cancelled.load() && session->decoded_frames.load() == 0) {
                        session->NotifyError("电台无音频数据");
                    } else if (!session->cancelled.load() && session->http_failed.load()) {
                        session->NotifyError("电台连接中断");
                    }
                    break;
                }
                continue;
            }
        }

        if (staging_len == 0) {
            continue;
        }

        // Skip leading ID3 tag cleanly before feeding MP3 decoder.
        if (staging_len >= 10 && staging[0] == 'I' && staging[1] == 'D' && staging[2] == '3') {
            const size_t skip = SkipId3TagOrGarbage(staging.data(), staging_len);
            if (skip > 0) {
                staging_len -= skip;
                std::memmove(staging.data(), staging.data() + skip, staging_len);
                continue;
            }
        }

        esp_audio_dec_in_raw_t raw = {
            .buffer = staging.data(),
            .len = static_cast<uint32_t>(staging_len),
            .consumed = 0,
            .frame_recover = ESP_AUDIO_DEC_RECOVERY_NONE,
        };
        esp_audio_dec_out_frame_t out = {
            .buffer = pcm_buf.data(),
            .len = static_cast<uint32_t>(pcm_buf.size()),
            .needed_size = 0,
            .decoded_size = 0,
        };
        esp_audio_dec_info_t info = {};

        auto ret = esp_mp3_dec_decode(mp3_dec, &raw, &out, &info);
        if (ret == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH && out.needed_size > pcm_buf.size()) {
            pcm_buf.resize(out.needed_size);
            continue;
        }

        if (raw.consumed > 0 && raw.consumed <= staging_len) {
            staging_len -= raw.consumed;
            std::memmove(staging.data(), staging.data() + raw.consumed, staging_len);
        }

        if (ret == ESP_AUDIO_ERR_OK && out.decoded_size > 0 && info.sample_rate > 0) {
            consecutive_errors = 0;
            const int channels = info.channel > 0 ? info.channel : 1;
            const size_t total_samples = out.decoded_size / sizeof(int16_t);
            const size_t mono_samples = total_samples / static_cast<size_t>(channels);
            const int16_t* src = reinterpret_cast<const int16_t*>(pcm_buf.data());

            std::vector<int16_t> mono(mono_samples);
            if (channels == 2) {
                for (size_t i = 0; i < mono_samples; ++i) {
                    mono[i] = static_cast<int16_t>(
                        (static_cast<int32_t>(src[i * 2]) + static_cast<int32_t>(src[i * 2 + 1])) /
                        2);
                }
            } else {
                std::memcpy(mono.data(), src, mono_samples * sizeof(int16_t));
            }

            if (info.sample_rate != target_rate) {
                if (resampler == nullptr || resampler_src_rate != info.sample_rate) {
                    if (resampler != nullptr) {
                        esp_ae_rate_cvt_close(resampler);
                        resampler = nullptr;
                    }
                    esp_ae_rate_cvt_cfg_t cfg = {
                        .src_rate = info.sample_rate,
                        .dest_rate = target_rate,
                        .channel = ESP_AUDIO_MONO,
                        .bits_per_sample = ESP_AUDIO_BIT16,
                        .complexity = 2,
                        .perf_type = ESP_AE_RATE_CVT_PERF_TYPE_SPEED,
                    };
                    if (esp_ae_rate_cvt_open(&cfg, &resampler) == ESP_OK && resampler != nullptr) {
                        resampler_src_rate = info.sample_rate;
                        ESP_LOGI(TAG, "Radio resampler %lu -> %lu Hz",
                                 static_cast<unsigned long>(info.sample_rate),
                                 static_cast<unsigned long>(target_rate));
                    } else {
                        ESP_LOGE(TAG, "Failed to open radio resampler %lu -> %lu",
                                 static_cast<unsigned long>(info.sample_rate),
                                 static_cast<unsigned long>(target_rate));
                    }
                }
                if (resampler != nullptr) {
                    uint32_t max_out = 0;
                    esp_ae_rate_cvt_get_max_out_sample_num(resampler, mono.size(), &max_out);
                    std::vector<int16_t> resampled(max_out);
                    uint32_t actual = max_out;
                    esp_ae_rate_cvt_process(resampler, reinterpret_cast<esp_ae_sample_t>(mono.data()),
                                            mono.size(),
                                            reinterpret_cast<esp_ae_sample_t>(resampled.data()),
                                            &actual);
                    resampled.resize(actual);
                    mono = std::move(resampled);
                }
            }

            if (!session->audio_service.PushPcmToPlaybackQueue(std::move(mono), true)) {
                break;
            }
            const uint32_t count = session->decoded_frames.fetch_add(1) + 1;
            if (count == 1) {
                ESP_LOGI(TAG, "Radio first frame decoded (%lu Hz, %d ch)",
                         static_cast<unsigned long>(info.sample_rate), channels);
            }
        } else if (ret == ESP_AUDIO_ERR_DATA_LACK) {
            if (staging_len == staging.size()) {
                // Full buffer without a valid frame; resync forward.
                const size_t skip = SkipId3TagOrGarbage(staging.data(), staging_len);
                staging_len -= skip;
                std::memmove(staging.data(), staging.data() + skip, staging_len);
            }
            continue;
        } else if (ret != ESP_AUDIO_ERR_OK) {
            ++consecutive_errors;
            if (raw.consumed == 0) {
                const size_t skip = SkipId3TagOrGarbage(staging.data(), staging_len);
                if (skip > 0) {
                    staging_len -= skip;
                    std::memmove(staging.data(), staging.data() + skip, staging_len);
                }
            }
            if (consecutive_errors > 200) {
                ESP_LOGE(TAG, "Too many MP3 decode errors (%lu), stopping radio",
                         static_cast<unsigned long>(consecutive_errors));
                session->NotifyError("电台解码失败");
                break;
            }
        }
    }

    cleanup();
    session->active_tasks.fetch_sub(1);
}
