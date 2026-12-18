#pragma once
#include "../SampleVoice.h"
#include <array>
#include "PursuitSpeech.h"
#include <cstdint>
#include <atomic>
#include <filesystem>
#include <optional>
#include <string>

namespace OpenNFS::NFS3 {
    // One dispatcher and three officer voices per track family. Bank and slot
    // form a 10-bit clip ID. Only the game thread schedules transmissions.
    class PoliceRadio {
        static constexpr unsigned Dispatch = 128, Officer = 256, Description = 640;
        std::array<std::optional<PcmSample>, 768> clips{};
        std::atomic<std::uint64_t> pending{};
        std::uint64_t sequence{};
        unsigned gap{};
        // Transmissions waiting for the channel (audio thread only).
        std::array<std::uint64_t,4> queue{};
        unsigned head{}, queued{};
        SampleVoice speech;
        int tickets{}, speaker{-1};
        unsigned serial{}, warnings{}, reported{};
        float delay{}, hornDelay{}, backupDelay{}, highestMph{180.f}, previousKmh{}, blind{};
        bool arrested{}, horn{}, backup{};
        static constexpr auto Stop = ~std::uint64_t{};
        void Say(std::initializer_list<unsigned> ids) {
            std::uint64_t order=0;
            unsigned shift=0;
            for (auto id:ids) if (id<clips.size() && clips[id] && shift<60) {
                order|=std::uint64_t(id+1)<<shift;
                shift+=10;
            }
            pending.store(order ? order : Stop);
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
        void Load(std::filesystem::path const &root, std::string const &track,
                  std::string const &car={}, std::string const &paint="nc") {
            auto loadDescription=[&](auto const &archive) {
                try {
                    return ReadDescription(archive,paint,[&](auto const &file) {
                        Read(file,Description);
                        return HasDescription();
                    });
                } catch (std::exception const &) { return false; }
            };
            if (car.empty() || !loadDescription(root.parent_path()/"carmodel"/car/"ipspche.viv"))
                loadDescription(root/"sfx/ipspche.viv");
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

        bool HasDescription() const { return clips[Description] && clips[Description+16]; }
        static constexpr float SightRange=120.f, HornRange=28.f;
        // visible contains only unobstructed units targeting the player.
        void Update(float dt, int cop, float metres, float kmh, int count, bool busted, unsigned pursuing,
                    bool hit=false, bool rivalArrest=false, unsigned visible=0) {
            if (arrested) return;
            float drop=previousKmh-kmh;
            previousKmh=kmh;
            delay-=dt;
            hornDelay-=dt;
            backupDelay-=dt;
            if (busted || count>tickets) {
                Say({busted ? 32+serial%3 : 16+(warnings++)%4});
                tickets=count;
                arrested=busted;
                reported=0;
                delay=blind=0;
                speaker=-1;
                horn=false;
                ++serial;
                return;
            }
            if (!pursuing) {
                if (reported) {
                    unsigned voice=Officer+128*(unsigned(std::max(0,speaker))%3);
                    Say({voice+32+serial++%4,Dispatch+32});
                } else if (rivalArrest) Say({Officer+44+serial++%4,Dispatch+32});
                reported=0;
                delay=blind=0;
                speaker=-1;
                horn=false;
                return;
            }
            if (cop<0 || cop>=32 || metres>SightRange) visible=0;
            else visible|=1u<<cop;
            // Only a bullhorn is cut short when the shouting cop drops back. Radio transmissions run to
            // completion once started (owner: officer and dispatcher lines were cut off mid-word when
            // the speaker lost sight of the player).
            if (horn && speaker>=0 && (cop!=speaker || metres>HornRange || !(visible&(1u<<speaker)))) {
                pending.store(Stop);
                horn=false;
                speaker=-1;
                delay=0;
            } else if (speaker>=0 && !(visible&(1u<<speaker))) speaker=-1;
            if (!visible) { blind+=dt; return; }
            bool regained=blind>3.f;
            blind=0;
            unsigned fresh=visible & ~reported;
            if (delay>0) return; // impacts during other calls expire immediately
            if (fresh || regained) {
                int caller=cop;
                if (fresh && !(fresh&(1u<<cop))) {
                    caller=0;
                    while (!(fresh&(1u<<caller))) ++caller;
                }
                unsigned id=unsigned(caller)%8, voice=Officer+128*(id%3);
                unsigned token=Description+16*(1+id%3);
                speaker=caller;
                horn=false;
                if (!reported) {
                    float mph=kmh/1.609344f;
                    unsigned speed=mph>highestMph ? 63 : mph>140 ? 62 : mph>120 ? 61 : mph>100 ? 60 : 0;
                    // Clock once at initial contact. Never poll speed during the chase.
                    Say({voice+16+id,clips[token] ? token : voice+39,speed ? voice+speed : 1023,
                         Dispatch+16,Dispatch+20+id,Description});
                    delay=9.f;
                    hornDelay=0;
                    backupDelay=16.f;
                    backup=false;
                } else {
                    token+=fresh ? 1 : 2;
                    Say({voice+16+id,clips[token] ? token : voice+36+serial%3});
                    delay=4.f;
                }
                reported|=1u<<caller;
                return;
            }
            unsigned voice=Officer+128*(unsigned(cop)%3);
            if (hit && drop>=18.f) {
                Say({voice+26+serial++%2,Dispatch+32});
                horn=false;
            } else if (metres<=HornRange && hornDelay<=0) {
                Say({serial++%10});
                horn=true;
                hornDelay=14.f;
            } else if (pursuing==1 && backupDelay<=0 && !backup) {
                backup=true;
                horn=false;
                Say({voice+40+serial%4, Dispatch+20+unsigned(cop)%8, Dispatch+48+serial%4});
            } else return;
            speaker=cop;
            delay=7.f;
        }
        void Mix(std::span<float> stereo, unsigned rate) noexcept {
            if (auto next=pending.exchange(0)) {
                if (next==Stop) {
                    // Explicit cancel (bullhorn out of range): drop everything.
                    sequence=0;
                    queued=0;
                    speech.Stop();
                    gap=0;
                } else if (speech.Playing() || sequence || gap) {
                    // Another unit is talking: wait for it to finish rather than talk over or cut it.
                    if (queued<queue.size()) queue[(head+queued++)%queue.size()]=next;
                } else {
                    sequence=next;
                    gap=0;
                }
            }
            if (!sequence && !speech.Playing() && !gap && queued) {
                sequence=queue[head];
                head=(head+1)%queue.size();
                --queued;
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
