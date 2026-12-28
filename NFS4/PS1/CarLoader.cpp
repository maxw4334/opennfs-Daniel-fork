#include "CarLoader.h"
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <fstream>
#include <map>
#include <span>
#include <stdexcept>

namespace LibOpenNFS::NFS4::PS1 {
    namespace {
        using Bytes = std::vector<std::uint8_t>;
        constexpr unsigned PartCount = 57, FirstPart = 0x24c, PartHeader = 28;
        constexpr float VertexMetres = 1.f / 256, PositionMetres = 1.f / 65536;
        constexpr std::uint8_t PaintCode = 224;    // as High Stakes' PC textures mark primary paint
        constexpr float Brightness = 1.6f;         // the console lights a picture up to twice its stored brightness
        constexpr std::uint32_t Glass = 0x28;      // as on PC: semi-transparent, and a window
        // Which parts carry a normal for each vertex (racing cars only; traffic has none).
        constexpr std::array<bool, PartCount> HasNormals = [] {
            std::array<bool, PartCount> result{};
            for (unsigned part : {0, 8, 10, 41, 42, 45, 46}) result[part] = true;
            return result;
        }();
        // The order in which the game puts a car's pictures in its table; faces refer to them by this number.
        constexpr std::array<std::string_view, 51> Pictures{
            "frnt", "rear", "side", "top1", "top2", "dHiF", "dHiR", "dHiS", "dTp1", "dTop", "dLoF", "dLoR", "dLoS",
            "wndw", "ftdm", "splr", "ext2", "ext3", "ext4", "whl ", "ext1", "botm", "whlI", "tred", "bROf", "bSOf",
            "rvOf", "sFOf", "sROf", "ltOf", "bROn", "bSOn", "shdw", "sFOn", "sROn", "ltOn", "dcl1", "dcl2", "dcl3",
            "dcl4", "dcl5", "dcl6", "ins0", "ins1", "ins2", "ins3", "ins4", "ins5", "ins6", "ins7", "ins8"};
        constexpr unsigned WindowPicture = 13;

        std::uint32_t U32(std::span<std::uint8_t const> data, std::size_t at, bool big = false) {
            if (at + 4 > data.size()) throw std::runtime_error("PS1 High Stakes car: file too short");
            return big ? std::uint32_t(data[at]) << 24 | std::uint32_t(data[at + 1]) << 16 | std::uint32_t(data[at + 2]) << 8 | data[at + 3]
                       : std::uint32_t(data[at + 3]) << 24 | std::uint32_t(data[at + 2]) << 16 | std::uint32_t(data[at + 1]) << 8 | data[at];
        }
        std::uint16_t U16(std::span<std::uint8_t const> data, std::size_t at) {
            if (at + 2 > data.size()) throw std::runtime_error("PS1 High Stakes car: file too short");
            return std::uint16_t(data[at] | data[at + 1] << 8);
        }

        struct Picture {
            unsigned width{}, height{}, left{}, top{}; // left, top: its place in video memory, which faces count from
            std::vector<std::uint8_t> index;           // 0-15 for each pixel
            std::array<std::uint16_t, 16> own{};
            std::vector<std::uint16_t> paints;         // 16 entries for each paint, when it is painted
        };

        std::vector<std::uint16_t> ReadPalette(std::span<std::uint8_t const> data, std::size_t at) {
            std::vector<std::uint16_t> colours(U16(data, at + 4));
            for (std::size_t i = 0; i < colours.size(); ++i) colours[i] = U16(data, at + 16 + i * 2);
            return colours;
        }

