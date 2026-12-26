// SPDX-License-Identifier: BSD-3-Clause
#pragma once
#include <cutefish/wallpaper/heic_asset.h>
#include <dirent.h>
#include <memory>
#include <sys/file.h>

namespace cutefish::wallpaper {
// Conservative collection. Remove only importer-created files from a private,
// marked bundle, never an original input, an arbitrary tree, or a live alias.
inline bool releaseBundle(const std::filesystem::path &root, const std::filesystem::path &cover,
                          const std::string &selected, const std::vector<std::string> &library,
                          const std::vector<std::string> &folders) {
    namespace fs=std::filesystem;
    if(!detail::managedCover(cover,root)) return false;
    const fs::path dir=cover.parent_path();
    auto inside=[](const fs::path &p,const fs::path &target) {
        const auto rel=p.lexically_relative(target);
        return !rel.empty() && *rel.begin()!="..";
    };
    std::error_code ec;
    const fs::path canonical=fs::weakly_canonical(dir,ec);
    if(ec) return false;
    auto live=[&](const std::string &entry,bool folder) {
        if(entry.empty()) return false;
        const auto p=fs::weakly_canonical(entry,ec);
        return ec || inside(p,canonical) || (folder && inside(canonical,p));
    };
    if(live(selected,false) ||
        std::any_of(library.begin(),library.end(),[&](auto &p){return live(p,false);}) ||
        std::any_of(folders.begin(),folders.end(),[&](auto &p){return live(p,true);})) return false;
    struct Fd { int n; ~Fd(){if(n>=0) close(n);} };
    constexpr int df=O_RDONLY|O_DIRECTORY|O_CLOEXEC|O_NOFOLLOW;
    constexpr int ff=O_RDONLY|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK;
    Fd parent{open(root.c_str(),df)};
    if(parent.n<0)return false;
    Fd lock{openat(parent.n,".publish.lock",ff)};
    struct stat info{};
    if(lock.n<0||fstat(lock.n,&info)||!S_ISREG(info.st_mode)||info.st_uid!=getuid()||
            flock(lock.n,LOCK_EX|LOCK_NB))return false;
    auto id=dir.filename().string();
    Fd pkg{openat(parent.n,id.c_str(),df)};
    if(pkg.n<0||fstat(pkg.n,&info)||info.st_uid!=getuid())return false;
    Fd mark{openat(pkg.n,".medusa-heic-v1",ff)};
    std::array<char,65> marker{};
    if(mark.n<0||fstat(mark.n,&info)||!S_ISREG(info.st_mode)||info.st_size!=65||
            read(mark.n,marker.data(),marker.size())!=65||std::string(marker.data(),marker.size())!=id+"\n")
        return false;
    int copy=dup(pkg.n);if(copy<0)return false;
    auto closeDir=[](DIR *p){closedir(p);};
    std::unique_ptr<DIR,decltype(closeDir)> listing(fdopendir(copy),closeDir);
    if(!listing) {close(copy);return false;}
    std::vector<std::string> contents;
    for(;;) {
        errno=0; const auto *d=readdir(listing.get());if(!d){if(errno)return false;break;}
        std::string name=d->d_name;
        if(name=="."||name=="..")continue;
        const bool still=name.size()==14 && name.starts_with("still-") && name.ends_with(".jpg")
            && name.substr(6,4).find_first_not_of("0123456789")==name.npos;
        if((name!=".medusa-heic-v1" && name!="asset.tsv" && name!="cover.jpg" && !still)||
            contents.size()>=520 || fstatat(pkg.n,name.c_str(),&info,AT_SYMLINK_NOFOLLOW)||
            !S_ISREG(info.st_mode) || info.st_uid!=getuid())return false;
        contents.push_back(std::move(name));
    }
    for(const auto &name:contents)
        if(unlinkat(pkg.n,name.c_str(),0))return false;
    return unlinkat(parent.n,id.c_str(),AT_REMOVEDIR)==0;
}
} // namespace cutefish::wallpaper
