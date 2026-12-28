#pragma once
#include <algorithm>
#include <array>
#include <filesystem>
#include <fstream>
#include <random>
#include <string>

namespace OpenNFS::NFS3 {
    inline std::string PaintCode(float r,float g,float b) {
        float hi=std::max({r,g,b}), lo=std::min({r,g,b});
        if (hi<.16f) return "bk";
        if (hi-lo<.13f) return hi>.78f ? "wt" : hi>.38f ? "sv" : "dk";
        if (hi==b) return r>b*.65f ? "pu" : "bl";
        if (hi==g) return r>g*.85f && b<g*.4f ? "yl" : "gr";
        if (b>r*.55f && b>g) return "pu";
        if (g>r*.75f) return "yl";
        return g>r*.32f ? "or" : "rd";
    }

    // Read just the selected BIGF member. EaSoundBank accepts a filename only.
    template<class Reader>
    bool ReadMember(std::filesystem::path const &archive, std::string const &wanted, std::string const &fallback, Reader read) {
        std::ifstream in(archive,std::ios::binary);
        char magic[4];
        if (!in.read(magic,4) || std::string(magic,4)!="BIGF") return false;
        auto number=[&]() {
            unsigned char x[4]{};
            in.read(reinterpret_cast<char*>(x),4);
            return (unsigned(x[0])<<24)|(x[1]<<16)|(x[2]<<8)|x[3];
        };
        auto size=number(), count=number(), header=number();
        if (!in || count>128 || header>size) return false;
        unsigned offset=0,length=0;
        for (unsigned i=0;i<count;++i) {
            auto pos=number(), bytes=number();
            char name[64]{};
            if (!in.getline(name,sizeof name,'\0')) return false;
            for (auto &c : name) if (c >= 'A' && c <= 'Z') c += 'a' - 'A';
            bool exact=name==wanted;
            if (!exact && (fallback.empty() || std::string(name)!=fallback)) continue;
            if (pos<header || pos>size || bytes>size-pos || !bytes || bytes>2000000) return false;
            offset=pos;
            length=bytes;
            if (exact) break;
        }
        if (!length) return false;
        std::string data(length,'\0');
        if (!in.seekg(offset).read(data.data(),length)) return false;
        return read(data);
    }

    template<class Reader>
    bool ReadBankMember(std::filesystem::path const &archive, std::string const &wanted, std::string const &fallback, Reader read) {
        return ReadMember(archive,wanted,fallback,[&](std::string const &data) {
            namespace fs=std::filesystem;
            auto dir=fs::temp_directory_path()/("opennfs-radio-"+std::to_string(std::random_device{}()));
            if (!fs::create_directory(dir)) return false;
            auto file=dir/"speech.bnk";
            struct Cleanup {
                fs::path path;
                ~Cleanup() {
                    std::error_code ec;
                    fs::remove(path,ec);
                    fs::remove(path.parent_path(),ec);
                }
            } cleanup{file};
            std::ofstream out(file,std::ios::binary);
            out.write(data.data(),data.size());
            out.close();
            return out && read(file);
        });
    }

    template<class Reader>
    bool ReadDescription(std::filesystem::path const &archive, std::string const &paint, Reader read) {
        return ReadBankMember(archive,"ip"+paint+"spch.bnk","ipncspch.bnk",read);
    }
}
