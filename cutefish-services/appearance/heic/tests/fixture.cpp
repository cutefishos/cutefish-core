// SPDX-License-Identifier: BSD-3-Clause
// Small test-only, independently generated files; no Apple media or downloads.
#include <libheif/heif.h>
#include <plist/plist.h>
#include <openssl/evp.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iostream>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
void need(bool v,const char*s){if(!v)throw std::runtime_error(s);}
void ok(heif_error e){if(e.code!=heif_error_Ok)throw std::runtime_error(e.message?e.message:"libheif error");}
template<class T,auto F>using Ptr=std::unique_ptr<T,decltype(F)>;
using Pl=Ptr<void,&plist_free>;
plist_t appearance(){
    auto a=plist_new_dict();plist_dict_set_item(a,"l",plist_new_uint(0));plist_dict_set_item(a,"d",plist_new_uint(2));return a;
}
Pl values(const std::string& k,bool bad,bool gallery) {
    if(k=="apr")return Pl(appearance(),plist_free);
    auto dict=Pl(plist_new_dict(),plist_free);auto ar=plist_new_array();plist_dict_set_item(dict.get(),k=="h24"?"ti":"si",ar);
    if(k=="h24"){
        int ord[]={2,0,1};
        for(int i=0;i<(gallery?4:3);++i){
            auto item=plist_new_dict();plist_dict_set_item(item,"i",plist_new_uint(bad?99:gallery?i:ord[i]));
            double t=gallery?i/4.0:(i==2?.75:i==1?.25:0.0);plist_dict_set_item(item,"t",plist_new_real(t));
            plist_array_append_item(ar,item);
        }
    }else {
        for(int i=0;i<2;++i){
            auto item=plist_new_dict();plist_dict_set_item(item,"i",plist_new_uint(i?1:2));
            plist_dict_set_item(item,"a",plist_new_real(i?45.:-15.));plist_dict_set_item(item,"z",plist_new_real(i?90.:270.));
            plist_array_append_item(ar,item);
        }
        plist_dict_set_item(dict.get(),"ap",appearance());
    }return dict;
}
std::string payload(const std::string& k,bool xml,bool bad,bool gallery){
    auto value=values(k,bad,gallery);char* bytes=nullptr;uint32_t n=0;
    if(xml)plist_to_xml(value.get(),&bytes,&n);else plist_to_bin(value.get(),&bytes,&n);
    need(n&&bytes,"Cannot serialize plist");
    std::vector<unsigned char> b64(4*((n+2)/3)+1);
    int count=EVP_EncodeBlock(b64.data(),reinterpret_cast<unsigned char*>(bytes),n);std::free(bytes);
    return std::string(reinterpret_cast<char*>(b64.data()),count);
}
struct Rgb {int w=96,h=64;std::vector<unsigned char> bytes;};
std::string token(std::istream &f){
    std::string s;
    for(;;){f>>std::ws;if(f.peek()!='#')break;std::getline(f,s);}
    f>>s;return s;
}
Rgb inputPpm(const char* file){
    std::ifstream in(file,std::ios::binary);need(bool(in),"Cannot open gallery PPM");
    need(token(in)=="P6","Expected binary P6 PPM");Rgb rgb;
    rgb.w=std::stoi(token(in));rgb.h=std::stoi(token(in));
    need(rgb.w>0&&rgb.h>0&&rgb.w<=4096&&rgb.h<=4096&&token(in)=="255","Expected P6, dimensions <=4096, maxval 255");
    int sep=in.get();need(sep=='\n'||sep=='\r'||sep==' '||sep=='\t',"Invalid PPM header");
    if(sep=='\r'&&in.peek()=='\n')in.get();
    rgb.bytes.resize(size_t(rgb.w)*rgb.h*3);need(bool(in.read(reinterpret_cast<char*>(rgb.bytes.data()),rgb.bytes.size())),"Incomplete PPM");
    return rgb;
}
}
int main(int argc,char **argv){
    try {
        need(argc>=3,"Usage: cutefish-heic-fixture MODE OUTPUT.heic [four P6 PPM files for gallery]");
        std::string mode=argv[1];
        const std::set<std::string> modes{"h24","solar","apr","mixed","xml","bad-index","static","rotated","bad-xmp","bad-conflict","gallery"};
        need(modes.count(mode)&&argc==(mode=="gallery"?7:3),"Unknown fixture mode or wrong arguments");
        Ptr<heif_context,&heif_context_free> c(heif_context_alloc(),heif_context_free);
        heif_encoder* enc=nullptr;ok(heif_context_get_encoder_for_format(c.get(),heif_compression_HEVC,&enc));
        Ptr<heif_encoder,&heif_encoder_release> e(enc,heif_encoder_release);
        ok(heif_encoder_set_lossy_quality(enc,91));
        // Keep fixtures cheap to generate, even on large build machines.
        heif_encoder_set_parameter_string(enc,"x265:pools","none");
        heif_encoder_set_parameter_string(enc,"x265:frame-threads","1");
        size_t frames=mode=="gallery"?4:3;
        std::vector<Ptr<heif_image_handle,&heif_image_handle_release>> handles;
        for(size_t i=0;i<frames;++i){
            Rgb rgb;
            if(mode=="gallery")rgb=inputPpm(argv[3+i]);
            else {rgb.bytes.resize(size_t(rgb.w)*rgb.h*3);for(size_t j=0;j<rgb.bytes.size();++j)rgb.bytes[j]=(j%3==i)?230:16;}
            heif_image *raw=nullptr;ok(heif_image_create(rgb.w,rgb.h,heif_colorspace_RGB,heif_chroma_interleaved_RGB,&raw));
            Ptr<heif_image,&heif_image_release> im(raw,heif_image_release);
            ok(heif_image_add_plane(raw,heif_channel_interleaved,rgb.w,rgb.h,8));int stride=0;
            auto* data=heif_image_get_plane(raw,heif_channel_interleaved,&stride);
            for(int y=0;y<rgb.h;++y)std::memcpy(data+size_t(y)*stride,rgb.bytes.data()+size_t(y)*rgb.w*3,rgb.w*3);
            Ptr<heif_encoding_options,&heif_encoding_options_free> opts(heif_encoding_options_alloc(),heif_encoding_options_free);
            if(mode=="rotated")opts->image_orientation=heif_orientation_rotate_90_cw;
            heif_image_handle* img=nullptr;ok(heif_context_encode_image(c.get(),raw,enc,opts.get(),&img));
            handles.emplace_back(img,heif_image_handle_release);
        }
        ok(heif_context_set_primary_image(c.get(),handles[1].get()));
        if(mode!="static"&&mode!="rotated"){
            std::vector<std::string> fields;
            if(mode=="solar"||mode=="mixed")fields.push_back("solar");
            if(mode=="apr"||mode=="mixed")fields.push_back("apr");
            if(fields.empty()||mode=="mixed")fields.push_back("h24");
            // Emit one attribute, remaining fields as elements. Attach to a non-primary image.
            std::string x="<x:xmpmeta xmlns:x=\"adobe:ns:meta/\" xmlns:r=\"http://www.w3.org/1999/02/22-rdf-syntax-ns#\" xmlns:fruit=\"http://ns.apple.com/namespace/1.0/\"><r:RDF><r:Description";
            for(size_t i=0;i<fields.size();++i){auto &k=fields[i];
                auto b=mode=="bad-xmp"?"!not-base64!":payload(k,mode=="xml",mode=="bad-index",mode=="gallery");
                if(i==0)x+=" fruit:"+k+"=\""+b+"\">";
                else x+="<fruit:"+k+">"+b+"</fruit:"+k+">";
            }
            if(mode=="bad-conflict")x+="<fruit:h24>"+payload("h24",false,true,false)+"</fruit:h24>";
            x+="</r:Description></r:RDF></x:xmpmeta>";
            ok(heif_context_add_XMP_metadata(c.get(),handles[0].get(),x.data(),int(x.size())));
        }
        ok(heif_context_write_to_file(c.get(),argv[2]));
    }catch(const std::exception& e){std::cerr<<e.what()<<'\n';return 1;}
}
