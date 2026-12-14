#pragma once
#include "PS1Audio.h"
#include <Shared/Audio/EaAudioStream.h>

namespace OpenNFS {
    // Each SCDl payload stores all left frames followed by all right frames.
    // Preserve predictor history per channel across blocks within a section.
    inline void PS1DecodeMusicPayload(PS1::Bytes payload, PS1::Predictor (&filters)[2],
                                      std::vector<std::int16_t> &out) {
        if (payload.empty() || payload.size()%32) throw std::runtime_error("Invalid stereo payload");
        auto const count=payload.size()/32;
        out.resize(count*56);
        for (unsigned ch=0; ch<2; ++ch)
            for (std::size_t i=0; i<count; ++i)
                filters[ch].Decode(payload.subspan((ch*count+i)*16,16),
                                   std::span(out).subspan(i*56+ch),2);
    }

    class MusicStream {
        std::unique_ptr<LibOpenNFS::Shared::EaAudioStream> pc;
        std::ifstream file;
        LibOpenNFS::Shared::AudioFormat format{};
        PS1::Predictor filters[2]{};
        unsigned remaining{};
        std::vector<std::uint8_t> block;
        unsigned Chunk() {
            std::array<std::uint8_t,8> head{};
            if (!file.read(reinterpret_cast<char*>(head.data()),8)) throw std::runtime_error("Missing PS1 music chunk");
            auto size=PS1::Little(PS1::Bytes(head).subspan(4));
            if (size<12 || size>65536) throw std::runtime_error("Invalid PS1 chunk size");
            block.resize(size-8);
            if (!file.read(reinterpret_cast<char*>(block.data()),size-8)) throw std::runtime_error("Short PS1 chunk");
            return PS1::Little(head);
        }
        void Begin() {
            if (Chunk()!=0x6c484353) throw std::runtime_error("Expected SCHl");
            format=PS1::Header(PS1::Bytes(block).subspan(4)).format;
            if (format.channels!=2 || Chunk()!=0x6c434353) throw std::runtime_error("Invalid PS1 stereo stream");
            remaining=format.sampleFrames;
            filters[0]=filters[1]={};
        }
      public:
        MusicStream(std::filesystem::path const &path, std::uint64_t offset) {
            file.open(path,std::ios::binary);
            std::array<std::uint8_t,16> head{};
            if (file.seekg(offset).read(reinterpret_cast<char*>(head.data()),16) &&
                PS1::Little(PS1::Bytes(head).subspan(12))==0x15450) {
                file.seekg(offset);
                Begin();
            } else {
                file.close();
                pc=std::make_unique<LibOpenNFS::Shared::EaAudioStream>(path,offset);
                format=pc->Format();
            }
        }
        auto const &Format() const { return format; }
        bool NextSection() {
            if (pc) { bool ok=pc->NextSection(); if(ok) format=pc->Format(); return ok; }
            if (file.peek()==EOF) return false;
            Begin();
            return true;
        }
        bool ReadBlock(std::vector<std::int16_t> &out) {
            if (pc) return pc->ReadBlock(out);
            auto kind=Chunk();
            if (kind==0x6c454353) {
                if (remaining) throw std::runtime_error("Incomplete PS1 music section");
                return false;
            }
            if (kind!=0x6c444353 || block.size()<=8 || (block.size()-8)%32) throw std::runtime_error("Invalid SCDl");
            auto const count=(block.size()-8)/32;
            PS1DecodeMusicPayload(PS1::Bytes(block).subspan(8), filters, out);
            // The final ADPCM frame can contain up to 27 padding samples.
            auto const frames=std::min<unsigned>(remaining,count*28);
            if (count*28-frames>27) throw std::runtime_error("Excess PS1 music data");
            out.resize(frames*2);
            remaining-=frames;
            return true;
        }
    };
}
