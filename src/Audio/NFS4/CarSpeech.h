#pragma once
#include <optional>
#include <Shared/Audio/EaAudioHeader.h>
#include "../NFS3/PursuitSpeech.h"
#include "../SampleVoice.h"
#include <Shared/Audio/MicroTalk.h>

namespace OpenNFS::NFS4 {
    inline std::optional<PcmSample> PaintSpeech(std::filesystem::path const &archive, std::string const &paint, unsigned voice) {
        std::optional<PcmSample> result;
        auto const suffix = "cop"+std::to_string(voice)+".pat";
        NFS3::ReadMember(archive, paint+suffix, "nc"+suffix, [&](std::string const &bytes) {
            if (bytes.size()<12 || bytes.compare(0,4,"PT\0\2",4)) return false;
            auto raw = std::span(reinterpret_cast<std::uint8_t const *>(bytes.data()),bytes.size());
            auto size = unsigned(raw[4]) | unsigned(raw[5])<<8;
            if (size<12 || size>=raw.size() || raw[6] || raw[7]) return false;
            // Standalone PT v2 carries a length before the usual bank properties.
            std::vector<std::uint8_t> header{'P','T',0,0};
            header.insert(header.end(),raw.begin()+8,raw.begin()+size);
            auto h = LibOpenNFS::Shared::ParseEaAudioHeader(header);
            if (h.codec!=9 || h.format.channels!=1 || h.dataOffset!=size || h.format.sampleFrames>441000) return false;
            result.emplace(h.format,LibOpenNFS::Shared::DecodeMicroTalk(raw.subspan(size),h.format.sampleFrames,0,0));
            return true;
        });
        return result;
    }
}
