#include "TrackLoader.h"

#include "../../Common/Logging.h"
#include "../../NFS2/TextureMapping.h"
#include "../../NFS2/TrackAnimation.h"
#include "../../Shared/FSH/FshArchive.h"
#include "../../Shared/HRZ/TrackSky.h"
#include "../../Shared/TrackMaterials.h"
#include "RoadData.h"
#include "../../Shared/Compression/Huffman.h"
#include "SerializedGroup.h"
#include <algorithm>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <limits>
#include <numbers>

namespace LibOpenNFS::NFS4::PS1 {
    namespace {
        enum Group : std::uint32_t {
            Textures = 0x02, Placements = 0x03, Neighbours = 0x04, Surfaces = 0x05, Slices = 0x06, GlobalPlacements = 0x07, Meshes = 0x08,
            Solids = 0x0b, CentreLine = 0x0f, Drawn = 0x17, Vertices = 0x18, Quads = 0x19, Strips = 0x1a, Counts = 0x1b, Block = 0x1d, BlockCentres = 0x20,
            Global = 0x21, Lights = 0x23, FarScenery = 0x24, ObjectVertices = 0x27, ObjectQuads = 0x28, MoreObjectQuads = 0x29
        };
        constexpr float VertexUnits = 64.f, Fixed = 65536.f;
        constexpr glm::vec3 Reflect{-1.f, 1.f, 1.f}; // the disc's X runs the other way

        struct Vertex { glm::vec3 position; std::uint8_t light; };
        struct Quad { std::uint16_t texture; std::array<std::uint16_t, 4> vertex; };
        struct Mesh {
            std::vector<Vertex> vertices;
            std::vector<Quad> quads;
            bool scenery{true}; // the others are cones, barriers and spike strips, kept at the world's origin for the police
        };

        std::vector<std::uint8_t> LoadFile(std::filesystem::path const &path) {
            std::ifstream file(path, std::ios::binary);
            if (!file) throw std::runtime_error("Cannot open " + path.string());
            return {std::istreambuf_iterator<char>(file), {}};
        }
        glm::vec3 FixedPoint(Bytes data, std::size_t at) {
            return glm::vec3(Read<std::int32_t>(data, at), Read<std::int32_t>(data, at + 4), Read<std::int32_t>(data, at + 8)) / Fixed;
        }
        Vertex ReadVertex(Bytes data, std::size_t at) {
            return {glm::vec3(Read<std::int16_t>(data, at), Read<std::int16_t>(data, at + 2), Read<std::int16_t>(data, at + 4)) / VertexUnits,
                    Read<std::uint8_t>(data, at + 6)};
        }
        Quad ReadQuad(Bytes data, std::size_t at) {
            return {Read<std::uint16_t>(data, at), {data[at + 2], data[at + 3], Read<std::uint8_t>(data, at + 4), Read<std::uint8_t>(data, at + 5)}};
        }
        std::vector<Vertex> ReadVertices(SerializedGroup const &group) {
            std::vector<Vertex> vertices;
            for (std::size_t at = 0; at + 8 <= group.data.size(); at += 8) vertices.push_back(ReadVertex(group.data, at));
            return vertices;
        }
        std::vector<Mesh> ReadMeshes(SerializedGroup const &group) {
            std::vector<Mesh> meshes(group.count);
            std::size_t at = 0;
            for (auto &mesh : meshes) {
                mesh.scenery = Read<std::uint16_t>(group.data, at) == 0xffff;
                unsigned const vertices = Read<std::uint8_t>(group.data, at + 2), quads = Read<std::uint8_t>(group.data, at + 3);
                at += 4;
                for (unsigned i = 0; i < vertices; ++i, at += 8) mesh.vertices.push_back(ReadVertex(group.data, at));
                for (unsigned i = 0; i < quads; ++i, at += 6) mesh.quads.push_back(ReadQuad(group.data, at));
                at = (at + 3) & ~std::size_t(3);
            }
            return meshes;
        }
        std::vector<Bytes> ReadPlacements(std::optional<SerializedGroup> const &group) {
            std::vector<Bytes> placements;
            std::size_t at = 0;
            for (std::uint32_t i = 0; group && i < group->count; ++i) {
                auto const length = Read<std::uint16_t>(group->data, at);
                if (length < 8 || length > group->data.size() - at) throw std::runtime_error("Invalid High Stakes PS1 object placement");
                placements.push_back(group->data.subspan(at, length));
                at += length;
            }
            return placements;
        }

