#pragma once
#include <Entities/Track.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <glm/glm.hpp>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <tuple>
#include <unordered_map>
#include <vector>

// NFS III's PS1 disc has a second Empire City (zzztr02b) that was never finished: rows 350 to 1150 leave the released
// route through a park. One wall there still has the default material, a hill has two holes, the ground ends in nothing,
// and the road limits run up to 62 m out, into the hill. This finishes it as the track loads; the files stay as they are.
namespace OpenNFS::AlternateEmpire {
    inline constexpr char const *Name = "zzztr02b";
    inline constexpr unsigned First = 350, Last = 1161; // the rows that are not in the released track
    inline constexpr unsigned Grass = 123, Stone = 138, Statue = 195;
    inline constexpr float Lake = 10.f, LakeSouth = 340.f; // metres: under every road of the park, and north of the docks

    struct Triangle { glm::vec3 a, b, c; };

    // Heights of the drawn ground, looked up by position.
    class Ground {
      public:
        explicit Ground(std::vector<Triangle> triangles) : m_triangles(std::move(triangles)) {
            for (unsigned i = 0; i < m_triangles.size(); ++i) {
                auto const &t = m_triangles[i];
                for (int x = Cell(std::min({t.a.x, t.b.x, t.c.x})); x <= Cell(std::max({t.a.x, t.b.x, t.c.x})); ++x)
                    for (int z = Cell(std::min({t.a.z, t.b.z, t.c.z})); z <= Cell(std::max({t.a.z, t.b.z, t.c.z})); ++z) m_cells[{x, z}].push_back(i);
            }
        }
        template<class Visit> void Heights(float x, float z, Visit visit) const {
            auto const cell = m_cells.find({Cell(x), Cell(z)});
            if (cell == m_cells.end()) return;
            for (unsigned const i : cell->second) {
                auto const &[a, b, c] = m_triangles[i];
                float const d = (b.z - c.z) * (a.x - c.x) + (c.x - b.x) * (a.z - c.z);
                if (std::abs(d) < 1e-6f) continue;
                float const u = ((b.z - c.z) * (x - c.x) + (c.x - b.x) * (z - c.z)) / d, v = ((c.z - a.z) * (x - c.x) + (a.x - c.x) * (z - c.z)) / d;
                if (u < -1e-3f || v < -1e-3f || 1.f - u - v < -1e-3f) continue;
                visit(u * a.y + v * b.y + (1.f - u - v) * c.y);
            }
        }

      private:
        static int Cell(float v) { return int(std::floor(v / 8.f)); }
        std::vector<Triangle> m_triangles;
        std::map<std::pair<int, int>, std::vector<unsigned>> m_cells;
    };

    // Splits a simple outline, seen from above, into triangles (indices into it).
    inline std::vector<std::array<unsigned, 3>> Triangulate(std::vector<glm::vec3> const &outline) {
        auto cross = [](glm::vec3 a, glm::vec3 b, glm::vec3 c) { return (b.x - a.x) * (c.z - a.z) - (b.z - a.z) * (c.x - a.x); };
        std::vector<unsigned> left(outline.size());
        float area = 0;
        for (unsigned i = 0; i < left.size(); ++i) {
            left[i] = i;
            auto const &a = outline[i], &b = outline[(i + 1) % outline.size()];
            area += a.x * b.z - b.x * a.z;
        }
        if (area < 0) std::reverse(left.begin(), left.end());
        std::vector<std::array<unsigned, 3>> result;
        while (left.size() > 2) {
            bool cut = false;
            for (std::size_t i = 0; i < left.size() && !cut; ++i) {
                unsigned const a = left[(i + left.size() - 1) % left.size()], b = left[i], c = left[(i + 1) % left.size()];
                float const turn = cross(outline[a], outline[b], outline[c]);
                if (turn < -1e-3f) continue;
                bool ear = true;
                for (unsigned const p : left)
                    if (p != a && p != b && p != c && cross(outline[a], outline[b], outline[p]) > 1e-3f && cross(outline[b], outline[c], outline[p]) > 1e-3f &&
                        cross(outline[c], outline[a], outline[p]) > 1e-3f) ear = false;
                if (!ear) continue;
                if (turn > 1e-3f) result.push_back({a, b, c});
                left.erase(left.begin() + long(i));
                cut = true;
            }
            if (!cut) break; // crosses itself
        }
        return result;
    }

