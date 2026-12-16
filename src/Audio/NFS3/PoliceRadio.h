#pragma once
#include "../SampleVoice.h"
#include <array>
#include <atomic>
#include <filesystem>
#include <optional>
#include <string>

namespace OpenNFS::NFS3 {
    // One dispatcher and three officer voices per track family. Bank and slot
    // form a 10-bit clip ID. Only the game thread schedules transmissions.
    class PoliceRadio {
        static constexpr unsigned Dispatch = 128, Officer = 256;
        std::array<std::optional<PcmSample>, 640> clips{};
        std::atomic<unsigned> pending{};
        unsigned sequence{}, gap{};
        SampleVoice speech;
        int unit{-1}, tickets{};
        unsigned serial{}, lastSpeed{}, warnings{};
        float delay{}, hornDelay{}, highestMph{180.f};
        bool arrested{}, seen{}, backup{}, crash{};
        void Say(unsigned first, unsigned second = 0, unsigned third = 0) {
            pending.store((first+1) | (second ? (second+1)<<10 : 0) | (third ? (third+1)<<20 : 0));
        }
        void Read(std::filesystem::path const &file, unsigned base) {
            try {
                LibOpenNFS::Shared::EaSoundBank bank(file);
                for (unsigned i=0; i<128 && i<bank.Sounds().size(); ++i) {
                    if (bank.Sounds()[i].empty()) continue;
                    try {
                        auto clip = PcmSample::FromBank(bank,i);
                        if (!clip.LoopEnd()) clips[base+i].emplace(std::move(clip));
                    } catch (std::exception const &) {}
                }
            } catch (std::exception const &) {}
        }
      public:
        std::optional<PcmSample> wail, yelp;
        void Load(std::filesystem::path const &root, std::string const &track) {
            for (auto file : {"siren.bnk","siren3d.bnk"}) {
                try {
                    LibOpenNFS::Shared::EaSoundBank bank(root/"sfx"/file);
                    auto loop = PcmSample::FromBank(bank,0);
                    if (loop.LoopEnd()) wail.emplace(std::move(loop));
                    auto shortLoop = PcmSample::FromBank(bank,1);
                    if (shortLoop.LoopEnd()) yelp.emplace(std::move(shortLoop));
                } catch (std::exception const &) {}
                if (wail) break;
            }
            auto dir = root/"speech"/"english";
            Read(dir/"copspch.bnk",0);
            int index = track.size()==6 && track.starts_with("trk00") && track.back()>='0' && track.back()<='8'
                        ? track.back()-'0' : 0;
            std::string family = std::to_string(index==8 ? 8 : index%4);
            // Slot 63 says 180 mph in the Hometown family and 160 elsewhere.
            highestMph = family=="0" ? 180.f : 160.f;
            Read(dir/("disp0"+family+".bnk"), Dispatch);
            for (unsigned i=0;i<3;++i)
                Read(dir/("off0"+family+char('a'+i)+".bnk"),Officer+128*i);
        }
        bool Ready() const { return wail && clips[0] && clips[Dispatch+36] && clips[Officer+16]; }

        // Follow the closest unit pursuing the player. A rival's arrest
        // must never trigger the player's ticket or arrest dialogue.
        void Update(float dt, int cop, float metres, float kmh, int count, bool busted, unsigned pursuing,
                    bool hit=false, bool rivalArrest=false) {
            if (arrested) return;
            unsigned const voice = Officer+128*(unsigned(std::max(unit,0))%3);
            if (busted || count>tickets) {
                Say(busted ? 32+serial%3 : 16+(warnings++)%4);
                tickets=count;
                arrested=busted;
                unit=-1;
                seen=false;
                ++serial;
                return;
            }
            if (rivalArrest && unit<0 && cop<0) {
                Say(Officer+44+serial++%4,Dispatch+32);
                return;
            }
            if (cop<0) {
                if (unit>=0) Say(voice+32+serial++%4,Dispatch+32+unsigned(unit)%2);
                unit=-1;
                return;
            }
            if (unit<0) {
                unit=cop;
                unsigned const id=unsigned(unit)%8, start=Officer+128*(id%3);
                Say(start+16+id,Dispatch+36+id,start+(seen ? 36+serial%3 : 39));
                seen=true;
                delay=4.f;
                hornDelay=0;
                lastSpeed=0;
                backup=crash=false;
                return;
            }
            crash |= hit;
            delay-=dt;
            hornDelay-=dt;
            if (delay>0) return;
            float const mph = kmh/1.609344f;
            unsigned speed = mph>highestMph ? 63 : mph>140 ? 62 : mph>120 ? 61 : mph>100 ? 60 : 0;
            if (crash) {
                Say(voice+26+serial++%2,Dispatch+32);
                crash=false;
            } else if (metres<38 && hornDelay<=0) {
                Say(serial++%10);
                hornDelay=14.f;
            } else if (speed>lastSpeed) {
                lastSpeed=speed;
                Say(voice+speed, Dispatch+32+serial%2);
            } else if (pursuing==1 && !backup) {
                backup=true;
                Say(voice+40+serial%4, Dispatch+20+unsigned(unit)%8, Dispatch+48+serial%4);
            } else {
                return;
            }
            delay=7.f;
        }
        void Mix(std::span<float> stereo, unsigned rate) noexcept {
            if (auto next=pending.exchange(0)) {
                sequence=next;
                speech.Stop();
                gap=0;
            }
            if (gap) {
                gap-=std::min<unsigned>(gap,stereo.size()/2);
                return;
            }
            while (!speech.Playing() && sequence) {
                auto id=(sequence&1023)-1;
                sequence>>=10;
                if (id<clips.size() && clips[id]) speech.Start(*clips[id]);
            }
            if (speech.Playing()) {
                speech.Mix(stereo,rate,4096,.65f,.65f);
                if (!speech.Playing()) gap=rate/8;
            }
        }
    };
}
