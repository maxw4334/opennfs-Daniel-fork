#include "../src/Audio/NFS4/AirSupport.h"
#include "../src/Audio/NFS3/PoliceLocations.h"
static_assert(OpenNFS::NFS3::BritishPlace(12,4).place->id == 64);
static_assert(!OpenNFS::NFS3::BritishPlace(12,8));
static_assert(OpenNFS::NFS3::BritishPlace(12,65).place->id == 74);
static_assert(OpenNFS::NFS3::BritishPlace(14,537).place->id == 69);
static_assert(!OpenNFS::NFS3::BritishPlace(14,538));

#include "../src/Audio/SirenPlayback.h"
#include "../src/Audio/SkidPlayback.h"
#include <fstream>
#include <iostream>
#include "../src/Race/PursuitSight.h"
#include <Entities/TrackVRoad.h>

static bool FrenchRouting() {
    namespace fs=std::filesystem;
    using namespace OpenNFS;
    // Use a private directory. The synthetic slots all point to one silent ADPCM block.
    fs::path root=fs::temp_directory_path()/("opennfs-radio-"+std::to_string(std::random_device{}()));
    if (!fs::create_directory(root)) return false;
    struct Cleanup {
        fs::path path;
        ~Cleanup() { std::error_code ec; fs::remove_all(path,ec); }
    } cleanup{root};
    fs::path dir=root/"FRENCH";
    fs::create_directories(dir);
    fs::create_directories(root/"english");
    auto bank=[](fs::path path){
        std::vector<unsigned char> b{'B','N','K','l',2,0,108,0,0,0,0,0};
        for(int i=108;i;i--) b.insert(b.end(),{(unsigned char)(4*i),(unsigned char)(4*i>>8),0,0});
        b.insert(b.end(),{'P','T',1,0,0x84,2,0x56,0x22,0x85,1,28,0x88,2,2,0,0xff});
        b.resize(528);
        std::ofstream(path,std::ios::binary).write((char*)b.data(),b.size());
    };
    for(auto name:{"DISPA.BNK","OFFICERA.BNK","OFFICERB.BNK","OFFICERC.BNK"}) bank(dir/name);
    bank(root/"english/copspch1.bnk");
    NFS3::PoliceRadio r;
    auto window=[&]{return NFS4::LoadWindowBank(root,r.UsesBritishRadio(),[&](auto file){return r.LoadWindowSpeech(file);},r.RegionalDirectory());};
    for(auto name:{"france","ZTR03","Route Adonf"}){
        r.Load(root,name,{},"nc",{}, {},root);
        if (!(r.UsesFrenchRadio() && !r.UsesBritishRadio() && !window())) return false;
    }
    bank(dir/"COPSPCH1.BNK");
    if (!(window())) return false;
    fs::remove(dir/"OFFICERC.BNK");
    r.Load(root,"ztr03",{},"nc","france",{},root);
    if (!(!r.UsesFrenchRadio() && r.RegionalDirectory().empty() && window())) return false;
    return true;
}

