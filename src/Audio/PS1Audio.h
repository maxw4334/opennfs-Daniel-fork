#pragma once
#include "NFS4/BankSampleVoice.h"
#include <fstream>
#include <array>
#include <string_view>

namespace OpenNFS::PS1 {
    using Bytes = std::span<std::uint8_t const>;
    inline unsigned Little(Bytes b) {
        if (b.size() < 4) throw std::runtime_error("Short PS1 field");
        return b[0] | unsigned(b[1]) << 8 | unsigned(b[2]) << 16 | unsigned(b[3]) << 24;
    }

    // The PT field grammar is shared. Validate the platform before using
    // LibOpenNFS's scalar reader, then handle the PS1 payload here.
    inline auto Header(Bytes b) {
        if (Little(b) != 0x15450) throw std::runtime_error("Expected PS1 PT header");
        auto const n = std::min<std::size_t>(b.size(), 4096);
        std::vector<std::uint8_t> fields(b.begin(), b.begin()+n);
        fields[2] = 0;
        return LibOpenNFS::Shared::ParseEaAudioHeader(fields);
    }

    struct Predictor {
        int last{}, previous{};
        void Decode(Bytes frame, std::span<std::int16_t> out, unsigned stride) {
            static constexpr int coeff[5][2]{{0,0},{60,0},{115,-52},{98,-55},{122,-60}};
            if (frame.size()<16 || frame[0]>>4 >= 5 || !stride || out.size() <= 27ull*stride)
                throw std::runtime_error("Invalid PS1 ADPCM frame");
            auto const &c = coeff[frame[0]>>4];
            for (unsigned i=0; i<28; ++i) {
                int const nibble = (frame[2+i/2] >> (4*(i%2))) & 15;
                int const delta = (((nibble ^ 8)-8)*4096) >> (frame[0]&15);
                int const value = delta + (last*c[0]+previous*c[1])/64;
                previous = last;
                last = std::clamp(value,-32768,32767);
                out[i*stride] = static_cast<std::int16_t>(last);
            }
        }
    };

    class Bank {
        std::vector<std::uint8_t> data;
      public:
        explicit Bank(std::filesystem::path const &path) {
            auto const size = std::filesystem::file_size(path);
            if (size<12 || size>8388608) throw std::runtime_error("Invalid PS1 bank size");
            data.resize(size);
            if (!std::ifstream(path,std::ios::binary).read(reinterpret_cast<char*>(data.data()),size)
                || Little(data)!=0x6c4b4e42 || data[4]!=2)
                throw std::runtime_error("Invalid PS1 bank");
        }
        NFS4::BankSample Load(unsigned slot, bool loop=true) const {
            Bytes b(data);
            auto const entry = 12ull+4ull*slot;
            if (slot >= (Little(b.subspan(6))&65535) || entry+4>b.size()) throw std::runtime_error("Missing bank slot");
            auto const offset = Little(b.subspan(entry));
            if (!offset || entry+offset>=b.size()) throw std::runtime_error("Empty bank slot");
            auto h = Header(b.subspan(entry+offset));
            auto &fmt = h.format;
            auto const blocks = (fmt.sampleFrames+27ull)/28;
            auto const length = blocks*16;
            if (fmt.channels>2 || h.dataOffset+length*fmt.channels>b.size()) throw std::runtime_error("Short PS1 sample");
            std::vector<std::int16_t> pcm(blocks*28*fmt.channels);
            unsigned start=0, end=fmt.sampleFrames;
            for (unsigned ch=0; ch<fmt.channels; ++ch) {
                Predictor filter;
                for (unsigned i=0; i<blocks; ++i) {
                    auto frame=b.subspan(h.dataOffset+ch*length+i*16,16);
                    if (frame[1]==6 && !ch) start=i*28;
                    filter.Decode(frame,std::span(pcm).subspan(i*28*fmt.channels+ch),fmt.channels);
                    if (frame[1]&1) { end=std::min(end,(i+1)*28); break; }
                }
            }
            fmt.sampleFrames=end;
            pcm.resize(end*fmt.channels);
            NFS4::BankSample sample{PcmSample(fmt,std::move(pcm),loop?start:0,loop?end:0),{},{}};
            sample.pitch.rootNote=h.SignedProperty(7,60);
            sample.pitch.pitchDepthCents=h.SignedProperty(10,12)*100;
            sample.pitch.baseCents=h.SignedProperty(16);
            sample.volume.baseVolume=h.SignedProperty(14,127);
            return sample;
        }
    };

    inline std::string CarBank(std::string_view id, bool nearby=false) {
        if (id.starts_with("zs")) id.remove_prefix(2);
        else if (id.starts_with('z')) id.remove_prefix(1);
        std::string name="bonus";
        for (auto [car,bank] : std::array<std::pair<char const*,char const*>,8>{{
            {"diab","blmdb"},{"coun","blmctr"},{"corv","bcvc5"},{"jagr","bjagxj"},
            {"mclk","bmrccg"},{"nazc","bnzcc2"},{"f355","bf355"},{"f550","bf550"}}})
            if (id==car) name=bank;
        return (nearby?"zo":"z")+name+".bnk";
    }
}
