#include "DiscImport.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <fstream>
#include <functional>
#include <map>
#include <optional>

namespace OpenNFS::DiscImport {
    namespace fs = std::filesystem;

    namespace {
        constexpr std::uint32_t kLogicalSector = 2048;
        constexpr std::uint32_t kRawSector = 2352;

        std::string Lower(std::string s) {
            std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            return s;
        }
        std::string Upper(std::string s) {
            std::ranges::transform(s, s.begin(), [](unsigned char c) { return static_cast<char>(std::toupper(c)); });
            return s;
        }

        std::uint32_t Le32(std::uint8_t const *p) {
            return p[0] | (p[1] << 8) | (p[2] << 16) | (std::uint32_t(p[3]) << 24);
        }

        // .cue -> the data file of its first track (the data track on game discs)
        std::optional<fs::path> ResolveCue(fs::path const &cue) {
            std::ifstream in(cue);
            std::string line;
            while (std::getline(in, line)) {
                auto const pos = Upper(line).find("FILE");
                if (pos == std::string::npos) continue;
                auto const q1 = line.find('"', pos), q2 = line.find('"', q1 + 1);
                if (q1 == std::string::npos || q2 == std::string::npos) continue;
                return cue.parent_path() / line.substr(q1 + 1, q2 - q1 - 1);
            }
            return std::nullopt;
        }

        struct Entry {
            std::string name;  // uppercase, version suffix stripped
            bool directory{};
            std::uint32_t lba{}, size{};
        };

        class Image {
          public:
            bool Open(fs::path const &path, std::string &error) {
                m_file.open(path, std::ios::binary);
                if (!m_file) { error = "can't open file"; return false; }
                m_file.seekg(0, std::ios::end);
                std::uint64_t const size = m_file.tellg();

                static constexpr std::array<std::uint8_t, 12> sync{0, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0};
                std::array<std::uint8_t, 16> head{};
                m_file.seekg(0);
                m_file.read(reinterpret_cast<char *>(head.data()), head.size());
                if (size % kRawSector == 0 && std::equal(sync.begin(), sync.end(), head.begin())) {
                    m_raw = true;
                    // Mode 1: user data at 16. Mode 2 (PlayStation, XA form 1): after the 8-byte subheader.
                    m_dataOffset = head[15] == 2 ? 24 : 16;
                } else if (size % kLogicalSector != 0) {
                    error = "not a 2048- or 2352-byte sector image";
                    return false;
                }
                std::vector<std::uint8_t> pvd(kLogicalSector);
                if (!ReadSector(16, pvd.data()) || pvd[0] != 1 || std::string(reinterpret_cast<char *>(&pvd[1]), 5) != "CD001") {
                    error = "no ISO 9660 filesystem found (audio CD, or a non-data track?)";
                    return false;
                }
                m_systemId = std::string(reinterpret_cast<char *>(&pvd[8]), 32);
                m_root = ParseRecord(&pvd[156], true);
                return true;
            }

            bool ReadSector(std::uint32_t lba, std::uint8_t *out) {
                std::uint64_t const pos = m_raw ? std::uint64_t(lba) * kRawSector + m_dataOffset : std::uint64_t(lba) * kLogicalSector;
                m_file.clear();
                m_file.seekg(static_cast<std::streamoff>(pos));
                m_file.read(reinterpret_cast<char *>(out), kLogicalSector);
                return m_file.gcount() == kLogicalSector;
            }

            std::vector<Entry> List(Entry const &dir) {
                std::vector<Entry> entries;
                std::vector<std::uint8_t> sector(kLogicalSector);
                std::uint32_t const sectors = (dir.size + kLogicalSector - 1) / kLogicalSector;
                for (std::uint32_t s = 0; s < sectors; ++s) {
                    if (!ReadSector(dir.lba + s, sector.data())) break;
                    for (std::uint32_t off = 0; off < kLogicalSector;) {
                        std::uint8_t const len = sector[off];
                        if (len == 0) break;  // rest of this sector is padding
                        if (off + len > kLogicalSector) break;
                        Entry e = ParseRecord(&sector[off]);
                        if (!e.name.empty()) entries.push_back(e);
                        off += len;
                    }
                }
                return entries;
            }