    // Loose triangles with a texture on each, gathered into one track object.
    struct Mesh {
        std::vector<glm::vec3> vertices, normals;
        std::vector<glm::vec2> uvs;
        std::vector<std::uint32_t> textures, indices;

        void Add(std::array<glm::vec3, 3> const &at, std::array<glm::vec2, 3> const &uv, unsigned texture) {
            glm::vec3 normal = glm::cross(at[1] - at[0], at[2] - at[0]);
            normal = glm::length(normal) > 1e-6f ? glm::normalize(normal) : glm::vec3(0, 1, 0);
            if (normal.y < 0) normal = -normal;
            for (int i = 0; i < 3; ++i) {
                indices.push_back(std::uint32_t(vertices.size()));
                vertices.push_back(at[std::size_t(i)]);
                normals.push_back(normal);
                uvs.push_back(uv[std::size_t(i)]);
                textures.push_back(texture);
            }
        }
        // a, b, c, d in order round the edge, showing the texture once.
        void Quad(glm::vec3 a, glm::vec3 b, glm::vec3 c, glm::vec3 d, LibOpenNFS::TrackTextureAsset const &texture, glm::vec2 share = {1, 1}) {
            glm::vec2 const most = glm::vec2{texture.maxU, texture.maxV} * share; // share: only that much of the texture, on short pieces
            Add({a, b, c}, {glm::vec2(0, 0) * most, glm::vec2(1, 0) * most, glm::vec2(1, 1) * most}, texture.id);
            Add({a, c, d}, {glm::vec2(0, 0) * most, glm::vec2(1, 1) * most, glm::vec2(0, 1) * most}, texture.id);
        }
        [[nodiscard]] LibOpenNFS::TrackEntity Entity(std::uint32_t id, LibOpenNFS::EntityType type) const {
            return {id, type, LibOpenNFS::TrackGeometry(vertices, normals, uvs, textures, indices, std::vector<glm::vec4>(vertices.size(), glm::vec4(1.f)), glm::vec3(0)), 0u};
        }
    };

    inline float Steepness(glm::vec3 a, glm::vec3 b, glm::vec3 c) {
        auto const n = glm::cross(b - a, c - a);
        float const l = glm::length(n);
        return l > 1e-6f ? std::abs(n.y) / l : 0.f; // 1 flat, 0 upright
    }

    // Grass on the slopes and stone on the upright part, like every other bank in the park.
    inline unsigned PaintDefaultMaterial(LibOpenNFS::Track &track) {
        unsigned painted = 0;
        auto paint = [&](LibOpenNFS::TrackEntity &entity, bool object) {
            auto &g = entity.geometry;
            for (std::size_t i = 0; i + 2 < g.m_vertices.size() && i + 2 < g.m_textureIndices.size() && i + 2 < g.m_uvs.size(); i += 3) {
                if (g.m_textureIndices[i] != 0) continue;
                auto const &was = track.trackTextureAssets.at(0);
                auto const &now = track.trackTextureAssets.at(object ? Statue : Steepness(g.m_vertices[i], g.m_vertices[i + 1], g.m_vertices[i + 2]) > .2f ? Grass : Stone);
                for (std::size_t k = i; k < i + 3; ++k) {
                    g.m_textureIndices[k] = now.id;
                    g.m_uvs[k] *= glm::vec2(now.maxU / was.maxU, now.maxV / was.maxV);
                }
                ++painted;
            }
        };
        for (auto &block : track.trackBlocks) {
            for (auto &entity : block.track) paint(entity, false);
            for (auto &entity : block.objects) paint(entity, true);
        }
        return painted;
    }