        // Collects quads into one mesh for the renderer.
        class Builder {
          public:
            Builder(Track const &track, Bytes textureTable, Bytes lights) : m_track(track), m_textures(textureTable), m_lights(lights) {}

            void Add(std::array<glm::vec3, 4> const &corners, std::array<std::uint8_t, 4> const &lights, unsigned texture) {
                constexpr std::size_t EntryBytes = 10;
                constexpr unsigned triangles[]{0, 1, 2, 0, 2, 3};
                if ((texture + 1) * EntryBytes > m_textures.size()) return;
                auto const image = Read<std::uint16_t>(m_textures, texture * EntryBytes);
                auto const asset = m_track.trackTextureAssets.find(image);
                if (asset == m_track.trackTextureAssets.end()) return;
                auto const uvs = NFS2::TextureCoordinates(Read<std::uint16_t>(m_textures, texture * EntryBytes + 2), asset->second);
                auto const first = std::uint32_t(m_vertices.size());
                for (unsigned v = 0; v < 4; ++v) {
                    m_vertices.push_back(corners[v]);
                    m_shading.push_back(Light(lights[v]));
                }
                auto normal = glm::cross(corners[2] - corners[0], corners[3] - corners[1]);
                normal = glm::dot(normal, normal) > 0 ? glm::normalize(normal) : glm::vec3(0, 1, 0);
                for (unsigned i = 0; i < 6; ++i) {
                    m_indices.push_back(first + triangles[i]);
                    m_textureIndices.push_back(image);
                    m_normals.push_back(normal);
                    m_uvs.push_back(uvs[i]);
                }
            }
            void Add(std::vector<Vertex> const &vertices, Quad const &quad, glm::vec3 offset) {
                std::array<glm::vec3, 4> corners;
                std::array<std::uint8_t, 4> lights{};
                for (unsigned v = 0; v < 4; ++v) {
                    auto const &vertex = vertices.at(quad.vertex[v]);
                    corners[v] = (vertex.position + offset) * Reflect;
                    lights[v] = vertex.light;
                }
                Add(corners, lights, quad.texture);
            }
            bool Empty() const { return m_indices.empty(); }
            TrackGeometry Take(glm::vec3 centre = {}) {
                TrackGeometry geometry(m_vertices, m_normals, m_uvs, m_textureIndices, m_indices, m_shading, centre);
                m_vertices.clear(); m_normals.clear(); m_uvs.clear(); m_textureIndices.clear(); m_indices.clear(); m_shading.clear();
                return geometry;
            }

          private:
            glm::vec4 Light(unsigned index) const {
                constexpr float Neutral = 128.f; // the console's colour that leaves a texture as it is
                if ((index + 1) * 4 > m_lights.size()) return glm::vec4(1.f);
                return {m_lights[index * 4] / Neutral, m_lights[index * 4 + 1] / Neutral, m_lights[index * 4 + 2] / Neutral, 1.f};
            }
            Track const &m_track;
            Bytes m_textures, m_lights;
            std::vector<glm::vec3> m_vertices, m_normals;
            std::vector<glm::vec2> m_uvs;
            std::vector<glm::vec4> m_shading;
            std::vector<std::uint32_t> m_textureIndices, m_indices;
        };

        std::map<std::uint32_t, TrackTextureAsset> LoadTextures(std::string const &path) {
            Shared::FshArchive archive;
            if (!archive.Load(path)) throw std::runtime_error("Failed to load texture archive " + path + ": " + archive.LastError());
            std::map<std::uint32_t, TrackTextureAsset> textures;
            std::uint32_t id = 0;
            unsigned width = 1, height = 1;
            for (auto const &texture : archive.Textures()) {
                width = std::max<unsigned>(width, texture.Width());
                height = std::max<unsigned>(height, texture.Height());
                textures[id] = TrackTextureAsset(id, texture.Width(), texture.Height(), texture.ToRGBA());
                if (texture.Name().starts_with('#')) textures[id].blend = TrackBlend::Additive; // smoke, drifting cloud, beams of light
                ++id;
            }
            for (auto &[_, texture] : textures) {
                texture.maxU = float(texture.width) / float(width) - .005f;
                texture.maxV = float(texture.height) / float(height) - .005f;
            }
            return textures;
        }