            bool Extract(Entry const &file, fs::path const &to) {
                std::ofstream out(to, std::ios::binary);
                if (!out) return false;
                std::vector<std::uint8_t> sector(kLogicalSector);
                std::uint32_t remaining = file.size;
                for (std::uint32_t lba = file.lba; remaining > 0; ++lba) {
                    if (!ReadSector(lba, sector.data())) return false;
                    std::uint32_t const n = std::min(remaining, kLogicalSector);
                    out.write(reinterpret_cast<char *>(sector.data()), n);
                    remaining -= n;
                }
                return static_cast<bool>(out);
            }

            Entry const &Root() const { return m_root; }
            std::string const &SystemId() const { return m_systemId; }

          private:
            static Entry ParseRecord(std::uint8_t const *r, bool isRoot = false) {
                Entry e;
                e.lba = Le32(r + 2);
                e.size = Le32(r + 10);
                e.directory = (r[25] & 0x02) != 0;
                std::uint8_t const nameLen = r[32];
                std::string name(reinterpret_cast<char const *>(r + 33), nameLen);
                if (isRoot) return e;
                if (nameLen == 1 && (name[0] == 0 || name[0] == 1)) return {};  // "." and ".."
                if (auto const semi = name.find(';'); semi != std::string::npos) name.resize(semi);
                if (!name.empty() && name.back() == '.') name.pop_back();
                e.name = Upper(name);
                return e;
            }

            std::ifstream m_file;
            bool m_raw{};
            std::uint32_t m_dataOffset{};
            std::string m_systemId;
            Entry m_root;
        };

        struct GameLayout {
            std::string folder;       // resources/<folder>
            std::string sourceDir;    // directory on the disc to copy ("" = root)
            std::string destination;  // subfolder inside resources/<folder>
            std::string title;
        };

        std::optional<GameLayout> Identify(Image &img, std::map<std::string, Entry> const &root) {
            auto has = [&](char const *n) { return root.contains(n); };
            // PlayStation discs: SYSTEM.CNF names the boot executable, whose name is the serial.
            if (has("SYSTEM.CNF")) {
                auto any = [&](std::initializer_list<char const *> names) {
                    return std::ranges::any_of(names, [&](char const *n) { return has(n); });
                };
                // NFS3 PS1 keeps its tracks as ZZZTR??.TRK in the disc root.
                if (any({"SLUS_006.20"}) || has("ZZZTR00A.TRK"))
                    return GameLayout{"NFS_3_PS1", "", "", "Need for Speed III: Hot Pursuit (PlayStation)"};
                if (any({"SLUS_008.26"}))
                    return GameLayout{"NFS_4_PS1", "", "", "Need for Speed: High Stakes (PlayStation)"};
                return std::nullopt;
            }
            if (has("NFSHS.EXE") && has("DATA")) return GameLayout{"NFS_4", "DATA", "data", "Need for Speed: High Stakes (PC)"};
            if ((has("NFS3.EXE") || has("SETUP.EXE")) && has("GAMEDATA") && has("FEDATA"))
                return GameLayout{"NFS_3", "", "", "Need for Speed III: Hot Pursuit (PC)"};
            (void)img;
            return std::nullopt;
        }
    } // namespace

    namespace {
        // Child of `dir` whose name matches case-insensitively (Windows installs mix cases).
        std::optional<fs::path> FindChild(fs::path const &dir, std::string const &name) {
            std::error_code ec;
            for (auto const &entry : fs::directory_iterator(dir, ec))
                if (Lower(entry.path().filename().string()) == name) return entry.path();
            return std::nullopt;
        }

        // The file name, or nothing for one that this system's code page cannot spell.
        std::string Name(fs::path const &path) {
            auto const name = path.filename().u8string();
            return Lower(std::string(name.begin(), name.end()));
        }
        // What a folder holds; an unreadable one holds nothing.
        std::vector<fs::path> Children(fs::path const &dir) {
            std::vector<fs::path> children;
            std::error_code ec;
            for (fs::directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) children.push_back(it->path());
            std::ranges::sort(children);
            return children;
        }

        bool CopyLowercase(fs::path const &from, fs::path const &to, std::size_t &files, std::error_code &ec) {
            if (fs::is_directory(from, ec)) {
                fs::create_directories(to, ec);
                if (ec) return false;
                for (auto const &child : Children(from))
                    if (!CopyLowercase(child, to / Name(child), files, ec)) return false;
                return true;
            }
            fs::copy_file(from, to, fs::copy_options::overwrite_existing, ec);
            files += !ec;
            return !ec;
        }