    // Dark water with a few ripples, small enough to repeat.
    inline LibOpenNFS::TrackTextureAsset Water(std::uint32_t id, LibOpenNFS::TrackTextureAsset const &like) {
        constexpr unsigned Size = 64;
        std::vector<std::uint8_t> pixels;
        pixels.reserve(Size * Size * 4);
        constexpr float Turn = 6.2831853f / Size;
        for (unsigned y = 0; y < Size; ++y)
            for (unsigned x = 0; x < Size; ++x) {
                float const wave = std::sin(Turn * (float(y) * 5 + 3 * std::sin(Turn * float(x) * 2))) + .7f * std::sin(Turn * (float(y) * 9 - float(x) * 2) + 1.3f * std::sin(Turn * float(x) * 3));
                float const light = std::pow(std::clamp(wave * .3f + .5f, 0.f, 1.f), 4.f);
                pixels.insert(pixels.end(), {std::uint8_t(3 + 7 * light), std::uint8_t(12 + 24 * light), std::uint8_t(10 + 18 * light), 255});
            }
        LibOpenNFS::TrackTextureAsset water(id, Size, Size, std::move(pixels));
        water.maxU = Size * (like.maxU + .005f) / float(like.width) - .005f;
        water.maxV = Size * (like.maxV + .005f) / float(like.height) - .005f;
        return water;
    }

    struct Repairs { unsigned painted{}, holes{}, cliffs{}, narrowed{}; };

