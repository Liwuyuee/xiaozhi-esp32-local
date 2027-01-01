#ifndef RADIO_PLAYER_H_
#define RADIO_PLAYER_H_

#include <atomic>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "audio_service.h"

struct RadioStation {
    std::string name;
    std::string url;
};

class RadioPlayer {
public:
    using ErrorCallback = std::function<void(const std::string& reason)>;

    explicit RadioPlayer(AudioService& audio_service);
    ~RadioPlayer();

    RadioPlayer(const RadioPlayer&) = delete;
    RadioPlayer& operator=(const RadioPlayer&) = delete;

    std::vector<RadioStation> GetStations() const;
    int GetCurrentIndex() const;
    std::string GetCurrentName() const;
    std::string GetCurrentUrl() const;
    uint32_t GetDecodedFrames() const;
    bool IsPlaying() const;

    bool StartStation(int index, ErrorCallback on_error = nullptr);
    bool StartCustomUrl(const std::string& name, const std::string& url,
                        ErrorCallback on_error = nullptr);
    bool NextStation(ErrorCallback on_error = nullptr);
    void Stop(int wait_ms = 350);

private:
    struct Session {
        AudioService& audio_service;
        std::string name;
        std::string url;
        ErrorCallback on_error;

        std::mutex buf_mutex;
        std::condition_variable buf_cv;
        uint8_t* ring_buf = nullptr;
        size_t ring_cap = 0;
        size_t ring_read = 0;
        size_t ring_write = 0;
        size_t ring_size = 0;
        bool ring_in_spiram = false;

        std::atomic<bool> cancelled{false};
        std::atomic<bool> eof{false};
        std::atomic<bool> http_failed{false};
        std::atomic<bool> error_reported{false};
        std::atomic<int> codec_hint{0};  // 0=auto, 1=MP3, 2=AAC, 3=TS
        std::atomic<int> active_tasks{0};
        std::atomic<uint32_t> decoded_frames{0};

        std::mutex state_mutex;
        std::string error_reason;

        explicit Session(AudioService& svc, std::string n, std::string u, ErrorCallback cb);
        ~Session();

        bool InitRingBuffer(size_t capacity);
        size_t WriteRing(const uint8_t* data, size_t len);
        size_t ReadRing(uint8_t* dst, size_t max_len, size_t min_start_bytes);
        void SignalCancel();
        void SignalEof();
        void NotifyError(const std::string& reason);
    };

    AudioService& audio_service_;
    mutable std::mutex mutex_;
    std::shared_ptr<Session> session_;
    int current_index_ = 0;
    std::string current_name_;
    std::string current_url_;

    bool StartInternal(int index, const std::string& name, const std::string& url,
                       ErrorCallback on_error);
    static void HttpTaskEntry(void* arg);
    static void DecodeTaskEntry(void* arg);
    static void RunHttpTask(std::shared_ptr<Session> session);
    static void RunDecodeTask(std::shared_ptr<Session> session);
};

#endif  // RADIO_PLAYER_H_