int main(int argc, char **argv) {
    if (!FrenchRouting()) return 48;
    using namespace OpenNFS;
    auto render=[](AudioSource &source,int blocks) {
        float peak=0;
        float stereo[882]{};
        while(blocks-->0) {
            source.Render(stereo);
            for (auto x:stereo) {
                if (!std::isfinite(x) || std::abs(x)>1) throw std::runtime_error("Invalid output");
                peak=std::max(peak,std::abs(x));
            }
        }
        return peak;
    };
    using Radio=NFS3::PoliceRadio;
    static_assert(NFS3::SpeechModel("zsdiab")=="diab" && NFS3::SpeechModel("zcorv")=="corv");
    static_assert(NFS3::SpeechModel("zf550").empty() && NFS3::SpeechModel("cout")=="cout");
    static_assert(Radio::TrackIndex("ZZZTR03B")==6 && Radio::TrackIndex("zzztr09a")==-1);
    static_assert([] {
        constexpr int expected[]={0,4,1,5,8,8,2,6,3,7};
        for (int i=0;i<10;++i) {
            char id[]="zzztr00a";
            id[6]+=i/2;
            id[7]+=i%2;
            if (NFS3::ResolvePcTrack("NFS_3_PS1",id)!=expected[i]) return false;
        }
        return true;
    }());
    // The original's own places: Miller's Farm on both its tracks, the Aquatica Arch at both start lines.
    static_assert(Radio::Landmark(0,880)==68 && Radio::Landmark(4,1320)==68);
    static_assert(Radio::Landmark(2,1)==0 && Radio::Landmark(2,0)==78 && Radio::Landmark(2,1323)==78);
    static_assert(Radio::Landmark(6,0)==78 && Radio::Landmark(6,1432)==78);
    static_assert(Radio::Landmark(0,200)==67 && Radio::Landmark(2,744)==68 && !Radio::Landmark(-1,200));
    // "Near the arch" on the way to it, "half a mile from" a church, and either wording in a zone.
    static_assert(Radio::Word(NFS3::LocatePlace(2,1316),false).name==110);
    static_assert(Radio::Word(NFS3::LocatePlace(0,790),false).name==100 && Radio::Word(NFS3::LocatePlace(0,790),false).distance==126);
    static_assert(Radio::Word(NFS3::LocatePlace(0,510),true).name==101);
    static_assert(Radio::TrackIndex("tr02")==2 && Radio::TrackIndex("trk002")==2);
    static_assert(Radio::TrackIndex("tr00")==0 && Radio::TrackIndex("tr07")==7);
    static_assert(Radio::TrackIndex("custom")==-1);
    static_assert(NFS3::ResolvePcTrack("custom","TR05")==5);
    static_assert(NFS3::InsideCave(5,1000) && !NFS3::InsideCave(5,1080) && !NFS3::InsideCave(5,900) && !NFS3::InsideCave(1,1000));
    static_assert(NFS3::ResolvePcTrack("TRK005","tr00")==5);
    static_assert(Radio::TrackIndex("Lost Canyons")==5 && Radio::TrackIndex("lostcany")==5);
    static_assert([] {
        constexpr unsigned patrol[]{0,2,3,4,0,2,3,4,0}, bank[]{0,1,2,3,0,1,2,3,8};
        for (int i=0; i<9; ++i) {
            char tag[]="trk000", name[]="tr00";
            tag[5]=name[3]=char('0'+i);
            if (Radio::TrackIndex(tag)!=i || Radio::TrackIndex(name)!=i ||
                NFS3::PatrolSlot(tag)!=patrol[i] || NFS3::RegionOrDefault(i).radio!=bank[i]) return false;
        }
        return true;
    }());
    std::vector<LibOpenNFS::TrackVRoad> road(10);
    for (int i=0;i<10;++i) {
        auto &r=road[i];
        r.position={0,0,6*i};
        r.normal={0,1,0}; r.forward={0,0,1}; r.right={1,0,0};
        r.leftWall=r.rightWall={6,0,0};
    }
    auto clear=[&](){ return ClearRoadSight(road,0,4,{0,1,0},{0,1,24}); };
    if (!clear()) return 22;
    road[2].position.x=9;
    if (clear()) return 23;
    road[2].position={0,3,12};
    if (clear()) return 24;
    static_assert(NFS3::PatrolSlot("tr02")==3 && NFS3::PatrolSlot("trk006")==3);
    static_assert(NFS3::PatrolSlot("trk008")==0 && NFS3::PatrolSlot("trk007")==4);
    static_assert(NFS3::PatrolSlot("tr01")==2);
    SirenPlayback fallback;
    if (render(fallback,10)!=0) return 1;
    fallback.Set(1,0);
    if (render(fallback,50)<.02f) return 2;
    // Compare original dispatcher location slots with every route in each
    // region. Missing mappings are backlog, not an excuse to play a wrong name.
    if (argc==3 && std::string_view(argv[2])=="--audit") {
        for (int family : {0,1,2,3,8}) {
            auto path=std::filesystem::path(argv[1])/"speech"/"english"/("disp0"+std::to_string(family)+".bnk");
            LibOpenNFS::Shared::EaSoundBank bank(path);
            std::array<bool,96> used{};
            for (int track=0;track<9;++track) {
                if (int(NFS3::RegionOrDefault(track).radio)!=family) continue;
                for (unsigned row=0;row<65536;++row) {
                    unsigned slot=Radio::Landmark(track,row);
                    if (slot>=used.size()) return 54;
                    used[slot]=true;
                }
            }
            std::cout<<path.filename()<<" unused location slots:";
            for (unsigned i=64;i<used.size() && i<bank.Sounds().size();++i)
                if (!used[i] && !bank.Sounds()[i].empty()) std::cout<<" "<<i;
            std::cout<<"\n";
        }
        return 0;
    }
    // Optional integration run with the player's gamedata/audio directory.
    if (argc==3 && (std::string_view(argv[2])=="--mountains" || std::string_view(argv[2])=="--landmarks")) {
        for (auto track : {"tr00","tr01","tr02","trk003","tr04","tr05","tr06","tr07","tr08"}) {
            int const index=Radio::TrackIndex(track);
            if (std::string_view(argv[2])=="--mountains" && index!=1 && index!=3) continue;
            unsigned previous=0, checks=0;
            for (unsigned row=0;row<1700;++row) {
                // Every wording on every track: inside a place, near it, a quarter and a half mile away.
                auto const at=NFS3::LocatePlace(index,row);
                unsigned const place=at.place->id;
                unsigned const wording=place*4+(at.inside ? 0 : at.rows<=50 ? 1 : at.rows<=100 ? 2 : 3);
                if (wording==previous) continue;
                previous=wording;
                SirenPlayback player;
                auto &radio=player.radio;
                radio.Load(argv[1],track);
                for (unsigned unit=0;unit<3;++unit) {
                    unsigned mask=(1u<<(unit+1))-1;
                    radio.Update(12.f,unit,60,150,0,false,mask,false,false,mask,row);
                    if (radio.PlaceReports()!=unit+1 || render(player,1100)<.02f) {
                        std::cerr<<track<<" row "<<row<<" unit "<<unit<<" clip "<<place<<" failed\n";
                        return 52;
                    }
                    ++checks;
                }
            }
            std::cout<<track<<" landmark checks "<<checks<<"\n";
            if (checks<6) return 53;
        }
        return 0;
    }
    if (argc==3 && std::string_view(argv[2])=="--ps1") {
        for (auto id : {"zzztr00a","zzztr00b","zzztr01a","zzztr01b","zzztr02a","zzztr02b",
                        "zzztr03a","zzztr03b","zzztr04a","zzztr04b"}) {
            SirenPlayback player;
            auto &radio=player.radio;
            radio.Load(argv[1],"NFS_3_PS1","zdiab","rd",id);
            radio.Update(12.f,0,55,160,0,false,1,false,false,1,200);
            if (radio.PlaceReports()!=1 || render(player,1100)<.02f) {
                std::cerr<<id<<" PS1 dispatch failed\n";
                return 55;
            }
            std::cout<<id<<" dispatch OK\n";
        }
        return 0;
    }
    if(argc!=2) return 0;
    std::filesystem::path root(argv[1]);
    for (auto track:{"tr00","tr02","trk002","tr07"}) {
        SirenPlayback p;
        auto &radio=p.radio;
        radio.Load(root,track,"diab","yl");
        unsigned row=Radio::TrackIndex(track)==0 ? 200 : Radio::TrackIndex(track)==7 ? 600 : 744;
        radio.Update(.01f,0,70,177,0,false,1,false,false,1,row);
        if (radio.PlaceReports()!=1 || render(p,1250)<.02f) return 25;
        std::cout<<track<<" row "<<row<<" landmark "<<Radio::Landmark(Radio::TrackIndex(track),row)<<"\n";
        if (Radio::TrackIndex(track)==2) {
            radio.Update(13,0,70,180,0,false,1,false,false,1,980);
            if (radio.PlaceReports()!=2 || render(p,650)<.02f) return 26;
            std::cout<<track<<" row 980 boardwalk update\n";
        }
    }
    SkidPlayback skid(root/"sfx/gen.bnk",1,SkidPlayback::PcSquealSlot);
    if (render(skid,800)!=0) return 3;
    skid.Update(0,.8f,7,0);
    if(render(skid,80)<.04f) return 4;
    {
        SirenPlayback p;
        p.radio.Load(root,"trk000","diab","rd");
        auto &r=p.radio;
        r.Update(.1f,0,180,220,0,false,1);
        if (render(p,20)!=0) return 13;
        r.Update(.1f,0,65,220,0,false,1);
        if (render(p,30)<.02f) return 14;
        r.Update(.1f,-1,65,80,0,false,1,true);
        if (render(p,500)<.02f) return 15; // sight loss must not chop the call
        render(p,600);
        if (render(p,50)!=0) return 19; // no delayed wreck
        r.Update(10,1,30,240,0,false,2);
        if (render(p,650)<.02f) return 16; // joining
        r.Update(5,1,21,240,0,false,2);
        if (render(p,25)<.02f) return 17;
        r.Update(.02f,1,33,240,0,false,2);
        if (render(p,100)!=0) return 18; // close command cut off
    }
    // Each officer must have a usable location clip on initial and joining calls.
    for (unsigned row:{112,250,470,672,704,744,805,860,980,1170,1280}) {
        SirenPlayback p;
        auto &radio=p.radio;
        radio.Load(root,"trk002","diab","rd");
        for (int i=0;i<3;++i) {
            radio.Update(12,i,40,200,0,false,i+1,false,false,1u<<i,row);
            if (radio.PlaceReports()!=unsigned(i+1) || render(p,1150)<.02f) return 27;
        }
        std::cout<<"Atlantica row "<<row<<" clip "<<Radio::Landmark(2,row)<<" initial + two joins\n";
    }
    // Radio must survive immediate sight loss and a second call before
    // the first audio callback. Compare the whole exchange sample by sample.
    {
        SirenPlayback control, busy;
        for (auto *p : {&control,&busy}) {
            p->radio.Load(root,"trk002","diab","yl");
            p->radio.Update(.01f,0,50,177,0,false,1,false,false,1,744);
        }
        busy.radio.Update(.01f,-1,200,177,0,false,0);
        float a[882]{}, b[882]{};
        bool heardLoss=false;
        for (int block=0;block<1500;++block) {
            control.Render(a);
            busy.Render(b);
            if (!std::equal(a,a+882,b)) {
                if (block<700 || std::any_of(a,a+882,[](float v){return v!=0;})) return 20;
                heardLoss=true;
            }
        }
        if (!heardLoss) return 21;
    }
    {
        // Rival chases: named by make and paint, only into silence, once per chase.
        SirenPlayback player;
        player.radio.Load(root,"trk000","diab","rd");
        for (auto const *car : {"corv","lstm","f355"})
            for (auto const *paint : {"rd","bl","bk"}) {
                player.radio.LoadRival(0,root,car,paint);
                if (!player.radio.HasRival(0)) return 30;
            }
        auto calls=[&](float seconds,int cop,bool caught=false) {
            int count=0;
            for (; seconds>0; seconds-=.05f) {
                player.radio.Update(.05f,-1,200,150,0,false,0);
                count+=player.radio.Rival(.05f,0,cop,caught,150,880);
                caught=false;
                render(player,5);
            }
            return count;
        };
        if (calls(3,-1)!=0 || calls(20,2)!=1) return 31;      // one call per chase
        if (calls(3,-1)!=0 || calls(10,2)!=0) return 32;      // the same rival again too soon
        if (calls(12,-1,true)!=1) return 33;                  // caught
        player.radio.Update(.05f,0,50,177,0,false,1,false,false,1,880);
        if (player.radio.Rival(60,0,-1,false,150,880) || player.radio.Rival(.05f,0,1,false,150,880)) return 34; // the player's call first
    }
    // Roadblocks and spike strips: asked for, approved and reported in every region and by every officer voice.
    for (int track=0;track<9;++track)
        for (int cop=0;cop<3;++cop)
            for (bool strip : {false,true}) {
                SirenPlayback player;
                player.radio.Load(root,"trk00"+std::to_string(track),"diab","rd");
                auto seconds=[&] {
                    int blocks=0;
                    do render(player,1); while (!player.radio.Idle() && ++blocks<2000);
                    return blocks*.01f;
                };
                player.radio.AskSupport(strip,cop);
                if (player.radio.Idle()) return 40;
                if (float const t=seconds(); t<3.f || t>12.f) { std::cerr << "ask " << track << ' ' << t << '\n'; return 41; }
                player.radio.SupportReady(strip,true,cop);
                if (float const t=seconds(); t<1.5f || t>8.f) { std::cerr << "ready " << track << ' ' << t << '\n'; return 42; }
                player.radio.SupportFailed(strip,cop);
                if (float const t=seconds(); t<1.5f || t>8.f) { std::cerr << "failed " << track << ' ' << t << '\n'; return 43; }
            }
    { // The ticket before an arrest is always the final warning (slot 19), and it cuts across the radio at once.
        SirenPlayback player;
        player.radio.Load(root,"trk000","diab","rd");
        for (int tickets=0;tickets<3;++tickets) {
            player.radio.Update(.1f,0,10,210,tickets,false,1);
            unsigned const clip=player.radio.WindowLine();
            if (tickets==1 && (clip<16 || clip>18)) { std::cerr << "first ticket plays " << clip << '\n'; return 44; }
            if (tickets==2 && clip!=19) { std::cerr << "last ticket plays " << clip << '\n'; return 45; }
            render(player,300);
        }
        player.radio.Update(.1f,0,10,210,2,true,1);
        if (unsigned const clip=player.radio.WindowLine(); clip<32 || clip>34) return 46;
    }
    // British tracks: every car, High Stakes' or not, has a British description, never the American one.
    if (std::filesystem::path const stakes=std::filesystem::path(root).parent_path().parent_path().parent_path()/"NFS_4/data";
        std::filesystem::exists(stakes/"audio/speech/british/dispa.bnk") && std::filesystem::exists(stakes/"audio/sfx/ipspchnb.viv"))
        for (auto const car : {"bmw5","b911","jxkr","mcf1","elni","ff50","pp91",""}) {
            SirenPlayback player;
            player.radio.Load(root,"uk","diab","rd","uk",*car ? stakes/"cars"/car : std::filesystem::path{},stakes/"audio/speech");
            if (!player.radio.UsesBritishRadio() || !player.radio.Ready() || !player.radio.HasDescription()) { std::cerr << "no British description for " << car << '\n'; return 47; }
        }
    for(int i=0;i<9;++i) {
        SirenPlayback player;
        player.radio.Load(root,"trk00"+std::to_string(i),i%2 ? "corv" : "diab","bk");
        if (!player.radio.HasDescription()) return 11;
        if (!player.radio.Ready()) return 5;
        player.Set(.8f,.4f);
        if(render(player,500)<.03f) return 6;
        player.Set(0,0);
        render(player,50);
        for(int j=0;j<3;++j) {
            auto cue=[&](float dt,int cop,int tickets,bool arrest) {
                player.radio.Update(dt,cop,10,210,tickets,arrest,cop<0 ? 0 : 1);
                return render(player,1150)>.02f;
            };
            if(!cue(.1f,j,j,false) || !cue(10,j,j,false) || !cue(8,j,j,false)) return 7;
            player.radio.Update(8,j,70,250,j,false,1,true);
            if(render(player,100)>.0001f) return 12; // neither speed escalation nor phantom crash
            player.radio.Update(.02f,j,50,60,j,false,1,true);
            if(render(player,500)<.02f) return 10;
            if(!cue(.1f,-1,j,false) || !cue(.1f,j,j,false)) return 8;
            if(!cue(.1f,-1,std::min(j+1,2),j==2)) return 9;
        }
    }
}

static_assert([] {
    using E = OpenNFS::NFS4::AirEvent;
    OpenNFS::NFS4::AirSupport pilot;
    return !pilot.Report(E::Contact) && pilot.Report(E::Launch)==32 && !pilot.Report(E::Launch)
        && pilot.Report(E::Contact)==76 && !pilot.Report(E::Contact) && pilot.Report(E::Breach)==82
        && pilot.Report(E::Lost)==64 && !pilot.Report(E::Breach) && pilot.Report(E::Return)==40
        && !pilot.Report(E::Return) && pilot.Report(E::Launch)==32 && !pilot.Report(E::Reset)
        && !pilot.Report(E::Contact);
}());