    inline Repairs Finish(LibOpenNFS::Track &track) {
        Repairs done;
        auto &road = track.virtualRoad;
        auto &textures = track.trackTextureAssets;
        for (unsigned const needed : {0u, Grass, Stone, Statue})
            if (!textures.contains(needed) || textures.at(needed).maxU <= 0.f) return done;
        if (road.size() != 1511 || track.trackBlocks.empty()) return done; // some other version of it

        done.painted = PaintDefaultMaterial(track);

        // Edges with a triangle on one side only are where the ground stops.
        using Key = std::tuple<int, int, int>;
        auto key = [](glm::vec3 v) { return Key{int(std::lround(v.x * 20)), int(std::lround(v.y * 20)), int(std::lround(v.z * 20))}; };
        struct Edge { glm::vec3 a, b; unsigned uses{}; bool flat{}; };
        std::map<std::pair<Key, Key>, Edge> edges;
        std::vector<Triangle> ground;
        for (auto const &block : track.trackBlocks)
            for (auto const &entity : block.track) {
                auto const &v = entity.geometry.m_vertices;
                for (std::size_t i = 0; i + 2 < v.size(); i += 3) {
                    if (glm::length(glm::cross(v[i + 1] - v[i], v[i + 2] - v[i])) < 1e-5f) continue;
                    bool const flat = Steepness(v[i], v[i + 1], v[i + 2]) > .6f;
                    if (flat) ground.push_back({v[i], v[i + 1], v[i + 2]});
                    for (int k = 0; k < 3; ++k) {
                        auto const a = v[i + std::size_t(k)], b = v[i + std::size_t((k + 1) % 3)];
                        auto const ka = key(a), kb = key(b);
                        if (ka == kb) continue;
                        auto &edge = edges[std::minmax(ka, kb)];
                        edge.a = a; edge.b = b; edge.flat = flat;
                        ++edge.uses;
                    }
                }
            }
        std::map<Key, std::vector<Key>> open;
        std::map<Key, glm::vec3> places;
        for (auto const &[ends, edge] : edges) {
            if (edge.uses != 1) continue;
            open[ends.first].push_back(ends.second);
            open[ends.second].push_back(ends.first);
            places[key(edge.a)] = edge.a;
            places[key(edge.b)] = edge.b;
        }
        auto nearestRow = [&](glm::vec3 at) {
            unsigned best = 0;
            float least = 1e9f;
            for (unsigned i = 0; i < road.size(); ++i)
                if (float const d = glm::distance(glm::vec3(road[i].position), at); d < least) { least = d; best = i; }
            return std::pair{best, least};
        };

        // A closed ring of such edges is a hole: fill it with grass.
        Mesh patches, cliffs, lake;
        std::set<Key> seen, patched;
        for (auto const &[start, ignored] : open) {
            if (seen.contains(start)) continue;
            std::vector<Key> piece, todo{start};
            seen.insert(start);
            while (!todo.empty()) {
                auto const at = todo.back();
                todo.pop_back();
                piece.push_back(at);
                for (auto const &next : open[at]) if (seen.insert(next).second) todo.push_back(next);
            }
            if (piece.size() < 4 || piece.size() > 80) continue;
            // Walk round it; where another ring touches, keep to the longest way round.
            std::vector<glm::vec3> ring;
            Key at = *std::ranges::find_if(piece, [&](Key const &k) { return open[k].size() == 2; }), from = open[at].front();
            std::set<Key> walked;
            while (walked.insert(at).second) {
                ring.push_back(places[at]);
                Key next = from;
                for (auto const &candidate : open[at]) if (candidate != from && !walked.contains(candidate)) next = candidate;
                from = at;
                at = next;
            }
            auto const [row, away] = nearestRow(ring.front());
            float low = 1e9f, high = -1e9f;
            glm::vec3 least(1e9f), most(-1e9f);
            for (auto const &p : ring) { low = std::min(low, p.y); high = std::max(high, p.y); least = glm::min(least, p); most = glm::max(most, p); }
            if (row < First || row > Last || high - low > 12.f || std::min(most.x - least.x, most.z - least.z) < 4.f) continue;
            auto const triangles = Triangulate(ring);
            if (triangles.empty()) continue;
            auto const &grass = textures.at(Grass);
            for (auto const &t : triangles) {
                // Cut into pieces of about eight metres, the size of the grass around it.
                auto split = [&](auto &&self, glm::vec3 a, glm::vec3 b, glm::vec3 c, int depth) -> void {
                    float const ab = glm::distance(a, b), bc = glm::distance(b, c), ca = glm::distance(c, a);
                    float const longest = std::max({ab, bc, ca});
                    if (longest > 11.f && depth < 12) {
                        if (longest == ab) { auto const m = (a + b) * .5f; self(self, a, m, c, depth + 1); self(self, m, b, c, depth + 1); }
                        else if (longest == bc) { auto const m = (b + c) * .5f; self(self, a, b, m, depth + 1); self(self, a, m, c, depth + 1); }
                        else { auto const m = (c + a) * .5f; self(self, a, b, m, depth + 1); self(self, m, b, c, depth + 1); }
                        return;
                    }
                    glm::vec2 const size{grass.maxU, grass.maxV};
                    patches.Add({a, b, c}, {glm::vec2(0, 0) * size, glm::vec2(1, 0) * size, glm::vec2(1, 1) * size}, grass.id);
                };
                split(split, ring[t[0]], ring[t[1]], ring[t[2]], 0);
            }
            patched.insert(piece.begin(), piece.end());
            ++done.holes;
        }

        // Everywhere else the ground gets a side, down to a lake or to whatever ground lies below.
        Ground const surface(ground);
        auto const &stone = textures.at(Stone);
        for (auto const &[ends, edge] : edges) {
            if (edge.uses != 1 || !edge.flat || patched.contains(ends.first)) continue;
            auto const middle = (edge.a + edge.b) * .5f;
            auto const [row, away] = nearestRow(middle);
            if (row < 495 || row > Last + 4 || away > 90.f || middle.z > LakeSouth) continue;
            float bottom = Lake - 1.f;
            surface.Heights(middle.x, middle.z, [&](float h) { if (h < middle.y - 1.5f) bottom = std::max(bottom, h - .2f); });
            // Not where the tunnel's grass roof ends above the road: that hung a wall across both lanes.
            auto const &below = road[row];
            float const across = glm::dot(middle - below.position, glm::normalize(below.right));
            if (middle.y > below.position.y + 1.5f && across > -glm::length(below.leftWall) - 1.f && across < glm::length(below.rightWall) + 1.f) continue;
            float const tall = middle.y - bottom;
            if (tall < .3f) continue;
            int const layers = std::clamp(int(std::ceil(tall / 6.f)), 1, 12);
            for (int i = 0; i < layers; ++i) {
                float const from = float(i) / float(layers), to = float(i + 1) / float(layers);
                auto drop = [&](glm::vec3 p, float t) { return glm::vec3(p.x, p.y + (bottom - p.y) * t, p.z); };
                cliffs.Quad(drop(edge.a, from), drop(edge.b, from), drop(edge.b, to), drop(edge.a, to), stone,
                            {std::min(1.f, glm::distance(edge.a, edge.b) / 10.f), std::min(1.f, tall / float(layers) / 5.f)});
            }
            ++done.cliffs;
        }
        std::uint32_t const waterId = textures.rbegin()->first + 1;
        textures.emplace(waterId, Water(waterId, textures.at(Grass)));
        constexpr float Tile = 36.f;
        for (float x = -2500.f; x < 500.f; x += Tile)
            for (float z = LakeSouth - Tile * 40; z < LakeSouth - 1.f; z += Tile)
                lake.Quad({x, Lake, z}, {x + Tile, Lake, z}, {x + Tile, Lake, z + Tile}, {x, Lake, z + Tile}, textures.at(waterId));

        std::uint32_t id = 0xE0000;
        for (auto const *mesh : {&patches, &cliffs, &lake})
            if (!mesh->vertices.empty()) track.globalObjects.push_back(mesh->Entity(id++, LibOpenNFS::EntityType::GLOBAL));

        // Road limits: out to where the drawn ground leaves the road's own plane, by a hill or by ending. Resets go to
        // the middle between them, which used to be inside the hill.
        for (unsigned i = First; i <= Last; ++i) {
            auto &row = road[i];
            float const length = glm::length(row.right);
            if (length < 1e-4f) continue;
            glm::vec3 const right = row.right / length, centre = row.position - glm::vec3(0, .2f, 0);
            auto reach = [&](float side, float most) {
                float good = 0.f;
                for (float s = .5f; s <= most; s += .5f) {
                    auto const p = centre + right * (side * s);
                    bool level = false;
                    surface.Heights(p.x, p.z, [&](float h) { level |= std::abs(h - p.y) < .6f; });
                    if (level) good = s;
                    else if (s - good > 1.f) break;
                }
                return good;
            };
            float const left = glm::length(row.leftWall), rightWall = glm::length(row.rightWall);
            float const newLeft = std::min(left, std::max(4.f, reach(-1.f, left))), newRight = std::min(rightWall, std::max(4.f, reach(1.f, rightWall)));
            if (left - newLeft < .75f && rightWall - newRight < .75f) continue;
            row.leftWall *= newLeft / left;
            row.rightWall *= newRight / rightWall;
            row.respawn = (row.rightWall - row.leftWall) * .5f;
            ++done.narrowed;
        }
        return done;
    }

