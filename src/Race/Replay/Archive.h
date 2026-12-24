#pragma once
#include <cstdint>
#include <cstring>
#include <optional>
#include <stdexcept>
#include <string>
#include <type_traits>
#include <vector>

namespace OpenNFS::Replay {
    // Bytes in or out. One function per type does both, so what is written is what is read. Values go field by field:
    // a struct's padding or a compiler's layout never reaches a file.
    class Archive {
      public:
        Archive() = default; // to write
        explicit Archive(std::vector<std::uint8_t> bytes) : m_bytes(std::move(bytes)), m_reading(true) {}

        [[nodiscard]] bool Reading() const { return m_reading; }
        [[nodiscard]] std::vector<std::uint8_t> const &Bytes() const { return m_bytes; }
        [[nodiscard]] std::size_t Left() const { return m_bytes.size() - m_at; }

        template <class... T> void operator()(T &...values) { (One(values), ...); }
        // least: bytes an item takes at the very least, so that a damaged count cannot ask for all the memory.
        template <class List, class Each> void Items(List &list, std::size_t least, Each &&each) {
            auto count = std::uint32_t(list.size());
            One(count);
            if (m_reading) {
                if (std::size_t(count) * least > Left()) throw std::runtime_error("The replay file is damaged");
                list.clear();
                list.resize(count);
            }
            for (auto &item : list) each(item);
        }

      private:
        template <class T> void One(T &value) {
            if constexpr (std::is_same_v<T, bool>) {
                std::uint8_t byte = value;
                Raw(&byte, 1);
                value = byte != 0;
            } else {
                static_assert(std::is_arithmetic_v<T> || std::is_enum_v<T>);
                Raw(&value, sizeof value);
            }
        }
        void One(std::string &text) {
            auto count = std::uint16_t(std::min<std::size_t>(text.size(), 65535));
            One(count);
            if (m_reading) {
                if (count > Left()) throw std::runtime_error("The replay file is damaged");
                text.resize(count);
            }
            Raw(text.data(), count);
        }
        template <class T> void One(std::optional<T> &value) {
            bool has = value.has_value();
            One(has);
            if (m_reading) value = has ? std::optional<T>{T{}} : std::nullopt;
            if (has) One(*value);
        }
        void Raw(void *data, std::size_t size) {
            auto *bytes = static_cast<std::uint8_t *>(data);
            if (m_reading) {
                if (size > Left()) throw std::runtime_error("The replay file is damaged");
                std::memcpy(bytes, m_bytes.data() + m_at, size);
                m_at += size;
            } else m_bytes.insert(m_bytes.end(), bytes, bytes + size);
        }
        std::vector<std::uint8_t> m_bytes;
        std::size_t m_at{};
        bool m_reading{};
    };
    template <class V> void Vector(Archive &file, V &v) { file(v.x, v.y, v.z); }
}