        // An installed PC game, wherever its folders were put. `parts` are the ones OpenNFS reads.
        struct Installed {
            char const *game, *title, *destination;
            std::vector<std::string> parts;
            int (*score)(fs::path const &); // 0: not this game; else how much of it is there
        };
        // Folders below `dir`/`group` that hold the file.
        int Holding(fs::path const &dir, char const *group, char const *file) {
            auto const parent = FindChild(dir, group);
            int n = 0;
            if (parent)
                for (auto const &child : Children(*parent)) n += FindChild(child, file).has_value();
            return n;
        }
        // The folder with TRACKS and CARS in it: "data" of an installed High Stakes, whatever it is called now.
        int HighStakesData(fs::path const &dir) {
            int const tracks = Holding(dir, "tracks", "tr.frd"), cars = tracks ? Holding(dir, "cars", "car.viv") : 0;
            return cars ? tracks + cars : 0;
        }
        int HotPursuitRoot(fs::path const &dir) {
            auto const data = FindChild(dir, "gamedata");
            return data && FindChild(dir, "fedata") && FindChild(*data, "tracks") && FindChild(*data, "carmodel");
        }
        std::vector<Installed> const &InstalledGames() {
            static std::vector<Installed> const games{
                {"NFS_3", "Need for Speed III: Hot Pursuit (PC)", "", {"gamedata", "fedata"}, HotPursuitRoot},
            };
            return games;
        }

        // Is the game there, complete enough to be left alone?
        bool Ready(fs::path const &resourceRoot, std::string const &game) {
            if (game == "NFS_4") return HighStakesData(resourceRoot / game / "data") > 0;
            for (auto const &known : InstalledGames())
                if (game == known.game) return known.score(resourceRoot / game / known.destination) > 0;
            return !Children(resourceRoot / game).empty();
        }

        // The most complete copy of the game below `dir`.
        void Search(fs::path const &dir, int depth, Installed const &game, std::pair<int, fs::path> &best) {
            if (int const score = game.score(dir); score > best.first) best = {score, dir};
            if (depth == 0) return;
            for (auto const &child : Children(dir)) {
                std::error_code ec;
                auto const name = Name(child);
                if (!fs::is_directory(child, ec) || name.starts_with('.') || name.ends_with(".importing") || name == "shaders" ||
                    (name.starts_with("nfs_") && name != Lower(game.game)))
                    continue;
                Search(child, depth - 1, game, best);
            }
        }

        // High Stakes cars have a model of the third FCE kind; NFS III's file of the same name has another.
        bool IsHighStakesCar(fs::path const &viv) {
            std::ifstream in(viv, std::ios::binary);
            auto const be32 = [&] { std::uint8_t b[4]{}; in.read(reinterpret_cast<char *>(b), 4); return std::uint32_t(b[0]) << 24 | b[1] << 16 | b[2] << 8 | b[3]; };
            char kind[4]{};
            in.read(kind, 4);
            if (std::string(kind, 3) != "BIG") return false;
            be32();
            auto const count = be32();
            be32();
            for (std::uint32_t i = 0; in && i < std::min(count, 4096u); ++i) {
                auto const at = be32();
                be32();
                std::string name;
                std::getline(in, name, '\0');
                name = Lower(name);
                if (name != "car.fce" && name != "hel.fce") continue;
                in.seekg(at);
                return be32() == 0x14101000u;
            }
            return false;
        }

