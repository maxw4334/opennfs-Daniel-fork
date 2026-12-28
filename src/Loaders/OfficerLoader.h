#pragma once
#include <array>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <glm/glm.hpp>
#include <iterator>
#include <optional>
#include <vector>

namespace OpenNFS {
    // The police officers of NFS III (gamedata/render/pc) and High Stakes (data/gameart): copN.fce, a model of one part,
    // and copN.art, its little pictures one after the other.
    struct OfficerModel {
        static constexpr unsigned PictureSize = 32;
        struct Vertex { glm::vec3 position, normal; glm::vec2 uv; float picture; };
        std::vector<Vertex> triangles;
        std::vector<std::array<std::uint8_t, PictureSize * PictureSize * 4>> pictures; // RGBA, stretched to one size
        float feet{};
    };

    inline std::optional<OfficerModel> LoadOfficer(std::filesystem::path const &model) {
        auto const load = [](std::filesystem::path const &path) {
            std::ifstream file(path, std::ios::binary);
            return std::vector<char>{std::istreambuf_iterator<char>(file), {}};
        };
        auto const fce = load(model), art = load(std::filesystem::path(model).replace_extension(".art"));
        auto const read = [](std::vector<char> const &from, std::size_t at, auto &into) {
            if (at + sizeof(into) > from.size()) return false;
            std::memcpy(&into, from.data() + at, sizeof(into));
            return true;
        };
        OfficerModel result;
        for (std::size_t at = 0; at + 8 <= art.size();) {
            std::uint32_t width = 0, height = 0;
            read(art, at, width);
            read(art, at + 4, height);
            if (!width || !height || width > 256 || height > 256 || at + 8 + std::size_t(width) * height * 4 > art.size()) break;
            auto &picture = result.pictures.emplace_back();
            constexpr unsigned N = OfficerModel::PictureSize;
            for (unsigned y = 0; y < N; ++y)
                for (unsigned x = 0; x < N; ++x) {
                    auto const *pixel = reinterpret_cast<std::uint8_t const *>(art.data()) + at + 8 + (std::size_t(y * height / N) * width + x * width / N) * 4;
                    std::uint8_t *out = picture.data() + (y * N + x) * 4;
                    out[0] = pixel[2]; out[1] = pixel[1]; out[2] = pixel[0]; out[3] = pixel[3];
                }
            at += 8 + std::size_t(width) * height * 4;
        }

        // High Stakes puts eight more offsets in front and its tables further back.
        std::uint32_t kind = 0;
        if (result.pictures.empty() || !read(fce, 0, kind)) return {};
        bool const highStakes = kind == 0x101014;
        std::size_t const counts = highStakes ? 8 : 4, info = highStakes ? 0x4c : 0x28, tables = highStakes ? 0x2038 : 0x1f04;
        struct { std::uint32_t triangles, vertices, pictures, vertexTable, normalTable, triangleTable; } head{};
        glm::vec3 centre{};
        constexpr std::size_t PartCentres = 12 + 4 + 16 * 12 + 4;
        if (!read(fce, counts, head) || head.triangles > 10000 || head.vertices > 10000 || !read(fce, info + PartCentres, centre)) return {};
        std::vector<glm::vec3> points(head.vertices), normals(head.vertices);
        for (std::size_t v = 0; v < head.vertices; ++v) {
            if (!read(fce, tables + head.vertexTable + v * 12, points[v]) || !read(fce, tables + head.normalTable + v * 12, normals[v])) return {};
            points[v] += centre;
            result.feet = v ? std::min(result.feet, points[v].y) : points[v].y;
        }
        struct Triangle { std::uint32_t picture, vertex[3]; std::uint16_t padding[6]; std::uint32_t flags; float u[3], v[3]; };
        static_assert(sizeof(Triangle) == 56);
        for (std::size_t t = 0; t < head.triangles; ++t) {
            Triangle triangle;
            if (!read(fce, tables + head.triangleTable + t * sizeof(Triangle), triangle)) return {};
            for (int i = 0; i < 3; ++i) {
                auto const v = triangle.vertex[i];
                if (v >= points.size()) return {};
                result.triangles.push_back({points[v], normals[v], {triangle.u[i], triangle.v[i]}, float(triangle.picture % result.pictures.size())});
            }
        }
        return result;
    }

    // From the game being played if it is there, else from the other one; each has all five.
    inline std::optional<OfficerModel> FindOfficer(std::filesystem::path const &resources, unsigned index, bool highStakes) {
        std::array<std::filesystem::path, 2> folders{resources / "NFS_3/gamedata/render/pc", resources / "NFS_4/data/gameart"};
        if (highStakes) std::swap(folders[0], folders[1]);
        for (auto const &folder : folders)
            for (std::string const &name : {"cop" + std::to_string(index) + ".fce", "COP" + std::to_string(index) + ".FCE"})
                if (std::error_code ec; std::filesystem::exists(folder / name, ec))
                    if (auto model = LoadOfficer(folder / name)) return model;
        return {};
    }
}
