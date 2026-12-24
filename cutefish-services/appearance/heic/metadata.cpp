// SPDX-License-Identifier: BSD-3-Clause
#include "metadata.h"
#include <expat.h>
#include <openssl/evp.h>
#include <plist/plist.h>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <iomanip>
#include <limits>
#include <locale>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <string_view>

namespace cutefish::heic {
namespace {
void check(bool v,const char *s){if(!v)throw std::runtime_error(s);}
constexpr size_t MaxPacket=2*1024*1024;
const std::string ns="http://ns.apple.com/namespace/1.0/|";
std::string tag(const char *name) {
    std::string_view s=name;
    if(s.size()<=ns.size() || s.substr(0,ns.size())!=ns)return {};
    s.remove_prefix(ns.size()); return (s=="solar"||s=="h24"||s=="apr")?std::string(s):std::string{};
}
std::string unbase64(std::string_view s) {
    std::string text; text.reserve(s.size());
    for(unsigned char c:s){
        if(c==' '||c=='\r'||c=='\n'||c=='\t')continue;
        check((c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||
              c=='+'||c=='/'||c=='=',"Malformed Apple metadata Base64");
        text+=char(c);
    }
    check(!text.empty() && text.size()%4==0 && text.size()<=MaxPacket,"Malformed Apple metadata length");
    size_t pad=0;
    while(pad<text.size()&&text[text.size()-1-pad]=='=')++pad;
    check(pad<=2 && text.find('=')==(pad?text.size()-pad:std::string::npos),"Invalid Base64 padding");
    std::string out(text.size()/4*3,'\0');
    int n=EVP_DecodeBlock(reinterpret_cast<unsigned char*>(out.data()),
                          reinterpret_cast<const unsigned char*>(text.data()),int(text.size()));
    check(n>0 && size_t(n)>pad,"Invalid Base64 payload");out.resize(n-pad);return out;
}
struct Xml {
    XML_Parser p=nullptr;
    std::map<std::string,std::string>* dest=nullptr;
    int depth=0, nodes=0;
    bool failed=false;
    std::string field,value;
    void stop(){failed=true;XML_StopParser(p,XML_FALSE);}
    template<typename F> void safe(F f) noexcept {try{f();}catch(...){stop();}}
    void put(const std::string& k,const std::string& v) {
        auto bytes=unbase64(v);
        auto it=dest->find(k);
        if(it==dest->end())dest->emplace(k,std::move(bytes));
        else check(it->second==bytes,"Conflicting Apple metadata");
    }
    static void XMLCALL start(void *u,const char* n,const char** at) {
        Xml &x=*static_cast<Xml*>(u); x.safe([&]{
            check(++x.depth<=64 && ++x.nodes<=65536,"Excessive XML complexity");
            if(!x.dest)return;
            check(x.field.empty(),"Nested Apple metadata value");
            x.field=tag(n); x.value.clear();
            for(;*at;at+=2){auto key=tag(at[0]);if(!key.empty())x.put(key,at[1]);}
        });
    }
    static void XMLCALL end(void *u,const char*) {
        Xml &x=*static_cast<Xml*>(u); x.safe([&]{
            if(!x.field.empty()){x.put(x.field,x.value);x.field.clear();x.value.clear();}
            --x.depth;
        });
    }
    static void XMLCALL chars(void *u,const char *v,int n) {
        Xml &x=*static_cast<Xml*>(u);x.safe([&]{if(!x.field.empty()){
            check(x.value.size()+n<=MaxPacket,"Oversized Apple metadata");x.value.append(v,n);
        }});
    }
    static void XMLCALL dtd(void *u,const char* name,const char* sys,const char* pub,int internal) {
        Xml &x=*static_cast<Xml*>(u);
        // XML plists normally include this public identifier. No external subset is loaded.
        if(x.dest||internal||!name||std::strcmp(name,"plist")||!pub||
           std::strcmp(pub,"-//Apple//DTD PLIST 1.0//EN")||!sys||
           (std::strcmp(sys,"http://www.apple.com/DTDs/PropertyList-1.0.dtd")&&
            std::strcmp(sys,"https://www.apple.com/DTDs/PropertyList-1.0.dtd"))) x.stop();
    }
    void parse(const std::string& data) {
        check(!data.empty()&&data.size()<=MaxPacket,"Invalid XML packet size");
        std::unique_ptr<XML_ParserStruct,decltype(&XML_ParserFree)> ctx(XML_ParserCreateNS(nullptr,'|'),XML_ParserFree);
        check(bool(ctx),"Cannot allocate XML parser");p=ctx.get();XML_SetUserData(p,this);
        XML_SetElementHandler(p,start,end); XML_SetCharacterDataHandler(p,chars);
        XML_SetStartDoctypeDeclHandler(p,dtd);
        check(XML_Parse(p,data.data(),int(data.size()),XML_TRUE)==XML_STATUS_OK&&!failed,"Invalid or conflicting wallpaper XML");
    }
};
int indexOf(plist_t node,int images) {
    check(node&&plist_get_node_type(node)==PLIST_UINT,"Expected integer frame index");
    uint64_t i=0;plist_get_uint_val(node,&i);check(i<uint64_t(images),"Frame index outside image collection");
    return int(i);
}
double number(plist_t node,double lo,double hi){
    double d=0;check(node,"Missing wallpaper coordinate");
    if(plist_get_node_type(node)==PLIST_UINT) {
        uint64_t u=0;plist_get_uint_val(node,&u);
        int64_t i=0;std::memcpy(&i,&u,sizeof i);d=double(i);
    }else {
        check(plist_get_node_type(node)==PLIST_REAL,"Invalid coordinate type");plist_get_real_val(node,&d);
    }
    check(std::isfinite(d)&&d>=lo&&d<=hi,"Coordinate or time outside valid range");return d;
}
std::string decimal(double x){
    std::ostringstream s;s.imbue(std::locale::classic());s<<std::setprecision(std::numeric_limits<double>::max_digits10)<<x;return s.str();
}
}
void Metadata::addXmp(const std::string& p){Xml x;x.dest=&payloads;x.parse(p);}
std::vector<std::string> Metadata::records(int images) const {
    std::vector<std::string> lines;
    std::map<std::string,int> appearance;
    for(const auto& [name,bytes]:payloads){
        plist_t raw=nullptr;
        if(bytes.compare(0,8,"bplist00")==0) plist_from_bin(bytes.data(),uint32_t(bytes.size()),&raw);
        else {Xml validator;validator.parse(bytes);plist_from_xml(bytes.data(),uint32_t(bytes.size()),&raw);}
        std::unique_ptr<void,decltype(&plist_free)> dict(raw,plist_free);
        check(raw&&plist_get_node_type(raw)==PLIST_DICT,"Invalid Apple wallpaper plist dictionary");
        if(name!="apr") {
            bool solar=name=="solar";
            auto table=plist_dict_get_item(raw,solar?"si":"ti");
            check(table&&plist_get_node_type(table)==PLIST_ARRAY,"Missing Apple wallpaper anchor table");
            const auto n=plist_array_get_size(table);check(n>0&&n<=1024,"Invalid Apple anchor count");
            for(uint32_t j=0;j<n;++j) {
                auto a=plist_array_get_item(table,j);
                check(a&&plist_get_node_type(a)==PLIST_DICT,"Invalid wallpaper anchor");
                auto field=[a](const char*k){return plist_dict_get_item(a,k);};
                const auto idx=std::to_string(indexOf(field("i"),images));
                if(solar){
                    auto alt=number(field("a"),-90,90), az=std::fmod(number(field("z"),-360,360)+360.,360.);
                    lines.push_back("s\t"+decimal(alt)+"\t"+decimal(az)+"\t"+idx);
                }else {
                    auto t=number(field("t"),0,1);
                    lines.push_back("t\t"+decimal(t==1?0:t)+"\t"+idx);
                }
            }
        }
        auto a=name=="apr"?raw:plist_dict_get_item(raw,"ap");
        if(!a) continue;
        check(plist_get_node_type(a)==PLIST_DICT,"Invalid appearance dictionary");
        for(const char *key:{"l","d"}) {
            auto v=plist_dict_get_item(a,key);if(!v){check(name!="apr","Incomplete appearance mapping");continue;}
            auto label=*key=='l'?"light":"dark";int index=indexOf(v,images);
            auto [it,newly]=appearance.emplace(label,index);
            check(newly||it->second==index,"Conflicting appearance mappings");
        }
    }
    for(const auto& [k,i]:appearance)lines.push_back("a\t"+k+"\t"+std::to_string(i));
    return lines;
}
}
