// SPDX-License-Identifier: BSD-3-Clause
#include "import.h"
#include <iostream>
#include <pwd.h>
#include <sys/resource.h>
#include <unistd.h>
namespace fs=std::filesystem;
int main(int argc,char** argv) {
    if(argc==2 && std::string(argv[1])=="--help") {
        std::cout<<"Usage: cutefish-wallpaper-import-heic [--data-home DIRECTORY] FILE\n";return 0;
    }
    try {
        // Limits belong to the isolated worker, never to its hosting service.
        auto cap=[](int key,rlim_t n) {
            rlimit lim{};
            if(getrlimit(key,&lim)==0 && lim.rlim_cur>n) {
                lim.rlim_cur=n; if(setrlimit(key,&lim)!=0) throw std::runtime_error("Cannot set import limits");
            }
        };
        cap(RLIMIT_AS,3ULL*1024*1024*1024); cap(RLIMIT_CPU,300);
        fs::path home,source;
        if(argc==2){
            auto *pw=getpwuid(getuid()); if(!pw||!pw->pw_dir) throw std::runtime_error("Missing user home");
            home=fs::path(pw->pw_dir)/".local/share";source=argv[1];
        }else if(argc==4&&std::string(argv[1])=="--data-home"){home=argv[2];source=argv[3];}
        else throw std::runtime_error("Expected [--data-home DIRECTORY] FILE");
        std::cout<<cutefish::heic::importFile(fs::absolute(source),home).string()<<'\n';
    }catch(const std::exception &e){std::cerr<<"cutefish-wallpaper-import-heic: "<<e.what()<<'\n';return 1;}
}
