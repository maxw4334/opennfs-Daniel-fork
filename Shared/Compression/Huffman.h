#pragma once
#include <array>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <vector>

namespace LibOpenNFS::Shared {
    // EA's Huffman packing: 30fb plain, 32fb of differences, 34fb of differences between differences. Big-endian bits.
    inline std::vector<std::uint8_t> UnpackHuffman(std::span<std::uint8_t const> data) {
        std::size_t at = 0;
        auto const bits = [&](unsigned count) {
            if (at + count > data.size() * 8) throw std::runtime_error("Truncated Huffman data");
            std::uint32_t value = 0;
            for (; count; --count, ++at) value = value << 1 | (data[at / 8] >> (7 - at % 8) & 1u);
            return value;
        };
        auto const number = [&] {
            unsigned length = 2;
            while (!bits(1))
                if (++length > 16) throw std::runtime_error("Invalid Huffman number");
            return bits(length) + (1u << length) - 4;
        };
        auto type = bits(16);
        if (type & 0x100) { bits(24); type &= ~0x100u; }
        if (type != 0x30fb && type != 0x32fb && type != 0x34fb) throw std::runtime_error("Not Huffman data");
        std::size_t const size = bits(24);
        auto const escape = bits(8);

        constexpr unsigned Longest = 16;
        std::array<unsigned, Longest + 1> first{}, codes{}, place{}; // of each code length
        unsigned total = 0, code = 0, longest = 0;
        for (unsigned length = 1;; ++length) {
            if (length > Longest) throw std::runtime_error("Invalid Huffman table");
            code <<= 1;
            first[length] = code;
            place[length] = total;
            codes[length] = number();
            total += codes[length];
            code += codes[length];
            longest = length;
            if (total > 256 || code > 1u << length) throw std::runtime_error("Invalid Huffman table");
            if (codes[length] && code == 1u << length) break;
        }
        std::array<bool, 256> used{};
        std::vector<std::uint8_t> symbols;
        std::uint8_t next = 255;
        for (unsigned i = 0; i < total; ++i) {
            for (unsigned skip = number() % 256 + 1; skip;)
                if (!used[++next]) --skip;
            used[next] = true;
            symbols.push_back(next);
        }

        std::vector<std::uint8_t> result;
        result.reserve(size);
        while (true) {
            unsigned length = 0, value = 0;
            do {
                if (++length > longest) throw std::runtime_error("Invalid Huffman code");
                value = value << 1 | bits(1);
            } while (value < first[length] || value - first[length] >= codes[length]);
            auto const symbol = symbols[place[length] + value - first[length]];
            if (symbol != escape) result.push_back(symbol);
            else if (auto const repeat = number()) {
                if (result.empty()) throw std::runtime_error("Invalid Huffman run");
                result.insert(result.end(), repeat, std::uint8_t(result.back()));
            } else if (bits(1)) break;
            else result.push_back(std::uint8_t(bits(8)));
            if (result.size() > size) throw std::runtime_error("Too much Huffman data");
        }
        if (result.size() != size) throw std::runtime_error("Too little Huffman data");
        std::uint8_t value = 0, step = 0;
        if (type != 0x30fb)
            for (auto &byte : result) {
                step = type == 0x34fb ? std::uint8_t(step + byte) : byte;
                byte = value = std::uint8_t(value + step);
            }
        return result;
    }
}
