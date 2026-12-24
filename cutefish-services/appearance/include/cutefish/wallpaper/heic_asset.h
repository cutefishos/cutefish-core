// SPDX-License-Identifier: BSD-3-Clause
#pragma once

#include <algorithm>
#include <array>
#include <cerrno>
#include <charconv>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <filesystem>
#include <fcntl.h>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

namespace cutefish::wallpaper {
struct SolarAnchor { double altitude, azimuth; int index; };
namespace detail {
namespace fs = std::filesystem;

inline bool digest(std::string_view id) {
    return id.size()==64 && id.find_first_not_of("0123456789abcdef")==id.npos;
}
// Strict lexical check, rather than trusting a sidecar next to arbitrary JPEGs.
inline bool managedCover(const fs::path &file, const fs::path &root) {
    return root.is_absolute() && file.is_absolute() && file.lexically_normal()==file
        && file.filename()=="cover.jpg" && file.parent_path().parent_path()==root
        && digest(file.parent_path().filename().string());
}
inline bool regular(const fs::path &p) {
    struct stat st{};
    return lstat(p.c_str(),&st)==0 && S_ISREG(st.st_mode) && st.st_size>0;
}
inline std::optional<std::string> smallFile(const fs::path &p,size_t limit) {
    const int fd=open(p.c_str(),O_RDONLY|O_NONBLOCK|O_CLOEXEC|O_NOFOLLOW);
    if(fd<0) return {};
    struct Guard {int fd;~Guard(){close(fd);}} guard{fd};
    struct stat st{};
    if(fstat(fd,&st) || !S_ISREG(st.st_mode) || st.st_size<=0 || uint64_t(st.st_size)>limit) return {};
    std::string s(size_t(st.st_size),'\0');
    for(size_t pos=0;pos<s.size();) {
        auto n=read(fd,s.data()+pos,s.size()-pos);
        if(n<0 && errno==EINTR) continue;
        if(n<=0) return {};
        pos+=size_t(n);
    }
    return s;
}
template<class T> inline bool number(std::string_view s,T &out) {
    if(s.empty()) return false;
    auto [end,ec]=std::from_chars(s.data(),s.data()+s.size(),out);
    return ec==std::errc{} && end==s.data()+s.size();
}
inline std::string still(int i) {
    auto digits=std::to_string(i);
    return "still-"+std::string(4-digits.size(),'0')+digits+".jpg";
}
inline bool title(std::string_view s) {
    if (s.empty() || s.size()>255 || s=="." || s=="..") return false;
    return s.find_first_of("/\\")==s.npos && std::none_of(s.begin(),s.end(),
        [](unsigned char c){return c<32 || c==127;});
}
using Vec=std::array<double,3>;
constexpr double rad=3.14159265358979323846/180.;
inline Vec direction(double alt,double az) {
    double h=alt*rad,a=az*rad;
    return {std::cos(h)*std::sin(a),std::cos(h)*std::cos(a),std::sin(h)};
}
// Low-precision solar ephemeris in UTC; east/north/up remains well-defined
// at the poles and at zenith. Azimuth is clockwise from geographical north.
inline Vec sun(std::time_t now,double latitude,double longitude) {
    double d=double(now)/86400.-10957.5; // J2000.0
    double g=std::remainder(357.528+.9856003*d,360.)*rad;
    double lam=std::remainder(280.460+.9856474*d+1.915*std::sin(g)+.020*std::sin(2*g),360.)*rad;
    double eps=(23.439-.0000004*d)*rad,phi=latitude*rad;
    double dec=std::asin(std::sin(eps)*std::sin(lam));
    double ra=std::atan2(std::cos(eps)*std::sin(lam),std::cos(lam));
    double h=std::remainder(280.46061837+360.98564736629*d+longitude,360.)*rad-ra;
    return {-std::cos(dec)*std::sin(h),std::sin(dec)*std::cos(phi)-std::cos(dec)*std::cos(h)*std::sin(phi),
             std::sin(dec)*std::sin(phi)+std::cos(dec)*std::cos(h)*std::cos(phi)};
}
} // namespace detail

// Versioned, local HEIC asset shared by Settings and the compositor; does not
// link an image decoder into either process. An ordinary file returns nullopt.
struct Asset {
    std::string name,cover;
    int primary=-1;
    std::map<int,std::string> posters;
    std::vector<std::pair<double,int>> times;
    std::vector<SolarAnchor> solar;
    std::optional<int> light,dark;