        std::map<std::string, Picture> ReadPictures(Bytes const &data) {
            std::map<std::string, Picture> pictures;
            std::string last;
            for (std::uint32_t i = 0, count = U32(data, 8); i < count; ++i) {
                std::size_t const entry = 16 + i * 8, at = U32(data, entry + 4);
                std::string const name(data.begin() + std::ptrdiff_t(entry), data.begin() + std::ptrdiff_t(entry + 4));
                std::uint32_t const head = U32(data, at), next = head >> 8;
                if (!next) continue;
                auto const palette = ReadPalette(data, at + next);
                if ((head & 255) == 0x41) { // a stand-in one pixel large that brings the paints of the picture before it
                    if (auto const painted = pictures.find(last); painted != pictures.end() && palette.size() == 256) painted->second.paints = palette;
                    continue;
                }
                if ((head & 255) != 0x40) continue;
                Picture picture;
                picture.width = U16(data, at + 4);
                picture.height = U16(data, at + 6);
                picture.left = U16(data, at + 12) * 4u;
                picture.top = U16(data, at + 14);
                std::copy_n(palette.begin(), std::min<std::size_t>(16, palette.size()), picture.own.begin());
                std::size_t const stride = (picture.width + 3) / 4 * 2;
                if (at + 16 + stride * picture.height > data.size()) throw std::runtime_error("PS1 High Stakes car: picture cut short");
                for (unsigned y = 0; y < picture.height; ++y)
                    for (unsigned x = 0; x < picture.width; ++x) {
                        auto const pair = data[at + 16 + y * stride + x / 2];
                        picture.index.push_back(x & 1 ? pair >> 4 : pair & 15);
                    }
                pictures.insert_or_assign(name, std::move(picture));
                last = name;
            }
            return pictures;
        }

        glm::vec3 Colour(std::uint16_t c) { return glm::vec3(c & 31, c >> 5 & 31, c >> 10 & 31) / 31.f; }

        // Every paint is a full palette of its own. The engine keeps one picture and a colour to multiply it with, so
        // find the shades and colours whose products come closest to those palettes.
        struct Paint {
            std::vector<glm::vec3> tints;
            std::map<std::string, std::array<float, 16>> shade; // below zero: not painted
        };
        std::vector<unsigned> DistinctPaints(std::map<std::string, Picture> const &pictures) {
            std::vector<unsigned> result;
            std::vector<std::vector<std::uint16_t>> seen;
            // The second eight repeat the first.
            for (unsigned paint = 0; paint < 8; ++paint) {
                std::vector<std::uint16_t> all;
                for (auto const *name : {"frnt", "side", "top1", "top2"})
                    if (auto const at = pictures.find(name); at != pictures.end() && !at->second.paints.empty())
                        all.insert(all.end(), at->second.paints.begin() + paint * 16, at->second.paints.begin() + paint * 16 + 16);
                if (all.empty() || std::ranges::find(seen, all) != seen.end()) continue;
                seen.push_back(all);
                result.push_back(paint);
            }
            return result;
        }
        Paint FindPaint(std::map<std::string, Picture> const &pictures, std::vector<unsigned> const &paints) {
            Paint result;
            if (paints.size() < 2) return result;
            struct Entry { std::string picture; unsigned index; std::vector<glm::vec3> colours; float shade; };
            std::vector<Entry> entries;
            for (auto const &[name, picture] : pictures) {
                if (picture.paints.empty()) continue;
                result.shade[name].fill(-1.f);
                for (unsigned i = 0; i < 16; ++i) {
                    bool changes = false;
                    for (auto const paint : paints) changes |= picture.paints[paint * 16 + i] != picture.paints[paints[0] * 16 + i];
                    if (!changes) continue;
                    Entry entry{name, i, {}, 0};
                    for (auto const paint : paints) entry.colours.push_back(Colour(picture.paints[paint * 16 + i]));
                    for (auto const &c : entry.colours) entry.shade += (c.r + c.g + c.b) / float(3 * paints.size());
                    entries.push_back(std::move(entry));
                }
            }
            if (entries.empty()) return {};
            result.tints.resize(paints.size());
            for (int pass = 0; pass < 12; ++pass) {
                for (std::size_t k = 0; k < paints.size(); ++k) {
                    glm::vec3 sum{};
                    float weight = 0;
                    for (auto const &entry : entries) { sum += entry.colours[k] * entry.shade; weight += entry.shade * entry.shade; }
                    result.tints[k] = sum / std::max(weight, 1e-6f);
                }
                for (auto &entry : entries) {
                    float sum = 0, weight = 0;
                    for (std::size_t k = 0; k < paints.size(); ++k) { sum += glm::dot(entry.colours[k], result.tints[k]); weight += glm::dot(result.tints[k], result.tints[k]); }
                    entry.shade = sum / std::max(weight, 1e-6f);
                }
            }
            float brightest = 0;
            for (auto const &entry : entries) brightest = std::max(brightest, entry.shade);
            for (auto &entry : entries) result.shade[entry.picture][entry.index] = entry.shade / brightest;
            for (auto &tint : result.tints) tint = tint * brightest * Brightness;
            return result;
        }

