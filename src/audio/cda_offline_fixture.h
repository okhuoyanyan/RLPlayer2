// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <chrono>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <algorithm>
#include <functional>
#include <thread>

namespace rta::audio {

// Only injected by the offline runner. These observations model WinMM replies
// and carry no evidence of real optical hardware or audible output.
inline std::function<bool(const char*,char*,unsigned long)> cda_offline_fixture(bool pcm = false) {
    using Clock = std::chrono::steady_clock;
    long long trackMs = 30000;
    if (const char* value = std::getenv("RLPLAYER_CD_TEST_TRACK_MS")) {
        char* tail = nullptr;
        const long amount = std::strtol(value, &tail, 10);
        if (tail && *tail == '\0' && amount >= 1000 && amount <= 30000) trackMs = amount;
    }
    const char* late = std::getenv("RLPLAYER_CD_TEST_LATE_PLAY");
    const bool latePlay = late && std::strcmp(late,"1")==0;
    return [opened=false,playing=false,paused=false,tmsf=true,offset=0LL,stopped=0LL,end=0LL,start=Clock::time_point{},trackMs,latePlay,pcm]
        (const char* cmd,char* output,unsigned long bytes) mutable {
        const auto position = [&] {
            return playing ? offset + std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now()-start).count()
                           : stopped;
        };
        if (playing && position() >= end) { stopped=end; playing=false; }
        auto format = [&](long long ms) {
            if(output&&bytes)std::snprintf(output,bytes,"%02lld:%02lld:%02lld",ms/60000,ms/1000%60,ms%1000*75/1000);
            return true;
        };
        auto reply = [&](const char* value) { if(output&&bytes)std::snprintf(output,bytes,"%s",value);return true; };
        if (std::strncmp(cmd,"open ",5)==0) {
            if (cmd[5]=='Z') std::this_thread::sleep_for(std::chrono::milliseconds(6800));
            opened=true;playing=false;paused=false;tmsf=true;offset=stopped=0;return true;
        }
        if (!opened) return false;
        if (std::strcmp(cmd,"close rlcd")==0) {opened=playing=paused=false;return true;}
        if (std::strcmp(cmd,"stop rlcd")==0) {stopped=position();playing=paused=false;return true;}
        if (std::strcmp(cmd,"pause rlcd")==0) {stopped=position();playing=false;paused=true;return true;}
        if (std::strcmp(cmd,"resume rlcd")==0&&paused) return true;
        if (std::strcmp(cmd,"set rlcd time format msf")==0) { tmsf=false; return true; }
        if (std::strcmp(cmd,"set rlcd time format tmsf")==0) { tmsf=true; return true; }
        if (std::strcmp(cmd,"status rlcd number of tracks")==0)return reply("3");
        if (std::strcmp(cmd,"status rlcd length")==0)return format(3 * trackMs);
        if (std::strcmp(cmd,"status rlcd mode")==0)return reply(playing?"playing":"stopped");
        int track=0;
        if (std::sscanf(cmd,"status rlcd length track %d",&track)==1)
            return track >= 1 && track <= 3 && format(trackMs);
        if (std::sscanf(cmd,"status rlcd position track %d",&track)==1) {
            return format((track-1) * trackMs + (pcm ? 2000 : 0));
        }
        if (std::strcmp(cmd,"status rlcd position")==0) {
            const auto ms=position();
            if(output&&bytes)std::snprintf(output,bytes,"%02lld:%02lld:%02lld",ms/60000,ms/1000%60,ms%1000*75/1000);
            return true;
        }
        if (!tmsf && std::strncmp(cmd, "play rlcd from ", 15) == 0) {
            int minute = 0, second = 0, frame = 0, toMinute = 0, toSecond = 0, toFrame = 0;
            const auto length = std::sscanf(cmd, "play rlcd from %d:%d:%d to %d:%d:%d",
                                            &minute, &second, &frame, &toMinute, &toSecond, &toFrame);
            if (length == 3 || length == 6) {
                auto milliseconds = [](int m, int s, int f) { return m * 60000LL + s * 1000LL + (f * 1000LL + 74) / 75; };
                offset = milliseconds(minute, second, frame);
                end = length == 6 ? milliseconds(toMinute, toSecond, toFrame) : 3 * trackMs;
                if (offset >= end) return false;
                start = Clock::now();
                playing = true;
                paused = false;
                return true;
            }
        }
        int to=0;
        const int range=std::sscanf(cmd,"play rlcd from %d to %d",&track,&to);
        if (range>=1) {
            // The live drive interprets a bare number in MSF as minutes.
            offset=tmsf ? (track-1)*trackMs : track*60000LL;
            end=range==2 ? (tmsf ? (to-1)*trackMs : to*60000LL) : 3*trackMs;
            start=Clock::now();playing=true;paused=false;
            if (latePlay && tmsf && track==3) std::this_thread::sleep_for(std::chrono::milliseconds(11000));
            return true;
        }
        return false;
    };
}
}