    static std::optional<Asset> load(const std::string &selected,const std::string &managedRoot) {
        namespace fs=std::filesystem;
        const fs::path path(selected),root(managedRoot),dir=path.parent_path();
        if(!detail::managedCover(path,root)) return {};
        struct stat st{};
        if(lstat(root.c_str(),&st)||!S_ISDIR(st.st_mode)||lstat(dir.c_str(),&st)||!S_ISDIR(st.st_mode)
            ||st.st_uid!=getuid()||!detail::regular(path)) return {};
        const auto tag=detail::smallFile(dir/".medusa-heic-v1",65);
        if(!tag||*tag!=dir.filename().string()+"\n") return {};
        const auto bytes=detail::smallFile(dir/"asset.tsv",256*1024);
        if(!bytes || bytes->find('\0')!=std::string::npos) return {};
        Asset a; a.cover=selected; size_t pos=0,lines=0;
        while(pos<bytes->size()) {
            auto e=bytes->find('\n',pos);
            auto line=std::string_view(*bytes).substr(pos,e==bytes->npos?bytes->size()-pos:e-pos);
            pos=e==bytes->npos?bytes->size():e+1;
            if(++lines==1) { if(line!="MEDUSA_HEIC\t1")return {}; continue; }
            if(line.empty()) continue;
            if(lines>2600||line.size()>520) return {};
            std::array<std::string_view,4> f{}; size_t n=0,start=0;
            for(;;) { if(n==4)return {}; auto j=line.find('\t',start);
                f[n++]=line.substr(start,j==line.npos?j:j-start); if(j==line.npos)break;start=j+1; }
            int idx=-1; double x=0,y=0;
            if(f[0]=="n" && n==2 && a.name.empty() && detail::title(f[1])) a.name=f[1];
            else if(f[0]=="v" && n==3 && detail::number(f[1],idx) && idx>=0 && idx<=9999
                    && a.posters.size()<512 && f[2]==detail::still(idx)) {
                if(!a.posters.emplace(idx,(dir/std::string(f[2])).string()).second) return {};
            } else if(f[0]=="d" && n==2 && a.primary<0 && detail::number(f[1],a.primary) && a.primary>=0) {}
            else if(f[0]=="t" && n==3 && a.times.size()<1024 && detail::number(f[1],x)
                    && x>=0 && x<=1 && detail::number(f[2],idx)) a.times.emplace_back(x==1?0.:x,idx);
            else if(f[0]=="s" && n==4 && a.solar.size()<1024 && detail::number(f[1],x)
                    && x>=-90 && x<=90 && detail::number(f[2],y) && y>=-360 && y<=360
                    && detail::number(f[3],idx)) a.solar.push_back({x,y,idx});
            else if(f[0]=="a" && n==3 && (f[1]=="light"||f[1]=="dark") && detail::number(f[2],idx)) {
                auto &slot=f[1]=="light"?a.light:a.dark;
                if(slot) return {};
                slot=idx;
            } else return {};
        }
        const auto has=[&](int i){return a.posters.contains(i);};
        if(!has(a.primary)||(a.light&&!has(*a.light))||(a.dark&&!has(*a.dark))) return {};
        for(auto &p:a.times) if(!has(p.second)) return {};
        for(auto &p:a.solar) if(!has(p.index)) return {};
        std::stable_sort(a.times.begin(),a.times.end(),[](const auto &x,const auto &y){return x.first<y.first;});
        if(a.name.empty()) a.name="HEIC";
        return a;
    }
    bool needsClock() const {return !times.empty()||!solar.empty();}
    std::string select(std::time_t now,bool isDark,std::optional<std::pair<double,double>> coords={}) const {
        int idx=(isDark?dark:light).value_or(primary);
        std::tm local{};
        if(!times.empty() && localtime_r(&now,&local)) {
            double phase=(local.tm_hour*3600.+local.tm_min*60.+local.tm_sec)/86400.;
            auto next=std::upper_bound(times.begin(),times.end(),phase,[](double a,const auto&b){return a<b.first;});
            idx=(next==times.begin()?times.back():*std::prev(next)).second;
        }
        if(!solar.empty() && coords && std::abs(coords->first)<=90 && std::abs(coords->second)<=180) {
            auto v=detail::sun(now,coords->first,coords->second);
            double best=-2.;
            for(const auto &s:solar){auto w=detail::direction(s.altitude,s.azimuth);
                double d=v[0]*w[0]+v[1]*w[1]+v[2]*w[2];
                if(d>best){best=d;idx=s.index;}}
        }
        auto it=posters.find(idx);
        return it!=posters.end() && detail::regular(it->second)?it->second:cover;
    }
};
} // namespace cutefish::wallpaper