    // The upright things standing on the road (pillars, gate and overpass legs, the arch, lamps, trunks) as round posts for
    // the physics: the unfinished track has none. Each object is cut at bumper height and its faces lined with posts just
    // inside them.
    struct Post { glm::vec3 at; float radius; };
    using Outline = std::vector<std::pair<glm::vec2, glm::vec2>>;

    inline bool Inside(Outline const &outline, glm::vec2 p) {
        bool in = false;
        for (auto const &[a, b] : outline)
            if ((a.y > p.y) != (b.y > p.y) && p.x < a.x + (b.x - a.x) * (p.y - a.y) / (b.y - a.y)) in = !in;
        return in;
    }

    // Faces of a solid outline get posts of 1.3 m set back by their radius; a flat cut-out gets a thin row.
    inline std::vector<Post> LineWithPosts(Outline const &outline, float height) {
        constexpr float Radius = 1.3f, Thin = .35f;
        std::vector<Post> posts;
        auto add = [&](glm::vec2 p, float radius) {
            for (auto const &post : posts) if (glm::distance(glm::vec2(post.at.x, post.at.z), p) < radius * .6f) return;
            posts.push_back({{p.x, height, p.y}, radius});
        };
        for (auto const &[a, b] : outline) {
            float const length = glm::distance(a, b);
            if (length < .05f) continue;
            glm::vec2 const along = (b - a) / length, out{-along.y, along.x}, middle = (a + b) * .5f;
            bool const one = Inside(outline, middle + out * .1f), other = Inside(outline, middle - out * .1f);
            float const radius = one != other ? std::min(Radius, std::max(Thin, length * .5f)) : Thin;
            glm::vec2 const inward = one == other ? glm::vec2(0) : one ? out : -out;
            float const from = std::min(radius, length * .5f), to = length - from;
            int const steps = std::max(1, int(std::ceil((to - from) / radius)));
            for (int i = 0; i <= steps; ++i) add(a + along * (from + (to - from) * float(i) / float(steps)) + inward * radius, radius);
        }
        return posts;
    }

