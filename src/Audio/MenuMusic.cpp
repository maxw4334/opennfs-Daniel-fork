#include "MenuMusic.h"
#include "PS1StakesMusic.h"
#include <algorithm>
#include <set>

namespace OpenNFS {
    MenuMusic::MenuMusic(std::filesystem::path const &resources, std::vector<std::string> &excludedSongs)
        : m_excludedSongs(excludedSongs) {
        std::set<std::string> const excluded(excludedSongs.begin(), excludedSongs.end());
        auto add=[&](std::string id, std::string title, std::filesystem::path path) {
            if (std::filesystem::is_regular_file(path))
                m_songs.push_back({id,std::move(title),std::move(path),!excluded.contains(id)});
        };
        for (int i=1;i<=8;++i) {
            auto const name="show"+std::to_string(i);
            add("NFS_3/"+name,"NFS3 - Showroom "+std::to_string(i),resources/"NFS_3/gamedata/audio/pc"/(name+".mus"));
        }
        for (int i=0;i<6;++i) {
            auto const name="zzmenu"+std::to_string(i);
            add("NFS_3_PS1/"+name,"NFS3 PS1 - Menu "+std::to_string(i+1),resources/"NFS_3_PS1"/(name+".mus"));
        }
        for (int i=1;i<=4;++i) {
            auto const name="menu"+std::to_string(i);
            add("NFS_4/"+name,"NFS4 - Menu "+std::to_string(i),resources/"NFS_4/data/audio/music"/(name+".asf"));
        }
        auto const archive=resources/"NFS_4_PS1/zzzzamus.viv";
        if (!std::filesystem::is_regular_file(archive)) return;
        try {
            for (auto const &[name, offset] : PS1Stakes::Songs(archive)) {
                if (!name.starts_with("zmenu") && !name.starts_with("garage")) continue;
                auto const dash=name.find('-');
                if (dash==std::string::npos) continue;
                auto title=name.substr(dash+1, name.find('-',dash+1)-dash-1);
                bool start=true;
                for (char &c:title) { if (start && c>='a' && c<='z') c=char(c-'a'+'A'); start=c==' '; }
                auto const id="NFS_4_PS1/"+name.substr(0,name.find('-',dash+1));
                m_songs.push_back({id,"NFS4 PS1 - "+title,archive,!excluded.contains(id),offset});
            }
        } catch (std::exception const &error) { m_error=error.what(); } // the other songs still play
    }

    void MenuMusic::SetEligible(std::size_t song, bool eligible) {
        if (song>=m_songs.size() || m_songs[song].eligible==eligible) return;
        m_songs[song].eligible=eligible;
        m_player.reset();
        m_failed=false;
        m_error.clear();
        auto const &id = m_songs[song].id;
        std::erase(m_excludedSongs, id);
        if (!eligible) m_excludedSongs.push_back(id);
    }

    void MenuMusic::Update(bool inMenu, bool muted, float volume) {
        if (!inMenu || muted) { m_player.reset(); return; }
        if (m_player) {
            m_player->SetVolume(volume);
            auto const error=m_player->Error();
            if (!error.empty()) { m_error=error; m_failed=true; m_player.reset(); }
            return;
        }
        if (m_failed) return;
        std::vector<StreamingMusic::Segment> playlist;
        for (auto const &song:m_songs) if (song.eligible) playlist.push_back({song.path,song.offset,!song.offset});
        if (playlist.empty()) return;
        try { 
            m_player=std::make_unique<StreamingMusic>(StreamingMusic::SegmentSelection{[playlist=std::move(playlist),song=std::size_t{}]() mutable {
                auto segment=playlist[song];
                song=(song+1)%playlist.size();
                return segment;
            }},volume);
         }
        catch (std::exception const &error) { m_error=error.what(); m_failed=true; }
    }
}
