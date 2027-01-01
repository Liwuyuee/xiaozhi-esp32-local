#include "radio_player.h"

#include <esp_aac_dec.h>
#include <esp_ae_rate_cvt.h>
#include <esp_audio_dec_default.h>
#include <esp_audio_simple_dec.h>
#include <esp_audio_simple_dec_default.h>
#include <esp_heap_caps.h>
#include <esp_log.h>
#include <freertos/FreeRTOS.h>
#include <freertos/task.h>

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <mutex>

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
constexpr size_t kMaxPcmBufferBytes = 64 * 1024;
constexpr size_t kMaxPlaylistBytes = 16 * 1024;
constexpr size_t kMaxSeenSegments = 24;
constexpr int kHttpTimeoutMs = 8000;
constexpr int kSegmentTimeoutMs = 6000;
constexpr int kMaxRedirects = 3;
constexpr int kMaxPlaylistErrors = 3;
constexpr int kMaxHttpStreamRetries = 2;
constexpr uint32_t kHttpTaskStackSize = 6144;
constexpr uint32_t kDecodeTaskStackSize = 8192;
constexpr UBaseType_t kHttpTaskPriority = 2;
constexpr UBaseType_t kDecodeTaskPriority = 3;

enum CodecHint : int {
    kCodecAuto = 0,
    kCodecMp3 = 1,
    kCodecAac = 2,
    kCodecTs = 3,
};

const RadioStation kBuiltinStations[] = {
    {"中国之声", "http://ngcdn001.cnr.cn/live/zgzs/index.m3u8"},
    {"音乐之声", "http://ngcdn001.cnr.cn/live/yyzs/index.m3u8"},
    {"经济之声", "http://ngcdn002.cnr.cn/live/jjzs/index.m3u8"},
    {"环球资讯", "http://sk.cri.cn/905.m3u8"},
    {"凤凰资讯", "http://playtv-live.ifeng.com/live/06OLEEWQKN4_audio.m3u8"},
    {"凤凰卫视", "http://playtv-live.ifeng.com/live/06OLEGEGM4G_audio.m3u8"},
    {"广东珠江经济", "http://ls-hw.qtfm.cn/live/1259/64k.m3u8?format=aac"},
    {"广东交通之声", "http://ls-hw.qtfm.cn/live/1262/64k.m3u8?format=aac"},
    {"深圳飞扬971", "https://live.xmcdn.com/live/1271/64.m3u8"},
    {"香港电台1台", "http://stm1.rthk.hk/radio1"},
    {"香港电台2台", "http://stm2.rthk.hk/radio2"},
    {"轻电音放松", "http://ice1.somafm.com/groovesalad-128-mp3"},
};

std::once_flag g_decoders_registered_once;

void EnsureDecodersRegistered() {
    std::call_once(g_decoders_registered_once, []() {
        esp_audio_dec_register_default();
        esp_audio_simple_dec_register_default();
    });
}