        // High Stakes for the PC in pieces: single track and car folders, and the shared ones, wherever they were put.
        struct Pieces {
            std::map<std::string, fs::path> found; // where it goes below NFS_4/data -> where it is
            std::map<std::string, std::string> lacking; // a track folder that is not whole: what it lacks
        };
        std::string CarPlace(fs::path const &folder) {
            static std::map<std::string, std::string> const shared{ // where the game keeps those that are not raced
                {"caprice", "traffic/pursuit/"}, {"sedan", "traffic/pursuit/"}, {"0000", "traffic/choppers/"}, {"bus", "traffic/"}, {"ebus", "traffic/"},
                {"esedan", "traffic/"}, {"esemi", "traffic/"}, {"hatchbk", "traffic/"}, {"minivan", "traffic/"}, {"pickup", "traffic/"},
                {"sedan2", "traffic/"}, {"sedan4", "traffic/"}, {"semi", "traffic/"}, {"snowplow", "traffic/"}, {"suv", "traffic/"},
                {"truck50s", "traffic/"}, {"wagon", "traffic/"}, {"watertrk", "traffic/"}};
            auto const name = Name(folder), above = Name(folder.parent_path());
            if (above == "pursuit" || above == "choppers") return "cars/traffic/" + above + "/" + name;
            auto const known = shared.find(name);
            return "cars/" + (known == shared.end() ? above == "traffic" ? "traffic/" : "" : known->second) + name;
        }
        void Gather(fs::path const &dir, int depth, Pieces &pieces) {
            std::error_code ec;
            for (auto const &child : Children(dir)) {
                auto const name = Name(child);
                if (!fs::is_directory(child, ec)) {
                    if (name == "plac.viv") pieces.found.try_emplace(name, child);
                    continue;
                }
                // OpenNFS's own folders and other games.
                if (name.empty() || name.starts_with('.') || name.ends_with(".importing") || name == "shaders" || name == "assets" || name == "gamedata" ||
                    name == "fedata" || (name.starts_with("nfs_") && name != "nfs_4"))
                    continue;
                if (FindChild(child, "tr.frd")) {
                    std::string lacks;
                    for (auto const *file : {"tr0.qfs", "heights.sim", "spdfa.bin", "spdra.bin"})
                        if (!FindChild(child, file)) lacks += (lacks.empty() ? "" : ", ") + std::string(file);
                    if (lacks.empty()) pieces.found.try_emplace("tracks/" + name, child);
                    else pieces.lacking.try_emplace(name, lacks);
                    continue;
                }
                if (auto const viv = FindChild(child, "car.viv")) {
                    if (IsHighStakesCar(*viv)) pieces.found.try_emplace(CarPlace(child), child);
                    continue;
                }
                bool const shared = (name == "gameart" && FindChild(child, "hud98.qfs")) || (name == "audio" && FindChild(child, "sfx") && FindChild(child, "speech")) ||
                                    ((name == "text" || name == "feart" || name == "menus" || name == "showcase" || name == "movies") &&
                                     (FindChild(dir, "tracks") || FindChild(dir, "gameart") || FindChild(dir, "cars")));
                if (shared) pieces.found.try_emplace(name, child);
                else if (depth > 0) Gather(child, depth - 1, pieces);
            }
        }
        // Brings in whatever is not there yet; what is there is left alone.
        std::optional<Result> ImportPieces(std::vector<std::pair<fs::path, int>> const &places, fs::path const &resourceRoot) {
            Pieces pieces;
            for (auto const &[place, depth] : places) Gather(place, depth, pieces);
            fs::path const data = resourceRoot / "NFS_4" / "data";
            std::error_code ec;
            Result result;
            result.game = "NFS_4";
            int tracks = 0, cars = 0, others = 0;
            std::string failed;
            for (auto const &[place, source] : pieces.found) {
                fs::path const to = data / place;
                if (fs::exists(to, ec)) continue;
                // Under another name until it is whole.
                fs::path const partial = data / (Name(to) + ".importing");
                fs::remove_all(partial, ec);
                fs::create_directories(to.parent_path(), ec);
                if (!ec && CopyLowercase(source, partial, result.files, ec)) fs::rename(partial, to, ec);
                if (ec) {
                    failed = place + ": " + ec.message();
                    fs::remove_all(partial, ec);
                    break;
                }
                if (place.starts_with("tracks/")) ++tracks;
                else if (!place.starts_with("cars/")) continue;
                else if (place.starts_with("cars/traffic/")) ++others;
                else ++cars;
            }
            // Say what is short once there is news, or as long as the game cannot be played for it.
            bool const ready = HighStakesData(data) > 0;
            if (!result.files && failed.empty() && (ready || (pieces.found.empty() && pieces.lacking.empty()))) return std::nullopt;
            result.ok = result.files > 0 && failed.empty();
            result.message = "High Stakes (PC): added " + std::to_string(tracks) + " tracks, " + std::to_string(cars) + " cars, " + std::to_string(others) +
                             " traffic and police cars (" + std::to_string(result.files) + " files).";
            if (!failed.empty()) result.message += " Copying stopped at " + failed + ".";
            for (auto const &[track, lacks] : pieces.lacking)
                if (!fs::exists(data / "tracks" / track, ec)) result.message += " " + track + " lacks " + lacks + ".";
            if (!ready) result.message += Holding(data, "tracks", "tr.frd") ? " No car folders (with car.viv in them) were found." : " No whole track folders (with tr.frd in them) were found.";
            else {
                std::string without;
                for (auto const &[folder, what] : {std::pair{"gameart", "its dashboard"}, {"audio", "its sounds"}})
                    if (!fs::exists(data / folder, ec)) without += (without.empty() ? "" : " and ") + std::string(what) + " (the " + folder + " folder)";
                if (!without.empty()) result.message += " Not found: " + without + ".";
            }
            return result;
        }