        // ZTRxx.BIN: two words, then settings for day, night, wet day and wet night, 66 words each. NFS4.EXE draws a dome of
        // five rings, sixteen columns round, over it a strip of sixteen pictures, and clears everything else to the ground's colour.
        std::shared_ptr<Shared::TrackSky> LoadSky(Track const &track, std::filesystem::path const &settings) {
            auto const bytes = LoadFile(settings);
            constexpr std::size_t FirstWord = 2, SetWords = 66, WordBytes = 4;
            unsigned const set = (track.conditions.night ? 1 : 0) + (track.conditions.weather ? 2 : 0);
            auto const word = [&](std::size_t i) { return Read<std::int32_t>(bytes, (FirstWord + set * SetWords + i) * WordBytes); };
            auto const byte = [&](std::size_t i, std::size_t k) { return std::uint32_t(word(i + k / 4)) >> (k % 4 * 8) & 255u; };
            auto const colour = [&](std::size_t i) { return glm::vec3(byte(i, 0), byte(i, 1), byte(i, 2)); };
            enum : std::size_t {
                HasStrip = 1, Turn = 11, Bottom = 12, Height = 13, StripSunBottom = 14, StripSunTop = 15, StripFarBottom = 16, StripFarTop = 17, Panels = 18,
                CloudsOn = 22, Flags = 23, SunColours = 24, FarColours = 29, Ground = 34, SunAngle = 35, SunHeight = 36, StarCount = 39, StarLowest = 40,
                StarHighest = 41, StarDarkest = 42, StarBrightest = 43, DomeHeight = 48, Tiles = 49, RingAngles = 54
            };
            enum : unsigned { HasSun = 4, HasStars = 0x10, OwnRingAngles = 0x80, IsMoon = 0x100 };
            constexpr float FullTurn = 65536.f, Tau = 2 * std::numbers::pi_v<float>, Neutral = 128.f;
            constexpr unsigned Columns = 16, Rings = 5, FirstTile = 8;
            unsigned const flags = unsigned(word(Flags));
            auto result = std::make_shared<Shared::TrackSky>();
            auto &horizon = result->horizon;
            horizon.mirror = false;
            horizon.radius = 32000.f;
            horizon.rotationRadians = -float(word(Turn)) / FullTurn * Tau;
            horizon.baseHeight = float(word(Bottom));
            horizon.gradientMiddle = 0;
            horizon.gradientHeight = horizon.imageTop = std::max(float(word(Height)), 1.f);
            horizon.imageBottom = 0;
            horizon.earthTop = horizon.earthBottom = colour(Ground);

            // The dome, from the horizon up to straight overhead.
            std::array<float, Rings> rings{};
            for (unsigned r = 0; r < Rings; ++r)
                rings[r] = (flags & OwnRingAngles) ? float(word(RingAngles + r)) / FullTurn * Tau : float(r) / float(Rings - 1) * Tau / 4;
            bool const clouds = word(CloudsOn) == 1;
            auto const texture = [&](unsigned index) -> TrackTextureAsset const * {
                auto const found = track.trackTextureAssets.find(index);
                return found == track.trackTextureAssets.end() || found->second.data.empty() ? nullptr : &found->second;
            };
            auto &dome = result->dome;
            dome.width = 2048;
            dome.height = 512;
            dome.rgba.assign(std::size_t(dome.width) * dome.height * 4, 255);
            float const sunward = Tau / 4 - float(word(SunAngle)) / FullTurn * Tau;
            glm::vec3 lowest(0), highest(0);
            for (unsigned y = 0; y < dome.height; ++y) {
                float const up = (1.f - (float(y) + .5f) / float(dome.height)) * Tau / 4;
                unsigned ring = 0;
                while (ring + 2 < Rings && up > rings[ring + 1]) ++ring;
                float const rise = glm::clamp((up - rings[ring]) / std::max(rings[ring + 1] - rings[ring], .001f), 0.f, 1.f);
                for (unsigned x = 0; x < dome.width; ++x) {
                    float const round = (float(x) + .5f) / float(dome.width);
                    float column = (round - sunward / Tau) * float(Columns);
                    column -= std::floor(column / float(Columns)) * float(Columns);
                    float const away = std::min(column, float(Columns) - column) / (float(Columns) / 2);
                    auto const at = [&](unsigned r) { return glm::mix(colour(SunColours + r), colour(FarColours + r), away); };
                    auto shade = glm::mix(at(ring), at(ring + 1), rise);
                    if (clouds) {
                        // Tiles 4 to 7 are the same four pictures the other way round.
                        unsigned const picture = byte(Tiles, ring * 4 + unsigned(column) % 4) & 7;
                        if (auto const *tile = texture(FirstTile + picture % 4)) {
                            float u = column - std::floor(column);
                            if (picture > 3) u = 1.f - u;
                            unsigned const tx = std::min(unsigned(u * float(tile->width)), unsigned(tile->width) - 1);
                            unsigned const ty = std::min(unsigned((1.f - rise) * float(tile->height)), unsigned(tile->height) - 1);
                            auto const *texel = &tile->data[(std::size_t(ty) * tile->width + tx) * 4];
                            shade = shade * glm::vec3(texel[0], texel[1], texel[2]) / Neutral;
                        }
                    }
                    shade = glm::clamp(shade, 0.f, 255.f);
                    if (y + 1 == dome.height) lowest += shade / float(dome.width);
                    if (y == dome.height / 2) highest += shade / float(dome.width);
                    auto *pixel = &dome.rgba[(std::size_t(y) * dome.width + x) * 4];
                    for (unsigned c = 0; c < 3; ++c) pixel[c] = std::uint8_t(shade[int(c)] + .5f);
                }
            }
            horizon.skyBottom = horizon.oppositeSkyBottom = lowest;
            horizon.skyTop = highest;

            if (flags & HasStars) {
                // The console scatters them anew for every race.
                std::uint32_t seed = 12345;
                auto const random = [&] { seed = seed * 1103515245u + 12345u; return float(seed >> 16 & 0x7fff) / 32768.f; };
                for (int i = 0; i < std::clamp(word(StarCount), 0, 4000); ++i) {
                    float const up = glm::mix(float(word(StarLowest)), float(word(StarHighest)), random()) / (FullTurn / 4);
                    auto const x = unsigned(random() * float(dome.width)) % dome.width;
                    auto const y = unsigned(glm::clamp((1.f - up) * float(dome.height), 0.f, float(dome.height - 1)));
                    auto const grey = std::uint8_t(glm::clamp(glm::mix(float(word(StarDarkest)), float(word(StarBrightest)), random()), 0.f, 255.f));
                    std::fill_n(&dome.rgba[(std::size_t(y) * dome.width + x) * 4], 3, grey);
                }
            }
            Shared::FshArchive effects;
            if ((flags & HasSun) && effects.Load((settings.parent_path() / "zsfx.psh").string())) {
                bool const moon = flags & IsMoon;
                if (auto const *picture = effects.GetTexture(moon ? "MONF" : "GLAR")) {
                    auto const pixels = picture->ToRGBA();
                    float const up = std::atan2(float(word(SunHeight) + word(DomeHeight)), 1000.f);
                    float const half = glm::radians(moon ? 3.5f : 8.f); // 32 and 64 of the console's 320 pixels across
                    for (unsigned y = 0; y < dome.height; ++y) {
                        float const v = ((1.f - (float(y) + .5f) / float(dome.height)) * Tau / 4 - up) / half;
                        if (std::abs(v) >= 1.f) continue;
                        for (unsigned x = 0; x < dome.width; ++x) {
                            float const turn = std::remainder((float(x) + .5f) / float(dome.width) * Tau - sunward, Tau);
                            float const u = turn * std::cos(up) / half;
                            if (std::abs(u) >= 1.f) continue;
                            auto const px = unsigned((u + 1) / 2 * float(picture->Width())), py = unsigned((1 - v) / 2 * float(picture->Height()));
                            auto const *texel = &pixels[(std::size_t(std::min<unsigned>(py, picture->Height() - 1u)) * picture->Width() + std::min<unsigned>(px, picture->Width() - 1u)) * 4];
                            if (!texel[3]) continue;
                            auto *pixel = &dome.rgba[(std::size_t(y) * dome.width + x) * 4];
                            for (unsigned c = 0; c < 3; ++c) pixel[c] = moon ? texel[c] : std::uint8_t(std::min(255, pixel[c] + texel[c]));
                        }
                    }
                }
            }

            // Sixteen panels go round; a byte each names the picture. Shorter ones stand on the same ground.
            std::array<TrackTextureAsset const *, Columns> panels{};
            unsigned width = 0, height = 0;
            for (unsigned i = 0; i < Columns; ++i) {
                panels[i] = texture(byte(Panels, i) & 7);
                if (panels[i]) {
                    width = std::max<unsigned>(width, panels[i]->width);
                    height = std::max<unsigned>(height, panels[i]->height);
                }
            }
            horizon.hasImage = (word(HasStrip) & 0xffff) != 0 && width > 1 && height > 1 && word(Height) > 0;
            if (!horizon.hasImage) return result;
            auto &image = result->panorama;
            image.width = Columns * width;
            image.height = height;
            image.rgba.resize(std::size_t(image.width) * height * 4);
            for (unsigned x = 0; x < image.width; ++x) {
                auto const *source = panels[x / width];
                if (!source || source->width <= 1) continue;
                float const column = (float(x) + .5f) / float(width), away = std::min(column, float(Columns) - column) / (float(Columns) / 2);
                auto const bottom = glm::mix(colour(StripSunBottom), colour(StripFarBottom), away) / Neutral, top = glm::mix(colour(StripSunTop), colour(StripFarTop), away) / Neutral;
                unsigned const from = x % width * source->width / width;
                for (unsigned y = 0; y < source->height; ++y) {
                    auto const *texel = &source->data[(std::size_t(y) * source->width + from) * 4];
                    auto *pixel = &image.rgba[(std::size_t(y + height - source->height) * image.width + x) * 4];
                    auto const shade = glm::mix(top, bottom, (float(y) + .5f) / float(source->height)) * glm::vec3(texel[0], texel[1], texel[2]);
                    for (unsigned c = 0; c < 3; ++c) pixel[c] = std::uint8_t(std::min(shade[int(c)], 255.f));
                    pixel[3] = texel[3] ? 255 : 0;
                }
                // See-through pixels take the colour below them, or the skyline would get a dark rim when it is smoothed.
                for (unsigned y = height - 1; y-- > 0;)
                    if (auto *pixel = &image.rgba[(std::size_t(y) * image.width + x) * 4]; !pixel[3]) std::copy_n(pixel + std::size_t(image.width) * 4, 3, pixel);
            }
            return result;
        }

