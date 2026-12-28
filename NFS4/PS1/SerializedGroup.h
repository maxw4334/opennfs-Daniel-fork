#pragma once
#include <cstdint>
#include <cstring>
#include <optional>
#include <span>
#include <stdexcept>
#include <vector>

namespace LibOpenNFS::NFS4::PS1 {
    using Bytes = std::span<std::uint8_t const>;

    // Little endian reads that never leave the data.
    template <typename T> T Read(Bytes bytes, std::size_t at) {
        T value;
        if (at > bytes.size() || bytes.size() - at < sizeof(T)) throw std::runtime_error("Truncated High Stakes PS1 data");
        std::memcpy(&value, bytes.data() + at, sizeof(T));
        return value;
    }

    // The tree a .GRP track is made of: type, length with this header, an unused word, how many elements.
    struct SerializedGroup {
        static constexpr std::size_t HeaderBytes = 16;
        std::uint32_t type{}, count{};
        Bytes data;

        static SerializedGroup At(Bytes bytes, std::size_t offset = 0) {
            auto const length = Read<std::uint32_t>(bytes, offset + 4);
            if (length < HeaderBytes || length > bytes.size() - offset) throw std::runtime_error("Invalid High Stakes PS1 group length");
            return {Read<std::uint32_t>(bytes, offset), Read<std::uint32_t>(bytes, offset + 12), bytes.subspan(offset + HeaderBytes, length - HeaderBytes)};
        }
        // Only for groups whose elements are groups.
        std::vector<SerializedGroup> Children() const {
            std::vector<SerializedGroup> children;
            std::size_t at = 0;
            for (std::uint32_t i = 0; i < count; ++i) {
                children.push_back(At(data, at));
                at += (HeaderBytes + children.back().data.size() + 3) & ~std::size_t(3);
            }
            return children;
        }
    };
    inline std::optional<SerializedGroup> Find(std::vector<SerializedGroup> const &groups, std::uint32_t type) {
        for (auto const &group : groups)
            if (group.type == type) return group;
        return std::nullopt;
    }
    inline SerializedGroup Need(std::vector<SerializedGroup> const &groups, std::uint32_t type) {
        if (auto group = Find(groups, type)) return *group;
        throw std::runtime_error("High Stakes PS1 track lacks group " + std::to_string(type));
    }
}