        std::string PaintName(glm::vec3 c) {
            float const high = std::max({c.r, c.g, c.b}), low = std::min({c.r, c.g, c.b}), range = high - low;
            if (range < .22f * high) return high > .95f ? "White" : high > .5f ? "Silver" : high > .3f ? "Grey" : "Black";
            float hue = high == c.r ? (c.g - c.b) / range : high == c.g ? 2 + (c.b - c.r) / range : 4 + (c.r - c.g) / range;
            hue = std::fmod(hue * 60 + 360, 360.f);
            std::string const name = hue < 15 || hue >= 320 ? "Red" : hue < 40 ? "Orange" : hue < 70 ? "Yellow" : hue < 165 ? "Green" : hue < 200 ? "Teal" : hue < 265 ? "Blue" : "Purple";
            return high < .45f ? "Dark " + std::string(1, char(std::tolower(name[0]))) + name.substr(1) : name;
        }

        struct Face { std::uint16_t flags; std::uint8_t picture; std::array<std::uint8_t, 3> corner; std::array<glm::vec2, 3> place; };
        struct Part { glm::vec3 position{}; std::vector<glm::vec3> vertices, normals; std::vector<Face> faces; };

        std::vector<Part> ReadParts(Bytes const &data, bool normals) {
            std::vector<Part> parts(PartCount);
            std::size_t at = FirstPart;
            for (unsigned i = 0; i < PartCount; ++i) {
                unsigned const vertices = U16(data, at), faces = U16(data, at + 2);
                auto &part = parts[i];
                for (int k = 0; k < 3; ++k) part.position[k] = float(std::int32_t(U32(data, at + 4 + std::size_t(k) * 4))) * PositionMetres;
                at += PartHeader;
                auto const read = [&](std::vector<glm::vec3> &out) {
                    for (unsigned v = 0; v < vertices; ++v, at += 6)
                        out.emplace_back(std::int16_t(U16(data, at)), std::int16_t(U16(data, at + 2)), std::int16_t(U16(data, at + 4)));
                    at += vertices % 2 * 2;
                };
                read(part.vertices);
                if (normals && HasNormals[i]) read(part.normals);
                for (unsigned f = 0; f < faces; ++f, at += 12) {
                    if (at + 12 > data.size()) throw std::runtime_error("PS1 High Stakes car: model cut short");
                    Face face{U16(data, at), data[at + 2], {data[at + 3], data[at + 4], data[at + 5]}, {}};
                    for (unsigned k = 0; k < 3; ++k) {
                        if (face.corner[k] >= vertices) throw std::runtime_error("PS1 High Stakes car: face without a corner");
                        face.place[k] = {data[at + 6 + k * 2], data[at + 7 + k * 2]};
                    }
                    part.faces.push_back(face);
                }
            }
            if (at != data.size()) throw std::runtime_error("PS1 High Stakes car: unexpected data after the model");
            return parts;
        }

        struct Mesh {
            std::vector<glm::vec3> vertices, normals;
            std::vector<glm::vec2> uvs;
            std::vector<std::uint32_t> textures, indices, flags;
            std::vector<bool> flat; // no normal of its own
        };