        Result ImportInstalled(fs::path const &folder, fs::path const &resourceRoot, Installed const &game) {
            Result result;
            result.game = game.game;
            std::error_code ec;
            fs::path const staging = resourceRoot / (std::string(game.game) + ".importing");
            fs::remove_all(staging, ec);
            auto const from = fs::weakly_canonical(folder, ec).string();
            for (auto const &part : game.parts) {
                auto const source = FindChild(folder, part);
                if (!source) continue;
                fs::create_directories(staging / game.destination, ec);
                if (ec || !CopyLowercase(*source, staging / game.destination / part, result.files, ec)) {
                    result.message = "Could not copy " + std::string(game.title) + " from " + from + ": " + ec.message();
                    fs::remove_all(staging, ec);
                    return result;
                }
            }
            fs::remove_all(resourceRoot / game.game, ec);
            fs::rename(staging, resourceRoot / game.game, ec);
            result.ok = !ec;
            result.message = result.ok ? "Imported " + std::string(game.title) + " from " + from + " (" + std::to_string(result.files) + " files)"
                                       : "Could not move the imported files into place: " + ec.message();
            return result;
        }
    } // namespace

    Result ImportImage(fs::path const &imagePath, fs::path const &resourceRoot, bool onlyMissing) {
        Result result;
        fs::path image = imagePath;
        if (Lower(image.extension().string()) == ".cue") {
            auto const data = ResolveCue(image);
            if (!data) { result.message = image.filename().string() + ": .cue has no FILE line"; return result; }
            image = *data;
        }

        Image img;
        std::string error;
        if (!img.Open(image, error)) {
            result.message = image.filename().string() + ": " + error;
            return result;
        }

        std::map<std::string, Entry> root;
        for (Entry const &e : img.List(img.Root())) root[e.name] = e;
        auto const layout = Identify(img, root);
        if (!layout) {
            result.message = image.filename().string() + ": not a Need for Speed disc that is supported";
            return result;
        }
        result.game = layout->folder;
        if (onlyMissing && Ready(resourceRoot, layout->folder)) {
            result.present = true;
            result.message = layout->title + " is already there";
            return result;
        }

        Entry start = img.Root();
        if (!layout->sourceDir.empty()) start = root.at(layout->sourceDir);
        fs::path const target = resourceRoot / layout->folder / layout->destination;

        // Copy into a temporary folder first so a failed import never looks complete.
        fs::path const staging = resourceRoot / (layout->folder + ".importing");
        std::error_code ec;
        fs::remove_all(staging, ec);
        fs::path const stagingTarget = staging / layout->destination;

        std::function<bool(Entry const &, fs::path const &, int)> copy = [&](Entry const &dir, fs::path const &to, int depth) {
            if (depth > 16) return false;  // guards against malformed, self-referencing directories
            fs::create_directories(to);
            for (Entry const &e : img.List(dir)) {
                fs::path const dest = to / Lower(e.name);
                if (e.directory) {
                    if (!copy(e, dest, depth + 1)) return false;
                } else {
                    if (!img.Extract(e, dest)) return false;
                    ++result.files;
                }
            }
            return true;
        };
        if (!copy(start, stagingTarget, 0)) {
            fs::remove_all(staging, ec);
            result.message = image.filename().string() + ": read error while copying (damaged or truncated image?)";
            return result;
        }
        fs::remove_all(resourceRoot / layout->folder, ec);
        fs::rename(staging, resourceRoot / layout->folder, ec);
        if (ec) {
            result.message = "Couldn't move imported files into place: " + ec.message();
            return result;
        }
        (void)target;
        result.ok = true;
        result.message = "Imported " + layout->title + " from " + imagePath.filename().string() + " (" +
                         std::to_string(result.files) + " files)";
        return result;
    }