std::string ToLowerCopy(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

std::string StripQueryAndFragment(const std::string& url) {
    size_t cut = url.find_first_of("?#");
    return cut == std::string::npos ? url : url.substr(0, cut);
}

bool EndsWith(const std::string& s, const char* suffix) {
    const size_t slen = std::strlen(suffix);
    return s.size() >= slen && s.compare(s.size() - slen, slen, suffix) == 0;
}

bool IsM3u8Url(const std::string& url) {
    return EndsWith(ToLowerCopy(StripQueryAndFragment(url)), ".m3u8");
}

int DetectCodecFromUrlOrContentType(const std::string& url, const std::string& content_type) {
    std::string path = ToLowerCopy(StripQueryAndFragment(url));
    if (EndsWith(path, ".ts")) {
        return kCodecTs;
    }
    if (EndsWith(path, ".aac") || EndsWith(path, ".aacp")) {
        return kCodecAac;
    }
    if (EndsWith(path, ".mp3")) {
        return kCodecMp3;
    }
    std::string ct = ToLowerCopy(content_type);
    if (ct.find("mp2t") != std::string::npos || ct.find("mpegts") != std::string::npos) {
        return kCodecTs;
    }
    if (ct.find("aac") != std::string::npos) {
        return kCodecAac;
    }
    if (ct.find("mpeg") != std::string::npos || ct.find("mp3") != std::string::npos) {
        return kCodecMp3;
    }
    return kCodecAuto;
}

int SniffCodecFromBytes(const uint8_t* data, size_t len) {
    if (len >= 189 && data[0] == 0x47 && data[188] == 0x47) {
        return kCodecTs;
    }
    if (len >= 2 && data[0] == 0xFF && (data[1] & 0xF6) == 0xF0) {
        return kCodecAac;
    }
    return kCodecMp3;
}

std::string ResolveUrl(const std::string& base_url, const std::string& ref) {
    if (ref.empty()) {
        return {};
    }
    if (ref.rfind("http://", 0) == 0 || ref.rfind("https://", 0) == 0) {
        return ref;
    }
    const size_t scheme_end = base_url.find("://");
    if (scheme_end == std::string::npos) {
        return {};
    }
    const std::string scheme = base_url.substr(0, scheme_end);
    if (ref.rfind("//", 0) == 0) {
        return scheme + ":" + ref;
    }
    if (ref.front() == '/') {
        const size_t path_start = base_url.find('/', scheme_end + 3);
        if (path_start == std::string::npos) {
            return base_url + ref;
        }
        return base_url.substr(0, path_start) + ref;
    }
    const std::string clean_base = StripQueryAndFragment(base_url);
    const size_t last_slash = clean_base.rfind('/');
    if (last_slash == std::string::npos || last_slash < scheme_end + 2) {
        return base_url + "/" + ref;
    }
    return clean_base.substr(0, last_slash + 1) + ref;
}

std::unique_ptr<Http> OpenHttpWithRedirects(NetworkInterface* network, const std::string& start_url,
                                            int timeout_ms, const std::atomic<bool>& cancelled,
                                            std::string& final_url, std::string& content_type) {
    std::string current_url = start_url;
    for (int redirect = 0; redirect <= kMaxRedirects && !cancelled.load(); ++redirect) {
        auto http = network->CreateHttp(0);
        if (!http) {
            return nullptr;
        }
        http->SetTimeout(timeout_ms);
        http->SetHeader("Icy-MetaData", "0");
        http->SetHeader("Accept", "audio/mpeg, audio/aac, video/mp2t, application/vnd.apple.mpegurl, */*");
        http->SetHeader("User-Agent", "XiaozhiRadio/1.0");
        auto opened = http->Open("GET", current_url);
        if (!opened) {
            ESP_LOGE(TAG, "Radio HTTP open failed (%s): %s", current_url.c_str(),
                     opened.error().ToString().c_str());
            http->Close();
            return nullptr;
        }
        auto status = http->GetStatusCode();
        if (!status) {
            ESP_LOGE(TAG, "Radio HTTP status failed (%s): %s", current_url.c_str(),
                     status.error().ToString().c_str());
            http->Close();
            return nullptr;
        }
        if (*status == 301 || *status == 302 || *status == 307 || *status == 308) {
            std::string location = http->GetResponseHeader("Location");
            http->Close();
            http.reset();
            std::string next_url = ResolveUrl(current_url, location);
            if (next_url.empty() || !Ota::IsValidUrl(next_url)) {
                ESP_LOGE(TAG, "Invalid redirect location: %s", location.c_str());
                return nullptr;
            }
            ESP_LOGI(TAG, "Radio redirect (%d) -> %s", *status, next_url.c_str());
            current_url = std::move(next_url);
            continue;
        }
        if (*status < 200 || *status >= 300) {
            ESP_LOGE(TAG, "Radio HTTP status %d (%s)", *status, current_url.c_str());
            http->Close();
            return nullptr;
        }
        final_url = current_url;
        content_type = http->GetResponseHeader("Content-Type");
        return http;
    }
    return nullptr;
}

std::string ReadBoundedHttpBody(Http& http, size_t max_bytes, const std::atomic<bool>& cancelled) {
    std::string body;
    body.reserve(std::min<size_t>(max_bytes, 2048));
    char buf[1024];
    while (!cancelled.load() && body.size() < max_bytes) {
        const size_t want = std::min(sizeof(buf), max_bytes - body.size());
        auto n = http.Read(buf, want);
        if (!n || *n <= 0) {
            break;
        }
        body.append(buf, static_cast<size_t>(*n));
    }
    return body;
}

struct ParsedPlaylist {
    bool is_master = false;
    int target_duration_sec = 4;
    std::string first_variant;
    std::vector<std::string> segments;
};

ParsedPlaylist ParseM3u8(const std::string& body, const std::string& base_url) {
    ParsedPlaylist parsed;
    bool next_is_variant = false;
    size_t pos = 0;
    while (pos < body.size()) {
        size_t end = body.find('\n', pos);
        std::string line = (end == std::string::npos) ? body.substr(pos) : body.substr(pos, end - pos);
        pos = (end == std::string::npos) ? body.size() : end + 1;
        while (!line.empty() && (line.back() == '\r' || line.back() == ' ' || line.back() == '\t')) {
            line.pop_back();
        }
        size_t lead = line.find_first_not_of(" \t");
        if (lead == std::string::npos) {
            continue;
        }
        if (lead > 0) {
            line.erase(0, lead);
        }
        if (line.rfind("#EXT-X-TARGETDURATION:", 0) == 0) {
            int val = std::atoi(line.c_str() + 22);
            if (val > 0 && val <= 60) {
                parsed.target_duration_sec = val;
            }
            continue;
        }
        if (line.rfind("#EXT-X-STREAM-INF:", 0) == 0) {
            parsed.is_master = true;
            next_is_variant = true;
            continue;
        }
        if (line.front() == '#') {
            continue;
        }
        std::string resolved = ResolveUrl(base_url, line);
        if (resolved.empty() || !Ota::IsValidUrl(resolved)) {
            next_is_variant = false;
            continue;
        }
        if (next_is_variant) {
            if (parsed.first_variant.empty()) {
                parsed.first_variant = std::move(resolved);
            }
            next_is_variant = false;
        } else {
            parsed.segments.push_back(std::move(resolved));
        }
    }
    return parsed;
}

void SleepCancelable(int total_ms, const std::atomic<bool>& cancelled) {
    int elapsed = 0;
    while (elapsed < total_ms && !cancelled.load()) {
        vTaskDelay(pdMS_TO_TICKS(100));
        elapsed += 100;
    }
}

size_t SkipId3Tag(const uint8_t* data, size_t len) {
    if (len >= 10 && data[0] == 'I' && data[1] == 'D' && data[2] == '3') {
        size_t tag_size = (static_cast<size_t>(data[6] & 0x7f) << 21) |
                          (static_cast<size_t>(data[7] & 0x7f) << 14) |
                          (static_cast<size_t>(data[8] & 0x7f) << 7) |
                          static_cast<size_t>(data[9] & 0x7f);
        return std::min(len, tag_size + 10);
    }
    return 0;
}

esp_audio_simple_dec_handle_t OpenSimpleDecoder(int codec_hint) {
    EnsureDecodersRegistered();
    esp_audio_simple_dec_cfg_t dec_cfg = {};
    esp_ts_dec_cfg_t ts_cfg = {.aac_plus_enable = true};
    esp_aac_dec_cfg_t aac_cfg = ESP_AAC_DEC_CONFIG_DEFAULT();
    aac_cfg.aac_plus_enable = true;

    if (codec_hint == kCodecTs) {
        dec_cfg.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_TS;
        dec_cfg.dec_cfg = &ts_cfg;
        dec_cfg.cfg_size = sizeof(ts_cfg);
    } else if (codec_hint == kCodecAac) {
        dec_cfg.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_AAC;
        dec_cfg.dec_cfg = &aac_cfg;
        dec_cfg.cfg_size = sizeof(aac_cfg);
    } else {
        dec_cfg.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_MP3;
        dec_cfg.dec_cfg = nullptr;
        dec_cfg.cfg_size = 0;
    }

    esp_audio_simple_dec_handle_t handle = nullptr;
    auto err = esp_audio_simple_dec_open(&dec_cfg, &handle);
    if (err != ESP_AUDIO_ERR_OK || handle == nullptr) {
        ESP_LOGE(TAG, "Failed to open simple decoder (hint=%d, err=%d)", codec_hint,
                 static_cast<int>(err));
        return nullptr;
    }
    ESP_LOGI(TAG, "Opened simple decoder: %s", esp_audio_simple_dec_get_name(dec_cfg.dec_type));
    return handle;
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

void RadioPlayer::Session::SignalCancel() {
    std::lock_guard<std::mutex> lock(buf_mutex);
    cancelled.store(true);
    buf_cv.notify_all();
}

void RadioPlayer::Session::SignalEof() {
    std::lock_guard<std::mutex> lock(buf_mutex);
    eof.store(true);
    buf_cv.notify_all();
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
    old_session->SignalCancel();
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
    auto network = Board::GetInstance().GetNetwork();
    if (!network) {
        session->http_failed.store(true);
        session->SignalEof();
        session->NotifyError("网络不可用");
        session->active_tasks.fetch_sub(1);
        return;
    }

    auto finish_http = [&](bool failed, const char* msg) {
        if (failed) {
            session->http_failed.store(true);
        }
        session->SignalEof();
        if (msg != nullptr) {
            session->NotifyError(msg);
        }
        session->active_tasks.fetch_sub(1);
    };

    const bool url_is_hls = IsM3u8Url(session->url);
    if (!url_is_hls) {
        std::vector<uint8_t> chunk(kHttpChunkSize);
        bool ever_received = false;
        int retries = 0;
        bool switched_to_hls = false;

        while (!session->cancelled.load()) {
            std::string final_url;
            std::string content_type;
            auto http = OpenHttpWithRedirects(network, session->url, kHttpTimeoutMs,
                                              session->cancelled, final_url, content_type);
            if (!http) {
                if (ever_received && retries < kMaxHttpStreamRetries && !session->cancelled.load()) {
                    ++retries;
                    ESP_LOGW(TAG, "Radio HTTP reconnect %d/%d after open failure", retries,
                             kMaxHttpStreamRetries);
                    SleepCancelable(1500, session->cancelled);
                    continue;
                }
                finish_http(true, "电台连接失败");
                return;
            }
            std::string ct_lower = ToLowerCopy(content_type);
            if (ct_lower.find("mpegurl") != std::string::npos) {
                // Server returned a playlist even without .m3u8 extension.
                http->Close();
                switched_to_hls = true;
                break;
            }

            session->http_failed.store(false);
            int hint = DetectCodecFromUrlOrContentType(final_url, content_type);
            if (hint != kCodecAuto) {
                session->codec_hint.store(hint);
            }
            ESP_LOGI(TAG, "Radio HTTP connected (%s, hint=%d)", content_type.c_str(), hint);
            bool stream_error = false;
            size_t attempt_bytes = 0;
            while (!session->cancelled.load()) {
                auto read_res = http->Read(reinterpret_cast<char*>(chunk.data()), chunk.size());
                if (!read_res) {
                    if (!session->cancelled.load()) {
                        ESP_LOGW(TAG, "Radio HTTP read error: %s",
                                 read_res.error().ToString().c_str());
                        session->http_failed.store(true);
                        stream_error = true;
                    }
                    break;
                }
                if (*read_res == 0) {
                    ESP_LOGI(TAG, "Radio HTTP stream ended");
                    break;
                }
                ever_received = true;
                attempt_bytes += static_cast<size_t>(*read_res);
                if (session->WriteRing(chunk.data(), static_cast<size_t>(*read_res)) == 0 &&
                    session->cancelled.load()) {
                    break;
                }
            }
            http->Close();
            http.reset();

            if (!session->cancelled.load() && (stream_error || attempt_bytes > 0) &&
                ever_received && retries < kMaxHttpStreamRetries) {
                ++retries;
                ESP_LOGW(TAG, "Radio HTTP stream interrupted, reconnect %d/%d", retries,
                         kMaxHttpStreamRetries);
                SleepCancelable(1500, session->cancelled);
                continue;
            }
            finish_http(stream_error, nullptr);
            return;
        }
        if (!switched_to_hls) {
            finish_http(false, nullptr);
            return;
        }
    }

    // HLS (.m3u8) live polling loop.
    std::string playlist_url = session->url;
    std::deque<std::string> seen;
    bool first_fetch = true;
    int consecutive_errors = 0;
    std::vector<uint8_t> chunk(kHttpChunkSize);

    auto was_seen = [&](const std::string& seg) {
        return std::find(seen.begin(), seen.end(), seg) != seen.end();
    };
    auto mark_seen = [&](const std::string& seg) {
        seen.push_back(seg);
        if (seen.size() > kMaxSeenSegments) {
            seen.pop_front();
        }
    };

    ESP_LOGI(TAG, "Radio HLS starting: %s", playlist_url.c_str());
    while (!session->cancelled.load()) {
        std::string final_pl_url;
        std::string pl_ct;
        auto pl_http = OpenHttpWithRedirects(network, playlist_url, kHttpTimeoutMs,
                                             session->cancelled, final_pl_url, pl_ct);
        if (!pl_http) {
            if (++consecutive_errors >= kMaxPlaylistErrors) {
                finish_http(true, "电台连接失败");
                return;
            }
            SleepCancelable(1500, session->cancelled);
            continue;
        }
        std::string body = ReadBoundedHttpBody(*pl_http, kMaxPlaylistBytes, session->cancelled);
        pl_http->Close();
        pl_http.reset();

        if (session->cancelled.load()) {
            break;
        }
        if (body.find("#EXTM3U") == std::string::npos) {
            ESP_LOGW(TAG, "Invalid HLS playlist from %s (%u bytes)", final_pl_url.c_str(),
                     static_cast<unsigned>(body.size()));
            if (++consecutive_errors >= kMaxPlaylistErrors) {
                finish_http(true, "电台列表解析失败");
                return;
            }
            SleepCancelable(1500, session->cancelled);
            continue;
        }

        ParsedPlaylist parsed = ParseM3u8(body, final_pl_url);
        if (parsed.is_master && !parsed.first_variant.empty()) {
            ESP_LOGI(TAG, "Radio HLS variant -> %s", parsed.first_variant.c_str());
            playlist_url = std::move(parsed.first_variant);
            consecutive_errors = 0;
            continue;
        }

        if (parsed.segments.empty()) {
            if (++consecutive_errors >= kMaxPlaylistErrors) {
                finish_http(true, "电台无可用分片");
                return;
            }
            SleepCancelable(1500, session->cancelled);
            continue;
        }

        consecutive_errors = 0;
        size_t start_idx = 0;
        if (first_fetch) {
            first_fetch = false;
            if (parsed.segments.size() > 2) {
                start_idx = parsed.segments.size() - 2;
                for (size_t i = 0; i < start_idx; ++i) {
                    mark_seen(parsed.segments[i]);
                }
            }
        }

        bool fetched_any = false;
        for (size_t i = start_idx; i < parsed.segments.size() && !session->cancelled.load(); ++i) {
            const std::string& seg_url = parsed.segments[i];
            if (was_seen(seg_url)) {
                continue;
            }
            mark_seen(seg_url);
            int seg_hint = DetectCodecFromUrlOrContentType(seg_url, "");
            if (seg_hint != kCodecAuto) {
                session->codec_hint.store(seg_hint);
            }

            std::string seg_final_url;
            std::string seg_ct;
            auto seg_http = OpenHttpWithRedirects(network, seg_url, kSegmentTimeoutMs,
                                                  session->cancelled, seg_final_url, seg_ct);
            if (!seg_http) {
                continue;
            }
            if (seg_hint == kCodecAuto) {
                int ct_hint = DetectCodecFromUrlOrContentType(seg_final_url, seg_ct);
                if (ct_hint != kCodecAuto) {
                    session->codec_hint.store(ct_hint);
                }
            }
            while (!session->cancelled.load()) {
                auto n = seg_http->Read(reinterpret_cast<char*>(chunk.data()), chunk.size());
                if (!n) {
                    break;
                }
                if (*n == 0) {
                    break;
                }
                session->WriteRing(chunk.data(), static_cast<size_t>(*n));
                fetched_any = true;
            }
            seg_http->Close();
            seg_http.reset();
        }

        if (!fetched_any && !session->cancelled.load()) {
            const int wait_ms = std::clamp(parsed.target_duration_sec * 500, 2000, 4000);
            SleepCancelable(wait_ms, session->cancelled);
        }
    }

    finish_http(false, nullptr);
}

void RadioPlayer::RunDecodeTask(std::shared_ptr<Session> session) {
    esp_audio_simple_dec_handle_t decoder = nullptr;
    esp_ae_rate_cvt_handle_t resampler = nullptr;
    uint32_t resampler_src_rate = 0;
    const uint32_t target_rate =
        static_cast<uint32_t>(session->audio_service.GetOutputSampleRate());

    auto cleanup = [&]() {
        if (resampler != nullptr) {
            esp_ae_rate_cvt_close(resampler);
            resampler = nullptr;
        }
        if (decoder != nullptr) {
            esp_audio_simple_dec_close(decoder);
            decoder = nullptr;
        }
    };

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

        if (decoder == nullptr) {
            int hint = session->codec_hint.load();
            if (hint == kCodecAuto) {
                hint = SniffCodecFromBytes(staging.data(), staging_len);
            }
            decoder = OpenSimpleDecoder(hint);
            if (decoder == nullptr) {
                session->SignalCancel();
                session->NotifyError("解码器初始化失败");
                break;
            }
        }

        // Skip leading ID3 tag cleanly before feeding MP3/AAC decoder.
        if (staging_len >= 10 && staging[0] == 'I' && staging[1] == 'D' && staging[2] == '3') {
            const size_t skip = SkipId3Tag(staging.data(), staging_len);
            if (skip > 0) {
                staging_len -= skip;
                std::memmove(staging.data(), staging.data() + skip, staging_len);
                continue;
            }
        }

        esp_audio_simple_dec_raw_t raw = {
            .buffer = staging.data(),
            .len = static_cast<uint32_t>(staging_len),
            .eos = session->eof.load(),
            .consumed = 0,
            .frame_recover = ESP_AUDIO_SIMPLE_DEC_RECOVERY_NONE,
        };
        esp_audio_simple_dec_out_t out = {
            .buffer = pcm_buf.data(),
            .len = static_cast<uint32_t>(pcm_buf.size()),
            .needed_size = 0,
            .decoded_size = 0,
        };

        auto ret = esp_audio_simple_dec_process(decoder, &raw, &out);
        if (ret == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH && out.needed_size > pcm_buf.size()) {
            if (out.needed_size > kMaxPcmBufferBytes) {
                ESP_LOGE(TAG, "Radio decoded frame too large: %lu bytes",
                         static_cast<unsigned long>(out.needed_size));
                session->SignalCancel();
                session->NotifyError("电台帧异常");
                break;
            }
            pcm_buf.resize(out.needed_size);
            continue;
        }

        if (raw.consumed > 0 && raw.consumed <= staging_len) {
            staging_len -= raw.consumed;
            std::memmove(staging.data(), staging.data() + raw.consumed, staging_len);
        }

        if (ret == ESP_AUDIO_ERR_OK && out.decoded_size > 0) {
            consecutive_errors = 0;
            esp_audio_simple_dec_info_t info = {};
            if (esp_audio_simple_dec_get_info(decoder, &info) != ESP_AUDIO_ERR_OK ||
                info.sample_rate == 0) {
                continue;
            }
            const int channels = info.channel > 0 ? info.channel : 1;
            const size_t total_samples = out.decoded_size / sizeof(int16_t);
            const size_t mono_samples = total_samples / static_cast<size_t>(channels);
            if (mono_samples == 0) {
                continue;
            }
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
                    if (esp_ae_rate_cvt_process(
                            resampler, reinterpret_cast<esp_ae_sample_t>(mono.data()), mono.size(),
                            reinterpret_cast<esp_ae_sample_t>(resampled.data()),
                            &actual) != ESP_OK ||
                        actual > max_out) {
                        ESP_LOGW(TAG, "Radio resampler process failed, skipping frame");
                        continue;
                    }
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
        } else if (ret == ESP_AUDIO_ERR_DATA_LACK ||
                   (ret == ESP_AUDIO_ERR_OK && raw.consumed > 0)) {
            continue;
        } else if (ret != ESP_AUDIO_ERR_OK) {
            ++consecutive_errors;
            if (raw.consumed == 0 && staging_len > 0) {
                staging_len -= 1;
                std::memmove(staging.data(), staging.data() + 1, staging_len);
            }
            if (consecutive_errors > 300) {
                ESP_LOGE(TAG, "Too many radio decode errors (%lu), stopping",
                         static_cast<unsigned long>(consecutive_errors));
                session->SignalCancel();
                session->NotifyError("电台解码失败");
                break;
            }
        }
    }

    cleanup();
    session->active_tasks.fetch_sub(1);
}