    // Per road row; rows that share a list point to the same one.
    inline std::vector<std::shared_ptr<std::vector<Post> const>> Posts(LibOpenNFS::Track const &track) {
        auto const &road = track.virtualRoad;
        std::vector<std::shared_ptr<std::vector<Post> const>> perRow(road.size());
        if (road.size() != 1511) return perRow;
        std::vector<Post> all;
        for (auto const &block : track.trackBlocks)
            for (auto const &entity : block.objects) {
                auto const &g = entity.geometry;
                Outline outline;
                float height = 0;
                for (std::size_t i = 0; i + 2 < g.m_vertices.size() && i < g.m_textureIndices.size(); i += 3) {
                    constexpr std::array<unsigned, 5> Solid{Grass, 127, 140, 188, 204}; // not leaves and signs
                    if (std::ranges::find(Solid, g.m_textureIndices[i]) == Solid.end()) continue;
                    std::array<glm::vec3, 3> const v{g.m_vertices[i] + g.position, g.m_vertices[i + 1] + g.position, g.m_vertices[i + 2] + g.position};
                    if (Steepness(v[0], v[1], v[2]) > .6f) continue;
                    glm::vec3 const middle = (v[0] + v[1] + v[2]) / 3.f;
                    float least = 60.f, floor = 0;
                    for (unsigned r = First - 12; r <= Last + 12; ++r)
                        if (float const d = glm::distance(glm::vec2(road[r].position.x, road[r].position.z), glm::vec2(middle.x, middle.z)); d < least) { least = d; floor = road[r].position.y; }
                    if (least >= 60.f) continue;
                    height = floor + .8f;
                    std::vector<glm::vec2> cut;
                    for (int k = 0; k < 3; ++k) {
                        auto const a = v[std::size_t(k)], b = v[std::size_t((k + 1) % 3)];
                        if ((a.y > height) == (b.y > height)) continue;
                        auto const p = a + (b - a) * ((height - a.y) / (b.y - a.y));
                        cut.emplace_back(p.x, p.z);
                    }
                    if (cut.size() == 2) outline.emplace_back(cut[0], cut[1]);
                }
                for (auto const &post : LineWithPosts(outline, height)) all.push_back(post);
            }
        // The overpass walls run into the bank at this end, which leaves a pocket behind them that a car fits in.
        // One broad post each: a car flying off the crest worked its way between small ones.
        for (float const across : {-10.7f, 10.7f}) {
            auto const &row = road[569];
            all.push_back({row.position + glm::normalize(row.right) * across + glm::normalize(row.forward) * 1.f, 2.8f});
        }
        constexpr unsigned Group = 8;
        for (unsigned from = First - 12 - (First - 12) % Group; from <= Last + 12; from += Group) {
            auto list = std::make_shared<std::vector<Post>>();
            for (auto const &post : all)
                for (unsigned r = from; r < std::min<unsigned>(from + Group, unsigned(road.size())); ++r) {
                    auto const &row = road[r];
                    glm::vec3 const d = post.at - row.position; // 13: the physics widens the road to the drawn ground
                    float const across = glm::dot(d, glm::normalize(row.right)), along = std::abs(glm::dot(d, glm::normalize(row.forward)));
                    if (along > 15.f || std::abs(d.y) > 4.f || across < -std::max(13.f, glm::length(row.leftWall)) - 1.5f || across > std::max(13.f, glm::length(row.rightWall)) + 1.5f) continue;
                    list->push_back(post);
                    break;
                }
            if (list->empty()) continue;
            for (unsigned r = from; r < std::min<unsigned>(from + Group, unsigned(road.size())); ++r) perRow[r] = list;
        }
        return perRow;
    }
}
