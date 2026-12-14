#include "../src/Audio/PS1Stream.h"
#include "../src/Audio/NFS3/EnginePlayback.h"
#include "../src/Audio/NFS3/RaceMusic.h"
#include <iostream>

// With an optional imported PS1 directory, also exercise the actual disc
// banks and authored music transitions without opening a playback device.
int main(int argc,char **argv) {
    using namespace OpenNFS;
    PS1::Predictor filter;
    std::array<std::uint8_t,16> frame{};
    frame[2]=0x87;
    std::array<std::int16_t,56> out{};
    filter.Decode(frame,out,2);
    if (out[0]!=28672 || out[1] || out[2]!=-32768) return 1;
    frame[0]=0x50;
    try { filter.Decode(frame,out,2); return 2; } catch (std::runtime_error const &) {}
    if (PS1::CarBank("zdiab")!="zblmdb.bnk" || PS1::CarBank("zsf355",true)!="zobf355.bnk") return 3;
    // Two frames per channel distinguish planar blocks from alternating frames.
    PS1::Predictor history[2]{};
    std::array<std::uint8_t,64> payload{};
    for (unsigned i=0; i<4; ++i) payload[16*i+2]=i+1;
    std::vector<std::int16_t> pcm;
    PS1DecodeMusicPayload(payload,history,pcm);
    if (pcm.size()!=112 || pcm[0]!=4096 || pcm[1]!=12288 ||
        pcm[56]!=8192 || pcm[57]!=16384) return 7;
    if (argc!=2) return 0;
    std::filesystem::path root(argv[1]);
    for (auto id : {"zdiab","zcoun","zcorv","zjagr","zmclk","znazc","zf355","zf550","zbons"}) {
        PS1::Bank bank(root/PS1::CarBank(id));
        NFS3::EnginePlayback engine(bank.Load(0),bank.Load(1));
        engine.Update(4200,7500,180);
        std::vector<float> mix(88200);
        engine.Render(mix);
        if (std::none_of(mix.begin(),mix.end(),[](float x){return std::abs(x)>.001f;})) return 4;
        (void)bank.Load(3);
        (void)PS1::Bank(root/PS1::CarBank(id,true)).Load(0);
    }
    for (int i=0;i<5;++i) for (auto suffix : {"a.trj","b.trm"}) {
        auto intensity=std::make_shared<std::atomic<unsigned>>(0);
        auto next=NFS3::RaceMusicSelection(root/("zzztr0"+std::to_string(i)+suffix),intensity);
        for (unsigned j=0;j<40;++j) {
            intensity->store(j*17%101);
            auto seg=next();
            MusicStream stream(seg.path,seg.offset);
            std::vector<std::int16_t> block;
            if (!stream.ReadBlock(block) || block.empty()) return 5;
        }
    }
    for (auto const &entry : std::filesystem::directory_iterator(root)) {
        auto ext=entry.path().extension();
        if (ext!=".trj" && ext!=".trm" && ext!=".mus") continue;
        MusicStream stream(entry.path(),0);
        do {
            std::vector<std::int16_t> block;
            unsigned frames=0;
            while (stream.ReadBlock(block)) frames+=block.size()/2;
            if (frames!=stream.Format().sampleFrames) return 6;
        } while (stream.NextSection());
    }
    std::cout<<"9 engine mixes and 400 music section starts passed\n";
}
