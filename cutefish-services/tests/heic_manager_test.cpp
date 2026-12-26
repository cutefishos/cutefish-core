// SPDX-License-Identifier: BSD-3-Clause
// Exercise the production persistence manager; place only its path services in
// the test sandbox (the real toolkit resolves home via passwd, not $HOME).
#include "../appearance/wallpapermanager.h"
#include <cutefish/wallpaper/heic_asset.h>
#include <cstdlib>
#include <fstream>
#include <stdexcept>
#include <iostream>
namespace fs=std::filesystem;
static std::string scratch;
namespace cutefish::base::paths {
std::string dataHome(){return scratch+"/data";}
std::vector<std::string> dataDirectories(){return {scratch+"/system"};}
}
static void need(bool b,const char *m){if(!b)throw std::runtime_error(m);}
int main() {
    char tmp[]="/tmp/medusa-heic-manager-XXXXXX";need(mkdtemp(tmp),"tmp");scratch=tmp;
    struct Guard{fs::path p;~Guard(){std::error_code ec;fs::remove_all(p,ec);}} guard{tmp};
    const fs::path root=fs::path(cutefish::base::paths::dataHome())/"backgrounds/cutefish/user/medusa-heic";
    std::string id(64,'b'); const auto dir=root/id,cover=dir/"cover.jpg";
    fs::create_directories(dir);std::ofstream(root/".publish.lock")<<"lock";
    std::ofstream(dir/".medusa-heic-v1")<<id<<'\n';
    std::ofstream(dir/"asset.tsv")<<"MEDUSA_HEIC\t1\nv\t0\tstill-0000.jpg\nd\t0\n";
    std::ofstream(cover)<<"native importer poster";std::ofstream(dir/"still-0000.jpg")<<"one";
    const auto original=fs::path(tmp)/"ordinary.jpg";std::ofstream(original)<<"untouched source";
    const std::string ini=scratch+"/services.conf";
    std::string gallery;
    { cutefish::base::Settings cfg(ini);WallpaperManager m(cfg);
      m.setWallpaper(original);gallery=m.wallpaper();
      need(gallery!=original && fs::is_regular_file(gallery),"ordinary copied");
      m.setWallpaper(cover);m.setWallpaper(cover);
      need(m.userWallpapers().size()==2 && m.wallpaper()==cover,"HEIC dedup/in-place");
    }
    { cutefish::base::Settings cfg(ini);WallpaperManager m(cfg);
      need(m.wallpaper()==cover && m.userWallpapers().size()==2,"HEIC restored");
      need(bool(cutefish::wallpaper::Asset::load(m.wallpaper(),root)),"descriptor restored");
      m.removeUserWallpaper(cover);
      need(!fs::exists(dir) && m.wallpaper()==gallery && m.userWallpapers().size()==1,"active release/switch");
      m.removeUserWallpaper(gallery);
      need(m.userWallpapers().empty() && m.backgroundType()==1 && fs::exists(original),"last image back to color");
    }
    std::cout<<"PASS wallpaper service: full import-reference lifecycle, restoration, removal, old JPEG source preserved.\n";
}
