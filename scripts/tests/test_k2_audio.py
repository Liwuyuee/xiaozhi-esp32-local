"""Host tests for the K2 release configuration and the real TTS callbacks."""
import importlib.util
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import unittest

ROOT = Path(__file__).resolve().parents[2]


def between(text, start, end):
    pos = text.index(start)
    return text[pos:text.index(end, pos)]


class AudioTest(unittest.TestCase):
    def test_board(self):
        cfg = json.loads((ROOT / 'main/boards/icecat/icecat-k2/config.json').read_text())
        settings = cfg['builds'][0]['sdkconfig_append']
        self.assertIn('CONFIG_USE_DEVICE_AEC=y', settings)
        self.assertIn('CONFIG_LOCAL_ASR_ENABLE=y', settings)
        self.assertIn('CONFIG_SR_MN_CN_MULTINET7_QUANT=y', settings)

    def test_callbacks(self):
        cc = (ROOT / 'main/application.cc').read_text(encoding='utf8')
        header = (ROOT / 'main/application.h').read_text(encoding='utf8')
        code = r"""
#include <mutex>
#include <cstdint>
#include <cstring>
#include <memory>
#include <functional>
#include <vector>
#include <deque>
#include <cassert>
#include <cstdio>
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define MAX_DECODE_PACKETS_IN_QUEUE 40
int64_t esp_timer_get_time(){ static int64_t n; return ++n; }
struct AudioStreamPacket { int id; };
using Packet=std::unique_ptr<AudioStreamPacket>;
struct cJSON { const char* valuestring; };
bool cJSON_IsString(const cJSON* s){return s && s->valuestring;}
const cJSON* cJSON_GetObjectItem(const cJSON* s, const char* k){
    static const cJSON type{"tts"};
    return strcmp(k,"type")==0 ? &type : s;
}
struct Protocol {
    std::function<void(Packet)> audio;
    void OnIncomingAudio(std::function<void(Packet)> fn){audio=fn;}
    void send(int n){audio(std::make_unique<AudioStreamPacket>(AudioStreamPacket{n}));}
} proto;
enum { kDeviceStateListening, kDeviceStateSpeaking, kDeviceStateIdle, kListeningModeManualStop };
struct Application {
    Protocol *protocol_=&proto;
    int device_state_=kDeviceStateListening, listening_mode_=0;
    std::deque<std::function<void()>> jobs;
    struct Sink {
        std::vector<int> frames;
        void ResetDecoder(){frames.clear();proto.send(3);}
        void PushPacketToDecodeQueue(Packet p){frames.push_back(p->id);}
    } audio_service_;
    void Schedule(std::function<void()> fn){jobs.push_back(fn);}
    void drain(){while(!jobs.empty()){auto f=jobs.front(); jobs.pop_front(); f();}}
    bool aborted_=false;
    int GetDeviceState(){return device_state_;}
    bool SetDeviceState(int s){
        device_state_=s;
        if(s==kDeviceStateSpeaking){
            proto.send(2); // after state publication, before decoder reset
        }
        return true;
    }
    @members
    void setup(){ @audio }
    void json(const char* state_value){
        cJSON message{state_value};
        auto root=&message;
        auto type=cJSON_GetObjectItem(root,"type");
        @json
        }}
    }
};
@cancel
int main(){
    Application a;
    a.setup();
    auto& q=a.audio_service_.frames;
    a.json("start"); proto.send(1); a.drain(); proto.send(4);
    for(auto i:q) std::printf("%d ",i);
    std::puts(""); std::fflush(stdout);
    assert((q==std::vector<int>{1,2,3,4}));
    a.json("stop"); a.drain(); proto.send(5); assert(q.size()==4);
    a.json(nullptr); a.drain();
    a.json("start"); proto.send(8); a.CancelTts(); a.drain();
    assert(a.device_state_==kDeviceStateListening && q.size()==4);
    a.json("start"); proto.send(9); a.json("start"); proto.send(1); a.drain();
    assert((q==std::vector<int>{1,2,3}));
    a.CancelTts(); proto.send(6); assert(q.size()==3);
    a.json("start");
    for(int i=0;i<70;i++) proto.send(i);
    assert(a.pending_tts_packets_.size()==MAX_DECODE_PACKETS_IN_QUEUE);
}
"""
        code = code.replace('@members', between(header, 'std::mutex tts_buffer_mutex_', 'int clock_ticks_'))
        code = code.replace('@audio', between(cc, 'protocol_->OnIncomingAudio(', 'protocol_->OnAudioChannelOpened'))
        code = code.replace('@json', between(cc[cc.index('protocol_->OnIncomingJson'):],
            'if (strcmp(type->valuestring, "tts")', '} else if (strcmp(state->valuestring, "sentence_start")'))
        code = code.replace('@cancel', between(cc, 'void Application::CancelTts()', 'void Application::AbortSpeaking'))
        self.compile_and_run(code)

    def test_offline_actions(self):
        cc = (ROOT / 'main/application.cc').read_text(encoding='utf8')
        code = r"""
#include <string>
#include <algorithm>
#include <cassert>
#include <ctime>
#ifdef _WIN32
static tm* localtime_r(const time_t* input, tm* result) {
    return localtime_s(result, input) == 0 ? result : nullptr;
}
#endif
#define ESP_LOGI(...) ((void)0)
#define ESP_LOGW(...) ((void)0)
#define vTaskDelay(...) ((void)0)
namespace Lang {
namespace Strings { const std::string VOLUME="V"; }
namespace Sounds { const int OGG_SUCCESS=1, OGG_EXCLAMATION=2; }
}
enum { kDeviceStateIdle, kDeviceStateOfflineListening };
enum class PowerSaveLevel {LOW_POWER};
struct LocalAsr {enum {kTimeout=0,kUnavailable=-2};};
struct Board {
    void SetPowerSaveLevel(PowerSaveLevel){}
    static Board& GetInstance(){static Board b;return b;}
    int volume=95;
    Board* GetDisplay(){return this;}
    Board* GetAudioCodec(){return this;}
    int output_volume(){return volume;}
    void SetOutputVolume(int v){volume=v;}
    void SetChatMessage(const char*, const char*){}
    void ShowNotification(const std::string&){}
};
struct Application {
    struct Sound {int last=0; void PlaySound(int v){last=v;}} audio_service_;
    bool has_server_time_=false;
    int exits=0;
    std::string last_error_message_, local_result_;
    int state=kDeviceStateIdle;
    int GetDeviceState(){return state;}
    void SetDeviceState(int s){state=s; ++exits;}
    void FinishLocalCommand(int);
};
@execute
int main(){
    Application a;
    auto& b=Board::GetInstance();
    auto run=[&](int id){a.state=kDeviceStateOfflineListening; a.FinishLocalCommand(id);return a.audio_service_.last;};
    assert(run(7)==1 && b.volume==100);
    assert(run(8)==1 && b.volume==90);
    b.volume=4;
    assert(run(8)==1 && b.volume==0);
    assert(run(9)==2);
    a.has_server_time_=true;
    assert(run(9)==1);
    for(int i : {1,2,3,4,5,6,10}) assert(run(i)==2);
    assert(a.exits==12);
    a.FinishLocalCommand(7); assert(b.volume==0); // ignore a stale completion
    a.audio_service_.last=0;
    assert(run(0)==0 && a.state==kDeviceStateIdle);
    assert(run(-2)==2 && a.state==kDeviceStateIdle);
}
"""
        code = code.replace('@execute', between(cc, 'void Application::FinishLocalCommand(', '#endif'))
        self.compile_and_run(code)

    def compile_and_run(self, code):
        if not shutil.which('c++') and not importlib.util.find_spec('ziglang'):
            self.skipTest('requires c++ or ziglang')
        compiler = [shutil.which('c++')] if shutil.which('c++') else [sys.executable, '-m', 'ziglang', 'c++']
        with tempfile.TemporaryDirectory() as directory:
            src = Path(directory) / 'test.cc'
            exe = src.with_suffix('.exe')
            src.write_text(code, encoding='utf8')
            subprocess.run([*compiler, '-std=c++17', str(src), '-o', str(exe)], check=True)
            subprocess.run([str(exe)], check=True)


if __name__ == '__main__':
    unittest.main()