        glm::vec3 Direction(Bytes data, std::size_t at) {
            glm::vec3 const v(Read<std::int8_t>(data, at), Read<std::int8_t>(data, at + 1), Read<std::int8_t>(data, at + 2));
            return glm::dot(v, v) > 0 ? glm::normalize(v) : glm::vec3(0, 1, 0);
        }
        glm::quat Rotation(Bytes data, std::size_t at) {
            glm::vec4 const q(Read<std::int16_t>(data, at), Read<std::int16_t>(data, at + 2), Read<std::int16_t>(data, at + 4), Read<std::int16_t>(data, at + 6));
            if (glm::dot(q, q) <= 0) return {1, 0, 0, 0};
            auto const unit = glm::normalize(q);
            return {unit.w, unit.x, unit.y, unit.z};
        }
    }

    Track LoadTrack(std::string const &trackBasePath, Shared::TrackConditions conditions) {
        LogInfo("Loading High Stakes PS1 track %s", trackBasePath.c_str());
        std::filesystem::path const path(trackBasePath);
        Track track(NFSVersion::NFS_4_PS1, path.filename().string(), trackBasePath);
        track.conditions = conditions;
        // Each weather and time of day is a whole track of its own.
        std::string const suffix = conditions.night ? (conditions.weather ? "s" : "n") : conditions.weather ? "w" : "";
        std::string base = trackBasePath + suffix;
        if (!std::filesystem::exists(base + ".grp") || !std::filesystem::exists(base + "0.psh")) base = trackBasePath;
        track.texturePath = base + "0.psh";
        track.trackTextureAssets = LoadTextures(track.texturePath);

        auto const bytes = LoadFile(base + ".grp");
        auto const root = SerializedGroup::At(bytes).Children();
        auto const global = Need(root, Global).Children();
        auto const centres = Need(root, BlockCentres);
        auto const meshes = ReadMeshes(Need(global, Meshes));
        Builder builder(track, Need(global, Textures).data, Need(root, Lights).data);

        auto road = std::make_shared<RoadData>();
        auto const line = Need(global, CentreLine);
        constexpr std::size_t SliceBytes = 32;
        for (std::uint32_t i = 0; i < line.count; ++i) {
            auto const row = line.data.subspan(i * SliceBytes, SliceBytes);
            RoadSlice slice;
            slice.centre = FixedPoint(row, 0);
            slice.normal = Direction(row, 12);
            slice.forward = Direction(row, 15);
            slice.right = Direction(row, 18);
            slice.covered = row[21] == 'D';
            slice.laneMask = Read<std::uint16_t>(row, 22);
            slice.leftLimit = Read<std::uint16_t>(row, 24) / 256.f;
            slice.rightLimit = Read<std::uint16_t>(row, 26) / 256.f;
            slice.leftLanes = std::max(1u, unsigned(row[29]) >> 4);
            slice.rightLanes = std::max(1u, unsigned(row[29]) & 15u);
            constexpr float LaneWidthUnit = .46f; // fitted to the PC tracks, which are these 1.3 times smaller
            slice.leftLaneWidth = row[30] * LaneWidthUnit;
            slice.rightLaneWidth = row[31] * LaneWidthUnit;
            road->slices.push_back(std::move(slice));
        }
        try {
            auto const offsets = Shared::UnpackHuffman(LoadFile(trackBasePath + ".qbe")), bends = Shared::UnpackHuffman(LoadFile(trackBasePath + ".qcr"));
            for (std::size_t i = 0; i < road->slices.size(); ++i) {
                road->lineOffset.push_back(static_cast<std::int8_t>(offsets.at(i)) / 4.f);
                road->lineCurvature.push_back(bends.at(i) / 4096.f);
            }
        } catch (std::exception const &error) {
            road->lineOffset.clear();
            road->lineCurvature.clear();
            LogWarning("High Stakes PS1 racing line unavailable: %s", error.what());
        }

        std::uint32_t entityId = 0;
        auto placeMesh = [&](Bytes placement, glm::vec3 &position) -> Mesh const * {
            auto const index = Read<std::uint16_t>(placement, 6);
            if (index >= meshes.size()) return nullptr;
            position = FixedPoint(placement, 8);
            return &meshes[index];
        };
        // Animations: frames of a position and a rotation. Loops only; the triggered ones wait for an event.
        auto addAnimated = [&](std::vector<TrackEntity> &list, Bytes placement) {
            auto const index = Read<std::uint16_t>(placement, 6);
            unsigned const frames = Read<std::uint16_t>(placement, 8);
            if (index >= meshes.size() || !frames || meshes[index].quads.empty()) return;
            std::vector<AnimKeyframe> keyframes;
            constexpr std::size_t FirstFrame = 12, FrameBytes = 20;
            for (unsigned i = 0; i < frames; ++i) {
                auto const at = FirstFrame + i * FrameBytes;
                AnimKeyframe frame{};
                frame.pt = {Read<std::int32_t>(placement, at), Read<std::int32_t>(placement, at + 4), Read<std::int32_t>(placement, at + 8)};
                frame.od.x = Read<std::int16_t>(placement, at + 12);
                frame.od.y = Read<std::int16_t>(placement, at + 14);
                frame.od.z = Read<std::int16_t>(placement, at + 16);
                frame.od.w = Read<std::int16_t>(placement, at + 18);
                keyframes.push_back(frame);
            }
            for (auto const &quad : meshes[index].quads) builder.Add(meshes[index].vertices, quad, {});
            if (builder.Empty()) return;
            auto &entity = list.emplace_back(entityId++, EntityType::GLOBAL, builder.Take(FixedPoint(placement, FirstFrame) * Reflect), keyframes,
                                             Read<std::uint16_t>(placement, 10));
            NFS2::DecodeAnimation(entity);
        };

        unsigned firstSlice = 0;
        for (auto const &group : root) {
            if (group.type != Block) continue;
            auto const id = std::uint32_t(track.trackBlocks.size());
            auto const parts = group.Children();
            auto const drawn = Need(parts, Drawn).Children();
            auto const centre = FixedPoint(centres.data, id * 12);
            auto const slices = Need(parts, Slices);

            std::vector<std::uint32_t> neighbours;
            if (auto const near = Find(parts, Neighbours))
                for (std::uint32_t i = 0; i < near->count; ++i) neighbours.push_back(Read<std::uint16_t>(near->data, i * 2) & 0x3ffu);
            TrackBlock block(id, centre * Reflect, firstSlice, slices.count, neighbours);

            // The ground: strips of quads between two runs of vertices, which go round the other way than single quads.
            auto const vertices = ReadVertices(Need(drawn, Vertices));
            struct StripQuad { unsigned a, b; };
            std::vector<std::vector<StripQuad>> strips;
            auto const stripData = Need(drawn, Strips);
            std::size_t at = 0;
            for (std::uint32_t i = 0; i < stripData.count; ++i) {
                unsigned const a = Read<std::uint8_t>(stripData.data, at), b = Read<std::uint8_t>(stripData.data, at + 1),
                               count = Read<std::uint8_t>(stripData.data, at + 2), length = Read<std::uint8_t>(stripData.data, at + 3);
                if (length < 4 + count * 2) throw std::runtime_error("Invalid High Stakes PS1 road strip");
                auto &strip = strips.emplace_back();
                for (unsigned q = 0; q < count; ++q) {
                    strip.push_back({a + q, b + q});
                    auto const n = [](unsigned value) { return std::uint16_t(value); };
                    builder.Add(vertices, {Read<std::uint16_t>(stripData.data, at + 4 + q * 2), {n(a + q + 1), n(a + q), n(b + q), n(b + q + 1)}}, centre);
                }
                at += length;
            }
            // The list of loose quads goes on with those of the block's scenery, which have vertices and lists of their own.
            auto const counts = Need(drawn, Counts);
            auto const counted = [&](std::size_t i) { return std::size_t(Read<std::uint16_t>(counts.data, i * 2)); };
            auto addQuads = [&](std::uint32_t type, std::size_t count, std::vector<Vertex> const &from) {
                auto const quads = Find(drawn, type);
                for (std::size_t q = 0; quads && q < count && (q + 1) * 6 <= quads->data.size(); ++q) {
                    auto const quad = ReadQuad(quads->data, q * 6);
                    if (std::ranges::all_of(quad.vertex, [&](unsigned v) { return v < from.size(); })) builder.Add(from, quad, centre);
                }
            };
            addQuads(Quads, counted(6) + counted(7) + counted(11), vertices); // what follows them is left-over memory
            if (!builder.Empty()) block.track.emplace_back(id, EntityType::ROAD, builder.Take());

            // Scenery that belongs to the block, then everything placed in it that never moves, as one mesh.
            if (auto const objectVertices = Find(drawn, ObjectVertices)) {
                auto const own = ReadVertices(*objectVertices);
                addQuads(ObjectQuads, counted(8), own);
                addQuads(MoreObjectQuads, counted(9), own);
            }
            std::vector<TrackEntity> props, moving;
            std::vector<std::uint32_t> placed; // entity of each placement
            for (auto const placement : ReadPlacements(Find(parts, Placements))) {
                enum : std::uint8_t { Still = 1, Turned = 2, Moving = 3, Prop = 5, Board = 9 };
                auto &entity = placed.emplace_back(~0u);
                glm::vec3 position;
                auto const type = placement[2];
                if (type == Moving) {
                    addAnimated(moving, placement);
                    continue;
                }
                if (type != Still && type != Turned && type != Prop && type != Board) continue;
                auto const *mesh = placeMesh(placement, position);
                if (!mesh || mesh->quads.empty()) continue;
                if (type == Still) {
                    for (auto const &quad : mesh->quads) builder.Add(mesh->vertices, quad, position);
                } else if (type == Board) {
                    // Trees and the like: the console turns them to the camera. Two crossed ones look the same from every side.
                    float const tall = Read<std::uint16_t>(placement, 22) / 256.f, wide = Read<std::uint16_t>(placement, 24) / 256.f;
                    std::uint8_t const light = placement[26];
                    bool const upright = mesh->quads.size() == 1;
                    for (int turn = 0; turn < (upright ? 2 : 1); ++turn)
                        for (auto const &quad : mesh->quads) {
                            std::array<glm::vec3, 4> corners;
                            for (unsigned v = 0; v < 4; ++v) {
                                auto p = mesh->vertices.at(quad.vertex[v]).position * glm::vec3(wide, tall, wide);
                                if (turn) p = {p.z, p.y, p.x};
                                corners[v] = (p + position) * Reflect;
                            }
                            builder.Add(corners, {light, light, light, light}, quad.texture);
                        }
                } else {
                    auto const turn = Rotation(placement, 20);
                    glm::vec3 const scale = glm::vec3(Read<std::uint16_t>(placement, 28), Read<std::uint16_t>(placement, 30), Read<std::uint16_t>(placement, 32)) / 256.f;
                    Builder own(track, Need(global, Textures).data, Need(root, Lights).data);
                    auto &target = type == Prop ? own : builder;
                    glm::vec3 const origin = type == Prop ? glm::vec3(0) : position;
                    std::uint8_t const light = placement[34];
                    for (auto const &quad : mesh->quads) {
                        std::array<glm::vec3, 4> corners;
                        for (unsigned v = 0; v < 4; ++v)
                            corners[v] = (turn * (mesh->vertices.at(quad.vertex[v]).position * scale) + origin) * Reflect;
                        target.Add(corners, {light, light, light, light}, quad.texture);
                    }
                    if (type == Prop && !own.Empty()) {
                        entity = (id + 1) << 16 | std::uint32_t(props.size());
                        auto &prop = props.emplace_back(entity, EntityType::XOBJ, own.Take(position * Reflect));
                        prop.collidable = prop.dynamic = true;
                    }
                }
            }
            if (!builder.Empty()) block.objects.emplace_back(id, EntityType::OBJ_POLY, builder.Take());
            for (auto &prop : props) {
                Shared::CentreProp(prop);
                block.objects.push_back(std::move(prop));
            }
            for (auto &object : moving) track.globalObjects.push_back(std::move(object));

            // What cars drive on: part of each row's quads, with a surface each.
            auto const surfaces = Need(parts, Surfaces);
            for (std::uint32_t s = 0; s < slices.count && firstSlice + s < road->slices.size(); ++s) {
                auto const row = slices.data.subspan(s * 5, 5);
                std::vector<StripQuad> across;
                for (std::size_t k = row[0]; k < strips.size() && across.size() < row[1]; ++k) across.insert(across.end(), strips[k].begin(), strips[k].end());
                for (unsigned q = 0; q < row[3]; ++q) {
                    std::size_t const index = row[4] + q;
                    if (index >= across.size()) break;
                    auto const [a, b] = across[index];
                    road->slices[firstSlice + s].quads.push_back({{vertices.at(a).position + centre, vertices.at(a + 1).position + centre,
                                                                  vertices.at(b + 1).position + centre, vertices.at(b).position + centre},
                                                                 Read<std::uint8_t>(surfaces.data, row[2] + q)});
                }
            }
            road->firstSlice.push_back(firstSlice);
            auto &solids = road->objects.emplace_back();
            if (auto const group = Find(parts, Solids))
                for (std::uint32_t i = 0; i < group->count; ++i) {
                    auto const object = group->data.subspan(i * 20, 20);
                    constexpr std::uint8_t NoPlacement = 0x7f;
                    SolidObject solid{FixedPoint(object, 0), Read<std::uint16_t>(object, 16) / 256.f, std::uint8_t(object[19] & 3), ~0u};
                    if (object[18] != NoPlacement && object[18] < placed.size()) solid.entity = placed[object[18]];
                    solids.push_back(solid);
                }
            firstSlice += slices.count;
            track.trackBlocks.push_back(std::move(block));
        }

        // Cliffs, hills and the like beside the road, seen from many blocks and belonging to none.
        for (auto const placement : ReadPlacements(Find(global, FarScenery))) {
            if (placement[2] == 3) addAnimated(track.globalObjects, placement);
            glm::vec3 position;
            auto const *mesh = placement[2] == 1 ? placeMesh(placement, position) : nullptr;
            if (!mesh) continue;
            for (auto const &quad : mesh->quads) builder.Add(mesh->vertices, quad, position);
            if (!builder.Empty()) track.globalObjects.emplace_back(entityId++, EntityType::GLOBAL, builder.Take());
        }
        for (auto const placement : ReadPlacements(Find(global, GlobalPlacements))) {
            glm::vec3 position;
            if (placement[2] == 3 || placement[2] == 7) addAnimated(track.globalObjects, placement);
            else if (placement[2] == 1)
                if (auto const *mesh = placeMesh(placement, position); mesh && mesh->scenery && !mesh->quads.empty()) {
                    for (auto const &quad : mesh->quads) builder.Add(mesh->vertices, quad, position);
                    if (!builder.Empty()) track.globalObjects.emplace_back(entityId++, EntityType::GLOBAL, builder.Take());
                }
        }

        for (auto &block : track.trackBlocks) Shared::SplitTrackMaterials(block.objects, track.trackTextureAssets);
        Shared::SplitTrackMaterials(track.globalObjects, track.trackTextureAssets);
        track.nBlocks = std::uint32_t(track.trackBlocks.size());
        for (auto const &slice : road->slices) {
            auto position = slice.centre * Reflect;
            position.y += .2f;
            auto const right = slice.right * Reflect;
            auto const leftWall = right * slice.leftLimit, rightWall = right * slice.rightLimit;
            // As on the PC the centre line is where cars start and come back: the middle between the walls can be a verge.
            track.virtualRoad.emplace_back(position, glm::vec3(0), slice.normal * Reflect, slice.forward * Reflect, right, leftWall, rightWall, 0);
        }
        track.ps1HighStakesRoad = std::move(road);
        try {
            track.sky = LoadSky(track, trackBasePath + ".bin");
        } catch (std::exception const &error) {
            LogWarning("High Stakes PS1 sky unavailable: %s", error.what());
        }
        return track;
    }
}
