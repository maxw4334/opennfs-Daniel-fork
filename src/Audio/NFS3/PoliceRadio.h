#pragma once
#include "../SampleVoice.h"
#include <array>
#include "PursuitSpeech.h"
#include "../../Race/PcTrackId.h"
#include <cstdint>
#include <atomic>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace OpenNFS::NFS3 {
    // One dispatcher and three officer voices per track family. Bank and slot
    // form a 10-bit clip ID. Only the game thread schedules transmissions.
    class PoliceRadio {
        static constexpr unsigned Dispatch = 128, Officer = 256, Description = 640;
        std::array<std::optional<PcmSample>, 768> clips{};
        // One producer (race thread), one consumer (audio callback). Keep
        // the complete exchange together, including the dispatcher's reply.
        struct Call {
            std::array<unsigned,8> ids{};
            unsigned count{}, hornToken{}, witness{};
            bool loss{};
        };
        std::array<Call,5> queue{};
        std::atomic<unsigned> head{}, tail{}, hornGeneration{1}, arrestClip{};
        std::atomic<bool> chasing{};
        std::atomic<unsigned> inView{};
        unsigned lastPlace{}, placeReports{};
        bool clocked{};
        Call active{};
        unsigned cursor{}, gap{};
        SampleVoice speech;
        int tickets{}, speaker{-1}, trackIndex{-1};
        unsigned serial{}, warnings{}, reported{};
        float delay{}, hornDelay{}, backupDelay{}, highestMph{180.f}, previousKmh{}, blind{}, lossDelay{};
        bool arrested{}, horn{}, backup{};
        int hornUnit{-1};
        void Say(std::initializer_list<unsigned> ids, bool command=false, bool loss=false, unsigned witness=0) {
            auto write=tail.load(std::memory_order_relaxed);
            auto next=(write+1)%queue.size();
            if (next==head.load(std::memory_order_acquire)) return;
            Call call;
            for (auto id:ids) if (id<clips.size() && clips[id] && call.count<call.ids.size())
                call.ids[call.count++]=id;
            if (!call.count) return;
            if (command) call.hornToken=hornGeneration.load();
            call.loss=loss;
            call.witness=witness;
            queue[write]=call;
            tail.store(next,std::memory_order_release);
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
                  std::string const &car={}, std::string const &paint="nc", std::string_view name={}) {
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
            trackIndex=ResolvePcTrack(track, name);
            std::string family = std::to_string(RegionOrDefault(trackIndex).radio);
            // Slot 63 says 180 mph in the Hometown family and 160 elsewhere.
            highestMph = family=="0" ? 180.f : 160.f;
            Read(dir/("disp0"+family+".bnk"), Dispatch);
            for (unsigned i=0;i<3;++i)
                Read(dir/("off0"+family+char('a'+i)+".bnk"),Officer+128*i);
        }
        bool Ready() const { return wail && clips[0] && clips[Dispatch+36] && clips[Officer+16]; }

        bool HasDescription() const { return clips[Description] && clips[Description+16]; }
        static constexpr int TrackIndex(std::string_view track) { return PcTrackIndex(track); }
        unsigned PlaceReports() const { return placeReports; }
        static constexpr float SightRange=120.f, HornRange=28.f;
        // PC FRD nStartPos ranges around identifiable texture groups.
        // Return no clip outside mapped stretches, including custom tracks.
        static constexpr unsigned Landmark(int track,unsigned row) {
            // COL centre lines coincide through row 265 and for the final
            // 338 rows. Address the farm and highway from the finish.
            if (track==0 || track==4) {
                unsigned const length=track==0 ? 959 : 1399;
                if (row>=length) return 0;
                unsigned const remaining=length-row;
                if (remaining>=45 && remaining<=124) return 68; // Miller's Farm
                if (remaining>=125 && remaining<=300) return 74; // highway
                if (row>=388 && row<436 && track==0) return 72; // paired underpasses
                if (track==4 && row>=577 && row<619) return 71;
                if (track==4 && row>=1001 && row<1072) return 80;
                if (row>=160 && row<232) return 67; // covered bridges, 123/155
                if (row>=232 && row<264) return 66; // Crystal Lake sign, 150
                if (track==0 && row>=488 && row<568) return 69; // Main Street storefronts, 52
            }
            // PC COL rows, including short approaches to the physical features.
            if (track==1) {
                if (row>=192 && row<324) return 76; // divided highway
                if (row>=583 && row<654) return 79; // tight reversal near row 620
                if (row>=677 && row<740) return 81; // series of rock arches
                if (row>=1092 && row<1237) return 78; // Redrock tunnel
                if ((row>=1390 && row<1463) || row<120) return 73; // Redrock
            }
            if (track==3) {
                if (row>=136 && row<215) return 67; // cliffside climb
                if (row>=343 && row<401) return 74; // hairpins
                if (row>=576 && row<651) return 72; // old tunnel
                if (row>=804 && row<837) return 71; // open tunnel
                if (row>=929 && row<988) return 77; // broken tunnel
                if (row>=1140 && row<1244) return 74; // downhill hairpins
                if (row>=1260 && row<1370) return 76; // Rocky Pass highway
                if ((row>=1370 && row<1483) || row<100) return 66; // Rocky Pass
            }
            // Atlantica and Aquatica split at row 124 and converge
            // 420 rows before the finish (109 extra rows on Aquatica).
            if (track==2 || track==6) {
                if (row>=88 && row<124) return 69;
                if (track==6) {
                    if (row>=160 && row<231) return 85; // split tunnels
                    if (row>=300 && row<369) return 84;
                    if (row>=435 && row<505) return 86;
                    if (row>=541 && row<731) return 82; // long Aquatica tunnel
                    if (row<1014) return 0;
                    row-=109;
                }
                if (row>=124 && row<184) return 78; // Aquatica Arch
                // Contact is sampled before the officer speaks. Include approaches
                // to signs and portals, without moving the report after it is queued.
                if (row>=208 && row<352) return 76;   // repeating overhead crossings
                if (row>=408 && row<540) return 77;   // enclosed tunnel, covered rows 429-518
                if (row>=612 && row<704) return 66;   // Civic Center
                if (row>=704 && row<816) return 68;   // EA sign, 21/22 at 744
                if (row>=832 && row<1096) return 70;  // boardwalk planks, 129/130
                if (row>=1144 && row<1200) return 72; // short open tunnel
                if (row>=1216 && row<1325) return 88; // waterfront tunnel
            }
            if (track==5) {
                if (row>=192 && row<324) return 76;
                if (row>=884 && row<1082) return 84;
                if (row>=1135 && row<1185) return 85;
                if (row>=1468 && row<1568) return 90;
                if (row<55 || (row>=1580 && row<1690)) return 89;
            }
            if (track==8) {
                if (row>=184 && row<225) return 72; // underpass
                if (row>=330 && row<391) return 76; // downtown tunnel
                if (row>=909 && row<971) return 80; // Empire tunnel
            }
            if (track==7) {
                if (row>=592 && row<652) return 68; // Summit tunnel
                if (row>=872 && row<1185) return 74; // switchbacks, multiple hairpin signs
            }
            return 0;
        }
        // visible contains only unobstructed units targeting the player.
        void Update(float dt, int cop, float metres, float kmh, int count, bool busted, unsigned pursuing,
                    bool hit=false, bool rivalArrest=false, unsigned visible=0, unsigned row=~0u) {
            if (arrested) return;
            if (!pursuing || cop<0 || cop>=32 || metres>SightRange) visible=0;
            else visible|=1u<<cop;
            inView.store(visible);
            chasing.store(pursuing && !busted && count==tickets);
            lossDelay-=dt;
            if (hornUnit>=0 && (!pursuing || cop!=hornUnit || metres>HornRange || busted || count>tickets)) {
                ++hornGeneration;
                hornUnit=-1;
                if (horn) delay=0;
                horn=false;
            }
            float drop=previousKmh-kmh;
            previousKmh=kmh;
            delay-=dt;
            hornDelay-=dt;
            backupDelay-=dt;
            if (busted || count>tickets) {
                if (busted) arrestClip.store(32+serial%3);
                else Say({16+(warnings++)%4});
                tickets=count;
                arrested=busted;
                lastPlace=0;
                clocked=false;
                reported=0;
                delay=blind=0;
                speaker=-1;
                horn=false;
                ++serial;
                return;
            }
            if (!pursuing) {
                if (reported && lossDelay<=0) {
                    lossDelay=12.f;
                    unsigned voice=Officer+128*(unsigned(std::max(0,speaker))%3);
                    Say({voice+32+serial++%4,Dispatch+32},false,true);
                } else if (rivalArrest) Say({Officer+44+serial++%4,Dispatch+32});
                lastPlace=0;
                clocked=false;
                reported=0;
                delay=blind=0;
                speaker=-1;
                horn=false;
                return;
            }
            if (!visible) { blind+=dt; return; }
            bool regained=blind>3.f;
            blind=0;
            unsigned fresh=visible & ~reported;
            if (delay>0) return; // impacts during other calls expire immediately
            unsigned location=Landmark(trackIndex,row);
            float mph=kmh/1.609344f;
            unsigned speed=clocked ? 0 : mph>highestMph ? 63 : mph>140 ? 62 : mph>120 ? 61 : mph>100 ? 60 : 0;
            if (fresh || regained || (location && location!=lastPlace)) {
                int caller=cop;
                if (fresh && !(fresh&(1u<<cop))) {
                    caller=0;
                    while (!(fresh&(1u<<caller))) ++caller;
                }
                unsigned id=unsigned(caller)%8, voice=Officer+128*(id%3);
                unsigned token=Description+16*(1+id%3);
                if (location && clips[voice+location]) {
                    lastPlace=location;
                    ++placeReports;
                }
                if (speed) clocked=true;
                unsigned place=location ? voice+location : 1023;
                speaker=caller;
                horn=false;
                if (!reported) {
                    Say({voice+16+id,clips[token] ? token : voice+39,place,speed ? voice+speed : 1023,
                         Dispatch+16,Dispatch+20+id,Description,location ? Dispatch+location : 1023});
                    delay=9.f;
                    hornDelay=0;
                    backupDelay=16.f;
                    backup=false;
                } else {
                    token+=fresh ? 1 : 2;
                    Say({voice+16+id,clips[token] ? token : voice+36+serial%3,place,
                         speed ? voice+speed : 1023,Dispatch+32+id%2},false,false,fresh ? 0 : 1u<<caller);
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
                ++hornGeneration;
                hornUnit=cop;
                Say({serial++%10},true);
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
            if (auto id=arrestClip.exchange(0)) {
                head.store(tail.load());
                speech.Stop();
                active=Call{};
                cursor=gap=0;
                if (clips[id]) speech.Start(*clips[id]);
            }
            if (active.hornToken && active.hornToken!=hornGeneration.load()) {
                speech.Stop();
                active=Call{};
                cursor=gap=0;
            }
            if (gap) {
                gap-=std::min<unsigned>(gap,stereo.size()/2);
                return;
            }
            while (!speech.Playing()) {
                if (cursor<active.count) {
                    speech.Start(*clips[active.ids[cursor++]]);
                    break;
                }
                auto read=head.load(std::memory_order_relaxed);
                if (read==tail.load(std::memory_order_acquire)) return;
                auto call=queue[read];
                head.store((read+1)%queue.size(),std::memory_order_release);
                if (call.hornToken && call.hornToken!=hornGeneration.load()) continue;
                if (call.loss && chasing.load()) continue;
                // Revalidate queued "in sight" calls before starting, never mid-sentence.
                if (call.witness && !(call.witness & inView.load())) continue;
                active=call;
                cursor=0;
            }
            if (speech.Playing()) {
                speech.Mix(stereo,rate,4096,.65f,.65f);
                if (!speech.Playing()) gap=rate/8;
            }
        }
    };
}