        // Faces without normals: round off gentle edges, or the two halves of a boot lid light up differently.
        void SmoothFlat(Mesh &mesh) {
            constexpr float SameSurface = .75f; // cosine of the sharpest edge still rounded, about 40 degrees
            auto const key = [](glm::vec3 p) { auto const r = glm::round(p * 256.f); return std::array{int(r.x), int(r.y), int(r.z)}; };
            std::map<std::array<int, 3>, std::vector<glm::vec3>> around;
            for (std::size_t i = 0; i < mesh.vertices.size(); ++i)
                if (mesh.flat[i]) around[key(mesh.vertices[i])].push_back(mesh.normals[i]);
            for (std::size_t i = 0; i < mesh.vertices.size(); ++i) {
                if (!mesh.flat[i]) continue;
                glm::vec3 sum{};
                for (auto const &other : around[key(mesh.vertices[i])]) if (glm::dot(other, mesh.normals[i]) > SameSurface) sum += other;
                mesh.normals[i] = glm::normalize(sum);
            }
        }
    } // namespace

    std::map<std::string, std::vector<std::uint8_t>> ReadArchive(std::filesystem::path const &path) {
        std::ifstream file(path, std::ios::binary);
        std::vector<std::uint8_t> const data((std::istreambuf_iterator<char>(file)), {});
        bool const small = data.size() > 6 && data[0] == 0xc0 && data[1] == 0xfb;
        if (!small && (data.size() < 16 || !std::equal(data.begin(), data.begin() + 4, "BIGF"))) throw std::runtime_error("No archive at " + path.string());
        unsigned const width = small ? 3 : 4; // bytes of a place or size, the highest first
        auto const number = [&](std::size_t at, unsigned count) {
            if (count > data.size() || at > data.size() - count) throw std::runtime_error("Damaged archive: " + path.string());
            std::size_t value = 0;
            for (unsigned i = 0; i < count; ++i) value = value << 8 | data[at + i];
            return value;
        };
        std::map<std::string, std::vector<std::uint8_t>> files;
        std::size_t at = small ? 6 : 16;
        for (std::size_t left = small ? number(4, 2) : number(8, 4); left; --left) {
            std::size_t const start = number(at, width), size = number(at + width, width);
            auto const name = data.begin() + std::ptrdiff_t(at + 2 * width), end = std::find(name, data.end(), 0);
            if (end == data.end() || start > data.size() || size > data.size() - start) throw std::runtime_error("Damaged archive: " + path.string());
            std::string lower(name, end);
            std::ranges::transform(lower, lower.begin(), [](unsigned char c) { return char(std::tolower(c)); });
            files.emplace(lower, std::vector<std::uint8_t>(data.begin() + std::ptrdiff_t(start), data.begin() + std::ptrdiff_t(start + size)));
            at = std::size_t(end - data.begin()) + 1;
        }
        return files;
    }

    std::filesystem::path CarArchive(std::filesystem::path const &disc, std::string const &name) {
        auto const close = disc / ("zzz" + name + "h.viv");
        std::error_code error;
        return std::filesystem::is_regular_file(close, error) ? close : disc / ("zzz" + name + ".viv");
    }

