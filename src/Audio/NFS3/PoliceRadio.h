#pragma once
#include "../SampleVoice.h"
#include <array>
#include "PursuitSpeech.h"
#include "../NFS4/CarSpeech.h"
#include "../NFS4/RegionalSpeech.h"
#include "../NFS4/AirSupport.h"
#include "PoliceLocations.h"
#include "../../Race/PcTrackId.h"
#include <cstdint>
#include <atomic>
#include <filesystem>
#include <optional>
#include <string>
#include <string_view>

namespace OpenNFS::NFS3 {
    // Only exact matches get a named description. Borrowing handling
    // from an F355 does not turn a PS1 Maranello into one.
    constexpr std::string_view SpeechModel(std::string_view id) {
        if (!id.starts_with('z')) return id;
        id.remove_prefix(id.starts_with("zs") ? 2 : 1);
        if (id=="corv" || id=="diab" || id=="f355") return id;
        if (id=="coun") return "cout";
        if (id=="jagr") return "jxjr";
        if (id=="mclk") return "merc";
        return {};
    }

    // One dispatcher and three officer voices per track family. Bank and slot
    // form a 12-bit clip ID. Only the game thread schedules transmissions.
    class PoliceRadio {
        static constexpr unsigned Dispatch = 128, Officer = 256, Description = 640, Rivals = 768, None = 4095;
        static constexpr unsigned MaxRivals = 7;
        static constexpr int FinalTicket = 2; // PursuitDirector::kTickets
        static constexpr unsigned Pilot=Rivals+128*MaxRivals, AirPlace=Pilot+128;
        static_assert(AirPlace+128 <= None);
        NFS4::AirSupport aircraft;
        std::atomic<unsigned> airGeneration{1};
        std::array<std::optional<PcmSample>, AirPlace+128> clips{};
        // One producer (race thread), one consumer (audio callback). Keep
        // the complete exchange together, including the dispatcher's reply.
        struct Call {
            std::array<unsigned,12> ids{};
            unsigned count{}, hornToken{}, witness{}, airToken{};
            bool loss{};
        };
        std::array<Call,5> queue{};
        std::atomic<unsigned> head{}, tail{}, hornGeneration{1}, arrestClip{};
        std::atomic<bool> chasing{};
        std::atomic<unsigned> inView{};
        unsigned lastPlace{}, placeReports{};
        bool clocked{};
        bool alternateEmpire{}; // shares only some of its road with the released track
        NearestPlace Place(unsigned row) const {
            if (french) return {}; // No verified Route Adonf ranges yet.
            if (british) return BritishPlace(britishBank,row);
            if (!alternateEmpire) return LocatePlace(trackIndex,row);
            int const released=ReleasedEmpireRow(row);
            if (released<0) return {};
            // The next place along may be on the stretch this route leaves out.
            auto const at=LocatePlace(trackIndex,unsigned(released));
            bool const onRoute=at && (released<350 ? at.place->end<=350 : at.place->start>=868);
            return at.inside || onRoute ? at : NearestPlace{};
        }
        Call active{};
        // What was really said, for replays: written by the audio callback, read by the race thread. And the other way
        // round, calls a replay wants said now, in place of anything else.
        struct Rings {
            std::array<Call,16> heard{};
            std::atomic<unsigned> heardHead{}, heardTail{};
            std::array<Call,8> again{};
            std::atomic<unsigned> againHead{}, againTail{};
        } rings;
        void Overheard(Call const &call) noexcept {
            auto const write=rings.heardTail.load(std::memory_order_relaxed), next=(write+1)%unsigned(rings.heard.size());
            if (next==rings.heardHead.load(std::memory_order_acquire)) return;
            rings.heard[write]=call;
            rings.heardTail.store(next,std::memory_order_release);
        }
        unsigned cursor{}, gap{};
        SampleVoice speech;
        int tickets{}, speaker{-1}, trackIndex{-1};
        unsigned serial{}, warnings{}, reported{};
        float delay{}, hornDelay{}, backupDelay{}, highestMph{180.f}, previousKmh{}, blind{}, lossDelay{};
        bool arrested{}, horn{}, backup{};
        std::atomic<bool> talking{};
        struct RivalCall { float pending{}, rest{}; bool chased{}, caught{}; };
        std::array<RivalCall,MaxRivals> rivals{};
        float quiet{};
        // Place wording for a bank. A few slots hold only one wording (Lost Canyons' old highway): use the other then.
        struct Spoken { unsigned distance{None}, name{None}; };
        Spoken Worded(NearestPlace at, unsigned base) const {
            auto call=Word(at,serial&1);
            if (!call.name) return {};
            if (!clips[base+call.name]) call={0,call.name>=96 ? call.name-32 : call.name+32};
            return {call.distance ? base+call.distance : None,base+call.name};
        }
        int hornUnit{-1};
        void Say(std::initializer_list<unsigned> ids, bool command=false, bool loss=false, unsigned witness=0, unsigned airToken=0) {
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
            call.airToken=airToken;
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
        bool british{}, french{};
        std::filesystem::path regionalDir;
        unsigned britishBank{};
        void BritishPlaces(std::filesystem::path const &dir, std::string prefix, unsigned base) {
            // Never substitute a legacy track's landmarks for a missing British bank.
            for (unsigned i=64;i<128;++i) clips[base+i].reset();
            try {
                auto name=prefix+std::to_string(britishBank)+".BNK";
                if (!std::filesystem::is_regular_file(dir/name))
                    for (auto &ch : name) ch=char(std::tolower(static_cast<unsigned char>(ch)));
                LibOpenNFS::Shared::EaSoundBank bank(dir/name);
                auto load=[&](auto const &zones) {
                    for (auto const &zone : zones) {
                        auto &clip=clips[base+zone.id];
                        if (!clip) clip.emplace(PcmSample::FromBank(bank,zone.id-64));
                    }
                };
                if (britishBank==12) load(British12);
                else load(British14);
            } catch (std::exception const &) {} // Regional speech still works without location banks.
        }
        // Map verified HS lines onto existing replay IDs. Commit the regional
        // set together so a missing officer cannot leave mismatched unit IDs.
        bool RegionalRadio(std::filesystem::path const &dir) {
            try {
                std::vector<std::pair<unsigned,PcmSample>> pending;
                auto read = [&](std::string name, unsigned base, auto const &map) {
                    if (!std::filesystem::is_regular_file(dir/name))
                        for (auto &ch : name) ch = char(std::tolower(static_cast<unsigned char>(ch)));
                    LibOpenNFS::Shared::EaSoundBank bank(dir/name);
                    for (auto [dest,src] : map)
                        pending.emplace_back(base+dest,PcmSample::FromBank(bank,src));
                };
                using Map = std::vector<std::pair<unsigned,unsigned>>;
                Map dispatch{{16,16},{32,89},{33,90},{52,53},{53,54},{58,72},{59,73},{60,89}};
                Map officer{{26,107},{27,106},{57,82},{32,34},{33,35},{34,37},{35,38},{36,40},{37,41},{38,42},{39,39},
                            {44,65},{45,66},{46,67},{47,69},{49,86},{50,94},{51,88},{52,89},
                            {53,91},{54,92},{55,80},{56,81},{58,83},{59,84},
                            {60,99},{61,100},{62,102},{63,103}};
                for (unsigned i=0;i<8;++i) {
                    dispatch.emplace_back(20+i,i);
                    officer.emplace_back(16+i,i);
                }
                for (unsigned i=0;i<4;++i) {
                    dispatch.emplace_back(48+i,48+i);
                    officer.emplace_back(40+i,48+i);
                }
                read("DISPA.BNK",Dispatch,dispatch);
                for (unsigned i=0;i<3;++i)
                    read(std::string("OFFICER")+char('A'+i)+".BNK",Officer+128*i,officer);
                for (auto &[id,sample] : pending) clips[id].emplace(std::move(sample));
                return true;
            } catch (std::exception const &) { return false; }
        }
        unsigned SpeedReport(float kmh) const {
            if (british || french) return kmh>240 ? 63 : kmh>220 ? 62 : kmh>180 ? 61 : kmh>160 ? 60 : 0;
            float const mph=kmh/1.609344f;
            return mph>highestMph ? 63 : mph>140 ? 62 : mph>120 ? 61 : mph>100 ? 60 : 0;
        }
        bool HighStakesSpeech(unsigned base, std::filesystem::path const &file, std::string const &paint) {
            try {
                std::array<std::optional<PcmSample>,4> lines;
                for (unsigned i=0;i<4;++i) {
                    lines[i]=NFS4::PaintSpeech(file,paint,i);
                    if (!lines[i]) return false;
                }
                // Only import joins and sightings. Other HS slots have different meanings.
                return ReadBankMember(file,"ipspch.bnk","",[&](auto const &bankFile) {
                    LibOpenNFS::Shared::EaSoundBank bank(bankFile);
                    std::array<std::optional<PcmSample>,6> extra;
                    for (unsigned i=0;i<6;++i)
                        extra[i].emplace(PcmSample::FromBank(bank,16*(1+i/2)+1+i%2));
                    for (unsigned i=0;i<4;++i) clips[base+16*i]=std::move(lines[i]);
                    for (unsigned i=0;i<6;++i) clips[base+16*(1+i/2)+1+i%2]=std::move(extra[i]);
                    return true;
                });
            } catch (std::exception const &) { return false; }
        }
        void VehicleSpeech(unsigned base, std::filesystem::path const &root, std::string const &car,
                           std::string const &paint, std::filesystem::path const &extracted) {
            auto accept = [&](auto const &file) {
                Read(file, base);
                if (clips[base] && clips[base+16]) return true;
                for (unsigned i=0; i<128; ++i) clips[base+i].reset();
                return false;
            };
            auto archive = [&](std::filesystem::path const &file) {
                try { return ReadDescription(file, paint, accept); }
                catch (std::exception const &) { return false; }
            };
            auto const stakes = root.parent_path().parent_path().parent_path()/"NFS_4/data";
            if (french) {
                if (!extracted.empty())
                    for (auto const &dir : {extracted, stakes/"cars"/extracted.filename()})
                        for (auto file : {"ipspchaf.viv","IPSPCHAF.VIV","ipspchnf.viv","IPSPCHNF.VIV"})
                            if (HighStakesSpeech(base,dir/file,paint)) return;
                for (auto file : {"ipspchnf.viv","IPSPCHNF.VIV"})
                    if (HighStakesSpeech(base,stakes/"audio/sfx"/file,paint)) return;
                return;
            }
            if (british) {
                // High Stakes recorded its British officers per car (by make in one file, by model in the other) and
                // once for any "sports car". ipspchb.viv beside that one is the American file under a British name.
                // Better no description than an American voice in the middle of a British call.
                if (!extracted.empty())
                    for (auto const &dir : {extracted, stakes/"cars"/extracted.filename()})
                        for (auto file : {"ipspchab.viv","IPSPCHAB.VIV","ipspchnb.viv","IPSPCHNB.VIV"})
                            if (HighStakesSpeech(base,dir/file,paint)) return;
                for (auto file : {"ipspchnb.viv","IPSPCHNB.VIV"})
                    if (HighStakesSpeech(base,stakes/"audio/sfx"/file,paint)) return;
                return;
            }
            if (!extracted.empty()) {
                auto installed = stakes/"cars"/extracted.filename();
                for (auto const &dir : {extracted, installed}) {
                    for (auto file : {"ipspche.viv","IPSPCHE.VIV"})
                        if (HighStakesSpeech(base,dir/file,paint) || archive(dir/file)) return;
                    for (auto const &code : {paint, std::string("nc")}) {
                        auto file = dir/("ip"+code+"spch.bnk");
                        std::error_code ec;
                        if (std::filesystem::is_regular_file(file,ec) && accept(file)) return;
                    }
                }
            }
            auto model = SpeechModel(car);
            if (model.empty() || !archive(root.parent_path()/"carmodel"/model/"ipspche.viv"))
                archive(root/"sfx/ipspche.viv");
        }
      public:
        std::optional<PcmSample> wail, yelp;
        void Load(std::filesystem::path const &root, std::string const &track,
                  std::string const &car={}, std::string const &paint="nc", std::string_view name={},
                  std::filesystem::path const &extracted={}, std::filesystem::path const &speech={}) {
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
            for (auto &clip : clips) clip.reset();
            trackIndex=ResolvePcTrack(track, name);
            alternateEmpire=track=="zzztr02b" || name=="zzztr02b";
            std::string family = std::to_string(RegionOrDefault(trackIndex).radio);
            // Slot 63 says 180 mph in the Hometown family and 160 elsewhere.
            highestMph = family=="0" ? 180.f : 160.f;
            british=french=false;
            regionalDir.clear();
            if (!speech.empty() && NFS4::FrenchPolice(name.empty() ? track : std::string(name))) {
                for (auto folder : NFS4::FrenchFolders)
                    if (RegionalRadio(speech/folder)) {
                        french=true;
                        regionalDir=speech/folder;
                        break;
                    }
            }
            if (!speech.empty() && NFS4::BritishPolice(std::string(name))) {
                for (auto folder : NFS4::BritishFolders)
                    if (RegionalRadio(speech/folder)) {
                        regionalDir=speech/folder;
                        british=true;
                        britishBank=NFS4::OriginalTrackIndex(std::string(name))==0 ? 12 : 14;
                        BritishPlaces(speech/folder,"DPTLOC",Dispatch);
                        Read(speech/folder/"HELICOP.BNK",Pilot);
                        if (!clips[Pilot]) Read(speech/folder/"helicop.bnk",Pilot);
                        if (clips[Pilot]) BritishPlaces(speech/folder,"HCTLOC",AirPlace);
                        for (unsigned i=0;i<3;++i)
                            BritishPlaces(speech/folder,std::string("C")+char('1'+i)+"TLOC",Officer+128*i);
                        break;
                    }
            }
            // Select one complete family before loading any fallback speech.
            if (!british && !french) {
                Read(dir/"copspch.bnk",0);
                Read(dir/("disp0"+family+".bnk"), Dispatch);
                for (unsigned i=0;i<3;++i)
                    Read(dir/("off0"+family+char('a'+i)+".bnk"),Officer+128*i);
            }
            VehicleSpeech(Description,root,car,paint,extracted);
        }
        // Keep the replay IDs stable. High Stakes stores warnings at 32..39,
        // the last warning at 40 and arrests at 48..54, separately from PA lines.
        bool LoadWindowSpeech(std::filesystem::path const &file) {
            try {
                LibOpenNFS::Shared::EaSoundBank bank(file);
                constexpr unsigned from[]{32, 33, 36, 40, 48, 49, 50};
                constexpr unsigned to[]{16, 17, 18, 19, 32, 33, 34};
                std::array<std::optional<PcmSample>,7> decoded;
                for (unsigned i=0; i<decoded.size(); ++i) {
                    decoded[i].emplace(PcmSample::FromBank(bank,from[i]));
                    if (decoded[i]->LoopEnd()) return false;
                }
                for (unsigned i=0; i<decoded.size(); ++i) clips[to[i]]=std::move(decoded[i]);
                return true;
            } catch (std::exception const &) { return false; }
        }
        // Called on event edges by the aircraft controller, never by ground units.
        void ReportAircraft(NFS4::AirEvent event, unsigned row=~0u) {
            if (!british || arrested || !clips[Pilot]) return;
            auto const slot=aircraft.Report(event);
            // Invalidate queued sightings when contact changes. Finish any line already playing.
            if (event==NFS4::AirEvent::Reset || (slot && event!=NFS4::AirEvent::Breach)) ++airGeneration;
            if (!slot || !clips[Pilot+slot]) return;
            auto const place=event==NFS4::AirEvent::Contact ? BritishPlace(britishBank,row) : NearestPlace{};
            Say({Pilot,Pilot+slot,place ? AirPlace+place.place->id : None},false,false,0,airGeneration.load());
        }
        bool UsesFrenchRadio() const { return french; }
        std::filesystem::path const &RegionalDirectory() const { return regionalDir; }
        bool UsesBritishRadio() const { return british; }
        bool Ready() const { return wail && ((british || french) ? bool(clips[Dispatch+16]) : clips[0] && clips[Dispatch+36]) && clips[Officer+16]; }

        bool HasDescription() const { return clips[Description] && clips[Description+16]; }
        static constexpr int TrackIndex(std::string_view track) { return PcTrackIndex(track); }
        unsigned PlaceReports() const { return placeReports; }
        static constexpr float SightRange=120.f, HornRange=28.f;
        // Slot of the place this row is inside, 0 between places and on custom tracks.
        static constexpr unsigned Landmark(int track, unsigned row) {
            auto const at = LocatePlace(track, row);
            return at.inside ? at.place->id : 0;
        }
        // How an officer words a place: an optional distance clip, then the name (0x40af89..0x40b17d).
        struct PlaceCall { unsigned distance{}, name{}; };
        static constexpr PlaceCall Word(NearestPlace at, bool alternate) {
            if (!at) return {};
            unsigned const id = at.place->id;
            if (at.place->kind == PoliceLocation::Zone) return {0, alternate ? id + 32 : id};
            if (at.inside) return {0, id};
            if (at.place->kind == PoliceLocation::Spot) return {0, id + 32};
            if (at.rows > 100) return {127, id + 32}; // half a mile from
            if (at.rows > 50) return {126, id + 32};  // a quarter mile from
            return {0, id};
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
                // Spoken at the car window, so it cuts across the radio. The last ticket before an arrest is always
                // "This is your final warning. Next time you'll be riding with me."
                arrestClip.store(busted ? 32+serial%3 : count>=FinalTicket ? 19 : 16+(warnings++)%3);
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
            // Place updates start a little before short stretches (the Aquatica Arch is two rows long).
            constexpr unsigned UpdateRows = 20;
            auto const at=Place(row);
            unsigned const location=at ? at.place->id : 0;
            unsigned speed=clocked ? 0 : SpeedReport(kmh);
            if (fresh || regained || (location && at.rows<=UpdateRows && location!=lastPlace)) {
                int caller=cop;
                if (fresh && !(fresh&(1u<<cop))) {
                    caller=0;
                    while (!(fresh&(1u<<caller))) ++caller;
                }
                unsigned id=unsigned(caller)%8, voice=Officer+128*(id%3);
                unsigned token=Description+16*(1+id%3);
                auto const spoken=Worded(at,voice), echoed=Worded(at,Dispatch);
                bool const update=!fresh && !regained;
                if (location && spoken.name<clips.size() && clips[spoken.name]) {
                    lastPlace=location;
                    ++placeReports;
                }
                ++serial;
                if (speed) clocked=true;
                speaker=caller;
                horn=false;
                if (!reported) {
                    Say({voice+16+id,clips[token] ? token : voice+39,spoken.distance,spoken.name,speed ? voice+speed : None,
                         Dispatch+16,Dispatch+20+id,Description,echoed.distance,echoed.name});
                    delay=9.f;
                    hornDelay=0;
                    backupDelay=16.f;
                    backup=false;
                } else {
                    token+=fresh ? 1 : 2;
                    Say({voice+16+id,clips[token] ? token : voice+36+serial%3,spoken.distance,spoken.name,
                         speed ? voice+speed : None,Dispatch+32+id%2},false,false,fresh ? 0 : 1u<<caller);
                    delay=update ? 7.f : 4.f;
                }
                reported|=1u<<caller;
                return;
            }
            unsigned voice=Officer+128*(unsigned(cop)%3);
            if (hit && drop>=18.f) {
                Say({voice+26+serial++%2,Dispatch+32});
                horn=false;
            } else if (metres<=HornRange && hornDelay<=0 && !british && !french) { // no British loudhailer lines were recorded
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
        // The description bank of one rival's make and paint, or the generic "red sports car" one.
        void LoadRival(unsigned index, std::filesystem::path const &root, std::string const &car, std::string const &paint,
                       std::filesystem::path const &extracted={}) {
            if (index<MaxRivals) VehicleSpeech(Rivals+128*index,root,car,paint,extracted);
        }
        bool HasRival(unsigned index) const { return index<MaxRivals && clips[Rivals+128*index] && clips[Rivals+128*index+16]; }
        [[nodiscard]] bool Idle() const { return !talking.load() && head.load()==tail.load(); }
        // Chases of the other racers: one call when a unit takes one up and one when the driver is caught. The
        // player's own traffic always goes first; these fill silence and expire if there is none.
        // Returns whether a call was made.
        bool Rival(float dt, unsigned index, int cop, bool caught, float kmh, unsigned row) {
            if (index>=MaxRivals || arrested) return false;
            auto &r=rivals[index];
            r.rest-=dt;
            r.pending-=dt;
            if (index==0) quiet=Idle() ? quiet+dt : 0.f;
            if (cop>=0 && !r.chased && r.rest<=0) r.pending=8.f;
            r.chased=cop>=0;
            if (caught) { r.caught=true; r.pending=12.f; }
            if (r.pending<=0 || (cop<0 && !r.caught)) { r.caught=false; return false; }
            if (quiet<1.5f || delay>0 || !HasRival(index)) return false;
            unsigned const id=unsigned(std::max(cop,0))%8, voice=Officer+128*(id%3), description=Rivals+128*index;
            unsigned const token=description+16*(1+id%3);
            auto const at=Place(row);
            auto const spoken=Worded(at,voice), echoed=Worded(at,Dispatch);
            if (r.caught) Say({voice+16+id,clips[token+2] ? token+2 : token,voice+46,Dispatch+32+id%2});
            else {
                unsigned const speed=SpeedReport(kmh);
                Say({voice+16+id,token,spoken.distance,spoken.name,speed ? voice+speed : None,
                     Dispatch+16,Dispatch+20+id,description,echoed.distance,echoed.name});
                r.rest=45.f;
            }
            ++serial;
            quiet=0;
            r.caught=false;
            r.pending=0;
            return true;
        }
        // The original's own request and approval: "Request permission to set up a roadblock", "Go ahead with the
        // roadblock". Holds back other calls while it is said.
        void AskSupport(bool strip, int cop) {
            if (arrested) return;
            unsigned const id=unsigned(std::max(cop,0))%8, voice=Officer+128*(id%3), turn=serial++%2;
            Say({voice+16+id,voice+(strip ? 55 : 51)+turn,Dispatch+20+id,Dispatch+(strip ? 52 : 58)+turn});
            delay=std::max(delay,8.f);
            horn=false;
        }
        // "Request backup" / "Backup is on its way."
        void AskBackup(int cop) {
            if (arrested) return;
            unsigned const id=unsigned(std::max(cop,0))%8, voice=Officer+128*(id%3), turn=serial++%4;
            Say({voice+16+id,voice+40+turn,Dispatch+20+id,Dispatch+48+turn});
            delay=std::max(delay,6.f);
        }
        // Time passing while the player is an officer, not the one described by Update.
        void OnDuty(float dt) { delay-=dt; }
        // The player's own words at a racer's window.
        void AtWindow(bool arrest, bool lastTicket) {
            arrestClip.store(arrest ? 32+serial%3 : lastTicket ? 19 : 16+(warnings++)%3);
            ++serial;
            delay=6.5f;
        }
        // "The spike strip is deployed on the left."  / "Roadblock set."
        void SupportReady(bool strip, bool onLeft, int cop) {
            if (arrested) return;
            unsigned const id=unsigned(std::max(cop,0))%8, voice=Officer+128*(id%3), turn=serial++%2;
            if (strip) Say({voice+16+id,voice+(onLeft ? 58u : 59u)});
            else Say({voice+16+id,voice+53+turn,Dispatch+60});
            delay=std::max(delay,4.f);
        }
        // "Suspect has run the roadblock." / "The suspect missed the spike strip."
        void SupportFailed(bool strip, int cop) {
            if (arrested) return;
            unsigned const id=unsigned(std::max(cop,0))%8, voice=Officer+128*(id%3);
            Say({voice+16+id,voice+(strip ? 49u : 50u)});
            delay=std::max(delay,3.f);
            ++serial;
        }
        // Calls started since last asked, in order; an empty one means the voice was cut off.
        template <class Said> void Heard(Said &&said) {
            for (auto read=rings.heardHead.load(std::memory_order_relaxed); read!=rings.heardTail.load(std::memory_order_acquire);) {
                said(rings.heard[read].ids,rings.heard[read].count);
                rings.heardHead.store(read=(read+1)%unsigned(rings.heard.size()),std::memory_order_release);
            }
        }
        // Say this now, instead of whatever is on. No words: silence.
        void Again(std::array<unsigned,12> const &words, unsigned count) {
            auto const write=rings.againTail.load(std::memory_order_relaxed), next=(write+1)%unsigned(rings.again.size());
            if (next==rings.againHead.load(std::memory_order_acquire)) return;
            Call call;
            for (unsigned i=0; i<count && i<words.size(); ++i)
                if (words[i]<clips.size() && clips[words[i]]) call.ids[call.count++]=words[i];
            rings.again[write]=call;
            rings.againTail.store(next,std::memory_order_release);
        }
        // The officer's line at the car window, until the sound device picks it up.
        unsigned WindowLine() const { return arrestClip.load(); }
        void Mix(std::span<float> stereo, unsigned rate) noexcept {
            MixSpeech(stereo,rate);
            talking.store(speech.Playing() || gap || cursor<active.count);
        }
      private:
        void MixSpeech(std::span<float> stereo, unsigned rate) noexcept {
            for (auto read=rings.againHead.load(std::memory_order_relaxed); read!=rings.againTail.load(std::memory_order_acquire);) {
                head.store(tail.load());
                speech.Stop();
                active=rings.again[read];
                cursor=gap=0;
                rings.againHead.store(read=(read+1)%unsigned(rings.again.size()),std::memory_order_release);
            }
            if (auto id=arrestClip.exchange(0)) {
                head.store(tail.load());
                speech.Stop();
                active=Call{};
                cursor=gap=0;
                if (clips[id]) {
                    speech.Start(*clips[id]);
                    Call line;
                    line.ids[0]=id;
                    line.count=1;
                    Overheard(line);
                }
            }
            if (active.hornToken && active.hornToken!=hornGeneration.load()) {
                speech.Stop();
                active=Call{};
                cursor=gap=0;
                Overheard(active);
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
                if (call.airToken && call.airToken!=airGeneration.load()) continue;
                if (call.hornToken && call.hornToken!=hornGeneration.load()) continue;
                if (call.loss && chasing.load()) continue;
                // Revalidate queued "in sight" calls before starting, never mid-sentence.
                if (call.witness && !(call.witness & inView.load())) continue;
                active=call;
                cursor=0;
                Overheard(call);
            }
            if (speech.Playing()) {
                speech.Mix(stereo,rate,4096,.65f,.65f);
                if (!speech.Playing()) gap=rate/8;
            }
        }
    };
}
