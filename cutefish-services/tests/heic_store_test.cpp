// SPDX-License-Identifier: BSD-3-Clause
#include "../appearance/heic_cleanup.h"
#include <cassert>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <stdexcept>
namespace fs=std::filesystem;
using namespace cutefish::wallpaper;
void need(bool b,const char *msg){if(!b)throw std::runtime_error(msg);}

int main() {
    char tmp[]="/tmp/medusa-heic-store-XXXXXX";need(mkdtemp(tmp),"temporary directory");
    fs::path root=fs::path(tmp)/"managed";
    struct Guard{fs::path dir;~Guard(){std::error_code ec;fs::remove_all(dir,ec);}} guard{tmp};
    std::string id(64,'a'); auto dir=root/id, c=dir/"cover.jpg";
    fs::create_directories(dir);std::ofstream(root/".publish.lock")<<"lock";
    auto put=[&](const char *name,const std::string &v){std::ofstream(dir/name)<<v;};
    put(".medusa-heic-v1",id+"\n");put("cover.jpg","cover");
    put("still-0000.jpg","a");put("still-0001.jpg","b");
    std::string prefix="MEDUSA_HEIC\t1\nn\tCoast.heic\nv\t0\tstill-0000.jpg\nv\t1\tstill-0001.jpg\nd\t0\n";
    put("asset.tsv",prefix+"t\t0.25\t0\nt\t0.5\t1\na\tlight\t1\n");
    auto load=[&]{return Asset::load(c,root);};
    auto a=load();need(bool(a) && a->needsClock() && a->name=="Coast.heic","title/clock");
    setenv("TZ","UTC0",1);tzset();
    for(int i=0;i<24;i++)need(a->select(i*3600,false)==(dir/(i>=6&&i<12?"still-0000.jpg":"still-0001.jpg")),"day wrap");
    put("asset.tsv",prefix+"s\t90\t0\t0\ns\t-90\t0\t1\na\tdark\t1\n");a=load();need(bool(a),"solar");
    auto noon=std::time_t{1710936000};
    need(a->select(noon,false,{{0.,0.}})==dir/"still-0000.jpg" && a->select(noon,false,{{0.,180.}})==dir/"still-0001.jpg","solar geography");
    need(a->select(noon,true)==dir/"still-0001.jpg", "no-location appearance fallback");
    fs::remove(dir/"still-0001.jpg");need(a->select(noon,true)==c,"missing poster fallback");
    for(const auto &bad:{"","MEDUSA_HEIC\t2\n","v\t2\t../b.jpg\n","s\tnan\t36\t0\n","a\tlight\t99\n","n\tunexpected\n"}){
        put("asset.tsv",bad[0]?prefix+bad:"");need(!load(),"malformed descriptor");
    }
    put("asset.tsv",prefix);
    auto release=[&]{return releaseBundle(root,c,"",{},{});};
    need(!Asset::load(dir/"ordinary.jpg",root),"ordinary unrelated JPEG");
    need(!releaseBundle(root,c,c,{},{}),"current selection");
    need(!releaseBundle(root,c,"",{c},{}),"in gallery");need(!releaseBundle(root,c,"",{},{root}),"in folder");
    auto alias=fs::path(tmp)/"alias";fs::create_symlink(c,alias);
    need(!releaseBundle(root,c,alias,{},{}),"alias reference");
    put("notes","user-added");need(!release()&&fs::exists(dir/"notes"),"keep user files");fs::remove(dir/"notes");
    fs::create_symlink(fs::path(tmp)/"else",dir/"still-0001.jpg");need(!release(),"symlink");fs::remove(dir/"still-0001.jpg");
    put(".medusa-heic-v1","wrong");need(!release()&&!load(),"bad marker");put(".medusa-heic-v1",id+"\n");
    int l=open((root/".publish.lock").c_str(),O_RDONLY);
    need(l>=0&&!flock(l,LOCK_EX)&&!release(),"pending publication");close(l);
    need(release() && !fs::exists(dir),"release");
    std::cout<<"PASS native HEIC store, schedules, geographic fallback, marker, aliases and conservative collection.\n";
}