    Car LoadCar(std::filesystem::path const &disc, std::string const &name) {
        auto const files = ReadArchive(CarArchive(disc, name));
        // Racing cars split their paints over two sets of pictures, l and d; g is the wheel on show in the garage.
        std::map<std::string, Picture> pictures, darker;
        std::vector<Part> parts;
        for (auto const &[file, data] : files) {
            if (file.ends_with(".geo")) {
                try { parts = ReadParts(data, true); }
                catch (std::runtime_error const &) { parts = ReadParts(data, false); }
            } else if (file.ends_with(".psh") && !file.ends_with("g.psh")) {
                auto &into = file.ends_with("d.psh") && files.contains(file.substr(0, file.size() - 5) + "l.psh") ? darker : pictures;
                for (auto &[id, picture] : ReadPictures(data)) into.insert_or_assign(id, std::move(picture));
            }
        }
        if (parts.empty() || pictures.empty()) throw std::runtime_error("PS1 High Stakes car " + name + " has no model or no pictures");

        auto const paints = DistinctPaints(pictures);
        auto paint = FindPaint(pictures, paints);
        if (!paint.tints.empty() && !darker.empty()) {
            // The dark set has shades of its own: take the colour that gives the whole body the same average.
            for (auto const which : DistinctPaints(darker)) {
                glm::vec3 wanted{};
                float shade = 0;
                for (auto const &[id, shades] : paint.shade) {
                    auto const &light = pictures.at(id);
                    auto const dark = darker.find(id);
                    if (dark == darker.end() || dark->second.paints.empty() || dark->second.index.size() != light.index.size()) continue;
                    for (std::size_t p = 0; p < light.index.size(); ++p)
                        if (shades[light.index[p]] >= 0) { shade += shades[light.index[p]]; wanted += Colour(dark->second.paints[which * 16 + dark->second.index[p]]); }
                }
                auto const tint = wanted / std::max(shade, 1.f) * Brightness;
                if (std::ranges::none_of(paint.tints, [&](auto const &t) { return glm::distance(t, tint) < .06f; })) paint.tints.push_back(tint);
            }
        }

        Car::MetaData metadata;
        metadata.name = name;
        metadata.paintAlphaCodes = {PaintCode, -1, -1, -1};
        for (auto const &tint : paint.tints) metadata.colours.emplace_back(PaintName(tint), glm::vec4(tint, 1.f), glm::vec4(tint, 1.f));

        std::map<std::uint32_t, TrackTextureAsset> textures;
        std::array<Picture const *, Pictures.size()> table{};
        unsigned widest = 1, tallest = 1;
        for (std::uint32_t id = 0; id < Pictures.size(); ++id) {
            auto const found = pictures.find(std::string(Pictures[id]));
            if (found == pictures.end()) continue;
            auto const &picture = found->second;
            table[id] = &picture;
            widest = std::max(widest, picture.width);
            tallest = std::max(tallest, picture.height);
            auto const shades = paint.shade.find(found->first);
            std::vector<std::uint8_t> pixels;
            pixels.reserve(picture.index.size() * 4);
            for (auto const index : picture.index) {
                // A car in one livery has that in each of its paints; the picture's own palette is the first of them.
                std::uint16_t const entry = picture.paints.empty() ? picture.own[index] : picture.paints[index];
                bool const painted = shades != paint.shade.end() && shades->second[index] >= 0;
                auto const colour = glm::min(painted ? glm::vec3(shades->second[index]) : Colour(entry) * Brightness, glm::vec3(1.f)) * 255.f + .5f;
                for (int k = 0; k < 3; ++k) pixels.push_back(std::uint8_t(colour[k]));
                pixels.push_back(entry == 0 ? 0 : painted ? PaintCode : 255);
            }
            textures.emplace(id, TrackTextureAsset(id, picture.width, picture.height, std::move(pixels)));
        }

        auto const drawn = [&](unsigned part) { return !parts[part].faces.empty(); };
        bool const racer = drawn(41), cabin = drawn(36);
        std::array<Mesh, 7> meshes; // body, four wheels, cabin, driver
        auto const add = [&](unsigned group, unsigned index, float lift = 0) { // lift: metres off the surface
            auto &mesh = meshes[group];
            auto const &part = parts[index];
            for (auto const &face : part.faces) {
                if (face.picture >= table.size() || !table[face.picture]) continue;
                auto const &picture = *table[face.picture];
                bool const window = cabin && (face.flags & 1) && (face.picture == WindowPicture || Pictures[face.picture].starts_with("top"));
                // The engine has a car's left on the positive side of x, the disc its right; turning x round reverses faces.
                constexpr std::array<unsigned, 3> order{0, 2, 1};
                std::array<glm::vec3, 3> corner;
                for (unsigned k = 0; k < 3; ++k) {
                    corner[k] = part.vertices[face.corner[order[k]]] * VertexMetres + part.position;
                    corner[k].x = -corner[k].x;
                }
                auto flat = glm::cross(corner[1] - corner[0], corner[2] - corner[0]);
                if (glm::dot(flat, flat) < 1e-12f) continue;
                flat = glm::normalize(flat);
                for (unsigned k = 0; k < 3; ++k) {
                    auto normal = flat;
                    if (!part.normals.empty()) {
                        auto authored = part.normals[face.corner[order[k]]];
                        authored.x = -authored.x;
                        if (glm::dot(authored, authored) > 0) normal = glm::normalize(authored);
                    }
                    auto const place = glm::clamp(face.place[order[k]] - glm::vec2(picture.left, picture.top) + .5f, glm::vec2(.5f),
                                                  glm::vec2(picture.width, picture.height) - .5f);
                    mesh.indices.push_back(std::uint32_t(mesh.vertices.size()));
                    mesh.vertices.push_back(corner[k] + flat * lift);
                    mesh.flat.push_back(part.normals.empty());
                    mesh.normals.push_back(normal);
                    mesh.uvs.emplace_back(place.x / float(widest), place.y / float(tallest));
                    mesh.textures.push_back(face.picture);
                    mesh.flags.push_back(window ? Glass : 0);
                }
            }
        };
        if (racer) {
            // Body halves, underside, wheel wells, spoiler, mirrors and exhausts, each at its best.
            for (unsigned const part : {41, 42, 2, 3, 8, 9, 10, 11, 32, 43, 44}) add(0, part);
            // Badges and lamps lie exactly in the bodywork: the console simply draws them later.
            for (unsigned const part : {12, 14, 16, 28, 31}) add(0, part, .006f);
            if (!cabin) add(0, 35); // a dark sheet below the windows
        } else {
            for (unsigned const part : {0, 2, 3, 32, 35}) add(0, part);
            for (unsigned const part : {18, 30, 31}) add(0, part, .006f);
        }
        // The game numbers them from the driver's right, its negative side.
        add(1, drawn(49) ? 49 : 51); add(1, 47);
        add(2, drawn(50) ? 50 : 52); add(2, 48);
        add(3, drawn(53) ? 53 : 55);
        add(4, drawn(54) ? 54 : 56);
        add(5, 36); add(5, 37);
        for (unsigned const part : {38, 39, 40}) add(6, part);
        if (meshes[0].vertices.empty()) throw std::runtime_error("PS1 High Stakes car " + name + " has no body");

        auto const bounds = [](std::vector<glm::vec3> const &points) {
            std::pair box{points.front(), points.front()};
            for (auto const &p : points) box = {glm::min(box.first, p), glm::max(box.second, p)};
            return box;
        };
        auto const [low, high] = bounds(meshes[0].vertices);
        auto const origin = (low + high) * .5f;
        metadata.nfs3ModelHalfSize = metadata.nfs4ModelHalfSize = (high - low) * .5f;
        // Wheels 1 and 3 lie at negative x in the game, so on the left here.
        constexpr std::array names{"High Main Body Part", "High Front Left Wheel Part", "High Front Right Wheel Part", "High Rear Left Wheel Part",
                                   "High Rear Right Wheel Part", "High Interior", "High Driver"};
        for (unsigned i = 0; i < meshes.size(); ++i) {
            auto &mesh = meshes[i];
            if (mesh.vertices.empty()) {
                if (i >= 5) continue;
                throw std::runtime_error("PS1 High Stakes car " + name + " has no wheels");
            }
            SmoothFlat(mesh);
            for (auto &vertex : mesh.vertices) vertex -= origin;
            glm::vec3 centre{};
            if (i >= 1 && i <= 4) {
                auto const [from, to] = bounds(mesh.vertices);
                centre = (from + to) * .5f;
                for (auto &vertex : mesh.vertices) vertex -= centre;
            }
            metadata.meshes.emplace_back(names[i], mesh.vertices, mesh.uvs, mesh.textures, mesh.flags, mesh.normals, mesh.indices, centre);
        }
        auto const lamp = [&](unsigned part, bool left) -> std::optional<glm::vec3> {
            std::vector<glm::vec3> side;
            for (auto const &vertex : parts[part].vertices) {
                auto point = vertex * VertexMetres + parts[part].position;
                point.x = -point.x;
                if (left == (point.x > 0)) side.push_back(point - origin);
            }
            if (!drawn(part) || side.empty()) return {};
            auto const [from, to] = bounds(side);
            return (from + to) * .5f;
        };
        metadata.lamps = {lamp(28, true), lamp(28, false), lamp(16, true), lamp(16, false)};
        Car car(metadata, NFSVersion::NFS_4_PS1, name, true);
        car.textures = std::move(textures);
        return car;
    }
} // namespace LibOpenNFS::NFS4::PS1