    int RestoreOriginalPolice(fs::path const &resourceRoot, fs::path const &discFolder) {
        std::error_code ec;
        fs::path const target = resourceRoot / "NFS_3" / "gamedata" / "carmodel" / "traffic" / "origpursuit";
        auto have = [&] {
            int n = 0;
            for (int k = 0; k < 6; ++k)
                if (fs::exists(target / ("000" + std::to_string(k)) / "car.viv", ec)) ++n;
            return n;
        };
        if (!fs::is_directory(resourceRoot / "NFS_3", ec) || have() == 6) return have();

        // PATCHFL2/BACKUP/Original_cars/TRAFFIC/PURSUIT below `root`, or nullopt.
        auto backupIn = [&](fs::path const &patch) -> std::optional<fs::path> {
            if (auto b = FindChild(patch, "backup"))
                if (auto o = FindChild(*b, "original_cars"))
                    if (auto t = FindChild(*o, "traffic"))
                        if (auto p = FindChild(*t, "pursuit"); p && fs::is_directory(*p, ec)) return p;
            return std::nullopt;
        };
        std::optional<fs::path> backup;
        std::function<void(fs::path const &, int)> search = [&](fs::path const &dir, int depth) {
            if (backup || !fs::is_directory(dir, ec)) return;
            if (auto patch = FindChild(dir, "patchfl2"))
                if ((backup = backupIn(*patch))) return;
            if (depth == 0) return;
            for (auto const &entry : fs::directory_iterator(dir, ec)) {
                if (backup) return;
                std::string const name = Lower(entry.path().filename().string());
                // Skip the big extracted data trees; the backup sits beside them, not inside.
                if (!entry.is_directory(ec) || name.starts_with('.') || name == "gamedata" || name == "fedata" || name == "data" ||
                    name == "shaders" || name == "bin")
                    continue;
                search(entry.path(), depth - 1);
            }
        };
        search(resourceRoot / "NFS_3", 2);
        search(discFolder, 3);
        search(resourceRoot, 2);
        search(resourceRoot / "..", 2);
        if (!backup) return have();

        for (int k = 0; k < 6; ++k) {
            std::string const name = "000" + std::to_string(k);
            fs::path const dest = target / name / "car.viv";
            if (fs::exists(dest, ec)) continue;
            auto source = FindChild(*backup, name);
            auto viv = source ? FindChild(*source, "car.viv") : std::nullopt;
            if (!viv) continue;
            fs::create_directories(dest.parent_path(), ec);
            fs::copy_file(*viv, dest, fs::copy_options::overwrite_existing, ec);
        }
        return have();
    }

    std::vector<Result> ImportFolder(fs::path const &discFolder, fs::path const &resourceRoot) {
        std::vector<Result> results;
        std::error_code ec;

        // Installed games first: they are found in discs/, resources/ or beside them, however deep or loose they were
        // dropped, and nothing already in place is replaced.
        std::vector<std::pair<fs::path, int>> places{{discFolder, 5}, {resourceRoot, 3}, {resourceRoot / ".." / "bin", 3}};
        if (!Ready(resourceRoot, "NFS_4")) places.push_back({resourceRoot / "..", 2});
        if (auto pieces = ImportPieces(places, resourceRoot)) results.push_back(*pieces);
        for (auto const &game : InstalledGames()) {
            if (Ready(resourceRoot, game.game)) continue;
            std::pair<int, fs::path> best;
            Search(discFolder, 4, game, best);
            Search(resourceRoot, 3, game, best);
            if (!best.first) Search(resourceRoot / "..", 2, game, best);
            if (best.first) results.push_back(ImportInstalled(best.second, resourceRoot, game));
        }

        std::vector<fs::path> images;
        for (auto const &path : Children(discFolder)) {
            std::string const ext = Lower(path.extension().string());
            if ((ext == ".cue" || ext == ".iso" || ext == ".bin") && fs::is_regular_file(path, ec)) images.push_back(path);
        }
        // Prefer a .cue over the .bin it points at, so the same disc isn't read twice.
        std::vector<fs::path> covered;
        for (auto const &p : images)
            if (Lower(p.extension().string()) == ".cue")
                if (auto data = ResolveCue(p)) covered.push_back(fs::weakly_canonical(*data, ec));
        std::ranges::sort(images);

        for (auto const &p : images) {
            if (std::ranges::find(covered, fs::weakly_canonical(p, ec)) != covered.end()) continue;
            Result r = ImportImage(p, resourceRoot, true);
            if (r.ok || !r.present) results.push_back(r);
        }
        return results;
    }
} // namespace OpenNFS::DiscImport
