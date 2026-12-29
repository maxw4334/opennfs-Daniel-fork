#pragma once
#include "../SampleVoice.h"
#include <cctype>
#include <filesystem>
#include <fstream>
#include <initializer_list>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace OpenNFS::NFS4 {
    enum class RadioLanguage { None, English, French, German };
    // Who polices a track of the PC game (the PlayStation tracks go by the same names). Celtic Ruins and Durham Road
    // have the PC game's own British police, and the PC game never recorded any others.
    constexpr RadioLanguage LocalRadio(std::string_view place) {
        if (place == "france") return RadioLanguage::French;
        if (place == "germany") return RadioLanguage::German;
        if (place == "coastal" || place == "park" || place == "snowy") return RadioLanguage::English;
        return RadioLanguage::None;
    }

    // Police speech of the PlayStation disc: zzzzzeng/fre/ger.viv. Each phrase group is a pair of files. "x.hdr" lists the
    // recordings by key, the first being the officer (0..3) for groups that begin with c, and "x.dat" holds one small
    // sound bank for each. Groups and keys mean the same in every language, so callers ask by meaning.
    class DiscSpeech {
        struct Place { std::uint32_t offset{}, size{}; };
        struct Recording { std::vector<std::uint8_t> key; std::uint32_t offset{}, size{}; };
        std::ifstream m_file;
        std::map<std::string, Place> m_index;
        std::map<std::string, std::vector<Recording>> m_groups;

        std::vector<std::uint8_t> Read(std::uint32_t offset, std::uint32_t size) {
            std::vector<std::uint8_t> bytes(size);
            m_file.clear();
            m_file.seekg(offset);
            if (!m_file.read(reinterpret_cast<char *>(bytes.data()), std::streamsize(size))) throw std::runtime_error("Police speech file ends early");
            return bytes;
        }
        std::vector<Recording> const &Group(std::string const &name) {
            if (auto const known = m_groups.find(name); known != m_groups.end()) return known->second;
            auto &group = m_groups[name];
            auto const header = m_index.find(name + ".hdr"), data = m_index.find(name + ".dat");
            if (header == m_index.end() || data == m_index.end()) return group;
            auto const bytes = Read(header->second.offset, header->second.size);
            if (bytes.size() < 8) return group;
            std::size_t const keys = bytes[2], count = bytes[3];
            if (bytes.size() < 8 + count * (2 + keys)) return group;
            for (std::size_t i = 0; i < count; ++i) {
                auto const *entry = bytes.data() + 8 + i * (2 + keys);
                std::uint32_t const at = (std::uint32_t(entry[0]) << 8 | entry[1]) * 256u;
                if (at >= data->second.size || (!group.empty() && at < group.back().offset - data->second.offset)) return group = {}, group;
                if (!group.empty()) group.back().size = data->second.offset + at - group.back().offset;
                group.push_back({{entry + 2, entry + 2 + keys}, data->second.offset + at, data->second.size - at});
            }
            return group;
        }

      public:
        explicit DiscSpeech(std::filesystem::path const &archive) : m_file(archive, std::ios::binary) {
            auto big = [](std::uint8_t const *b) { return std::uint32_t(b[0]) << 24 | std::uint32_t(b[1]) << 16 | std::uint32_t(b[2]) << 8 | b[3]; };
            std::uint8_t head[16];
            std::error_code ec;
            auto const total = std::filesystem::file_size(archive, ec);
            if (ec || !m_file.read(reinterpret_cast<char *>(head), 16) || std::string_view(reinterpret_cast<char *>(head), 4) != "BIGF")
                throw std::runtime_error("No police speech in " + archive.string());
            std::uint32_t const count = big(head + 8), end = big(head + 12);
            if (end < 16 || end > total || end > 1u << 20) throw std::runtime_error("Bad police speech file " + archive.string());
            auto const list = Read(0, end);
            std::size_t at = 16;
            for (std::uint32_t i = 0; i < count && at + 8 < list.size(); ++i) {
                Place const place{big(&list[at]), big(&list[at + 4])};
                std::string name;
                for (at += 8; at < list.size() && list[at]; ++at) name += char(std::tolower(list[at]));
                ++at;
                if (name.starts_with("j:")) name.erase(0, 2);
                if (std::uint64_t(place.offset) + place.size <= total) m_index[name] = place;
            }
        }
        // The turn'th of the recordings with this key, going round them.
        std::optional<PcmSample> Say(std::string const &group, std::initializer_list<unsigned> key, unsigned turn = 0) {
            std::vector<Recording const *> fit;
            for (auto const &r : Group(group))
                if (std::equal(key.begin(), key.end(), r.key.begin(), r.key.end(), [](unsigned a, std::uint8_t b) { return a == b; })) fit.push_back(&r);
            if (fit.empty()) return {};
            auto const &r = *fit[turn % fit.size()];
            try {
                LibOpenNFS::Shared::EaSoundBank const bank(Read(r.offset, r.size));
                for (std::size_t i = 0; i < bank.Sounds().size(); ++i)
                    if (!bank.Sounds()[i].empty()) {
                        auto sample = PcmSample::FromBank(bank, i);
                        return sample.LoopEnd() ? std::nullopt : std::optional(std::move(sample));
                    }
            } catch (std::exception const &) {}
            return {};
        }
        // Two phrases as one: "I'm in pursuit of" "a red sports car".
        static std::optional<PcmSample> Join(std::optional<PcmSample> const &first, std::optional<PcmSample> const &second) {
            if (!first || !second || first->Format().channels != 1 || second->Format().channels != 1) return {};
            auto format = first->Format();
            std::vector<std::int16_t> pcm;
            auto sound = [](float value) { return std::int16_t(std::lround(std::clamp(value * 32768.f, -32768.f, 32767.f))); };
            for (std::uint32_t i = 0; i < format.sampleFrames; ++i) pcm.push_back(sound(first->At(i, 0)));
            pcm.insert(pcm.end(), format.sampleRate / 25, 0);
            double const step = double(second->Format().sampleRate) / format.sampleRate;
            for (double at = 0; at < second->Format().sampleFrames; at += step) pcm.push_back(sound(second->At(std::uint32_t(at), 0)));
            format.sampleFrames = std::uint32_t(pcm.size());
            return PcmSample(format, std::move(pcm));
        }
    };

    // Colours as the disc numbers them, from the paint codes used for the PC files.
    constexpr unsigned DiscColour(std::string_view paint) {
        if (paint == "bk") return 1;
        if (paint == "bl") return 2;
        if (paint == "gr") return 4;
        if (paint == "or") return 6;
        if (paint == "pu") return 8;
        if (paint == "rd") return 9;
        if (paint == "sv" || paint == "dk") return 10;
        if (paint == "wt") return 13;
        if (paint == "yl") return 14;
        return 5; // just "a sports car"
    }

    // Where the police say they are, from the table in the PlayStation game's nfs4.exe (0x80112df8). Its tracks have the
    // PC game's road rows, so this holds for both. Read from the original: please do not hand-edit.
    struct DiscPlace { char const *track, *name; unsigned short start, end; };
    inline constexpr DiscPlace DiscPlaces[]{
        {"snowy", "cab", 45, 56}, {"snowy", "cab", 70, 76}, {"snowy", "baov", 188, 191}, {"snowy", "tun", 250, 260}, {"snowy", "scrv", 304, 340},
        {"snowy", "twr", 480, 483}, {"snowy", "brg", 588, 600}, {"snowy", "frm", 660, 666}, {"snowy", "tun", 690, 699}, {"snowy", "pike", 794, 847},
        {"snowy", "ltun", 855, 910}, {"snowy", "icec", 911, 950},
        {"coastal", "mar", 0, 20}, {"coastal", "bay", 110, 130}, {"coastal", "rarc", 185, 188}, {"coastal", "scrv", 236, 260}, {"coastal", "lth", 305, 318},
        {"coastal", "ruin", 456, 470}, {"coastal", "spfl", 616, 618}, {"coastal", "brg", 632, 638}, {"coastal", "tbrg", 639, 656}, {"coastal", "brg", 657, 662},
        {"coastal", "ltun", 806, 839}, {"coastal", "tun", 959, 975}, {"coastal", "bgdr", 990, 1025}, {"coastal", "mar", 1061, 65535}, // round the start line
        {"france", "over", 57, 59}, {"france", "over", 96, 99}, {"france", "over", 139, 142}, {"france", "tun", 156, 165}, {"france", "fld", 222, 260},
        {"france", "brg", 264, 274}, {"france", "stun", 365, 416}, {"france", "htou", 545, 551}, {"france", "rarc", 661, 662}, {"france", "ruin", 679, 705},
        {"france", "tun", 869, 877}, {"france", "ogt", 914, 929},
        {"park", "trnx", 1, 2}, {"park", "lsp", 94, 96}, {"park", "cab", 162, 163}, {"park", "hsv", 170, 300}, {"park", "pent", 305, 309}, {"park", "tun", 465, 474},
        {"park", "brg", 575, 593}, {"park", "ltun", 693, 709},
        {"germany", "fld", 17, 45}, {"germany", "omus", 118, 120}, {"germany", "kngm", 265, 275}, {"germany", "vill", 330, 398}, {"germany", "scrv", 570, 627},
        {"germany", "stun", 637, 657}, {"germany", "hpin", 705, 742}, {"germany", "over", 760, 765}, {"germany", "arch", 818, 821}, {"germany", "ltun", 940, 1017},
    };
}
