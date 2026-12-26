// SPDX-License-Identifier: BSD-3-Clause
#include "import.h"
#include "metadata.h"
#include <libheif/heif.h>
#include <openssl/evp.h>
#include <cstdio>
#include <jpeglib.h>
#include <algorithm>
#include <array>
#include <cerrno>
#include <csetjmp>
#include <cstring>
#include <fcntl.h>
#include <fstream>
#include <iomanip>
#include <locale>
#include <memory>
#include <set>
#include <sstream>
#include <stdexcept>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace cutefish::heic {
namespace fs=std::filesystem;
namespace {
constexpr size_t MiB=1024*1024;
constexpr int64_t framePixels=50000000,allPixels=900000000;
void require(bool b,const char*s){if(!b)throw std::runtime_error(s);}
void ok(heif_error e){if(e.code!=heif_error_Ok)throw std::runtime_error(std::string("libheif: ")+(e.message?e.message:"unknown error"));}
template<class T,auto F> using Owner=std::unique_ptr<T,decltype(F)>;
struct Fd {
    int fd; explicit Fd(int value):fd(value){require(fd>=0,"Cannot open local file");}
    Fd(const Fd&)=delete;
    ~Fd(){::close(fd);}
};
struct Stage {
    fs::path path;
    explicit Stage(fs::path root){
        std::string pattern=(root/".import-XXXXXX").string();
        require(::mkdtemp(pattern.data())!=nullptr,"Cannot create private staging directory");path=pattern;
    }
    ~Stage(){std::error_code ec;fs::remove_all(path,ec);}
};
struct Lock {
    Fd f;
    explicit Lock(const fs::path&p):f(::open(p.c_str(),O_CREAT|O_RDWR|O_CLOEXEC|O_NOFOLLOW|O_NONBLOCK,0600)){
        struct stat s{}; require(fstat(f.fd,&s)==0&&S_ISREG(s.st_mode)&&s.st_uid==getuid(),"Invalid publication lock");
        int rc;do{rc=flock(f.fd,LOCK_EX);}while(rc<0&&errno==EINTR);require(rc==0,"Cannot lock wallpaper store");
    }
};
std::vector<unsigned char> readSource(const fs::path& p){
    Fd f(::open(p.c_str(),O_RDONLY|O_CLOEXEC|O_NONBLOCK|O_NOFOLLOW));struct stat before{},after{};
    require(fstat(f.fd,&before)==0&&S_ISREG(before.st_mode)&&before.st_size>=16&&
            before.st_size<=off_t(512*MiB),"Expected a nonempty local HEIC up to 512 MiB");
    std::vector<unsigned char> bytes(static_cast<size_t>(before.st_size));size_t pos=0;
    while(pos<bytes.size()){
        auto n=::read(f.fd,bytes.data()+pos,std::min<size_t>(4*MiB,bytes.size()-pos));
        if(n<0&&errno==EINTR)continue;
        require(n>0,"Incomplete HEIC input");pos+=n;
    }
    require(fstat(f.fd,&after)==0&&after.st_size==before.st_size&&
            after.st_mtim.tv_sec==before.st_mtim.tv_sec&&after.st_mtim.tv_nsec==before.st_mtim.tv_nsec,
            "File changed during import");return bytes;
}
std::string id(const std::vector<unsigned char>& b){
    std::array<unsigned char,EVP_MAX_MD_SIZE> digest{};unsigned n=0;
    require(EVP_Digest(b.data(),b.size(),digest.data(),&n,EVP_sha256(),nullptr)==1&&n==32,"Cannot identify source");
    constexpr char hex[]="0123456789abcdef";std::string out;
    for(unsigned i=0;i<n;++i){out+=hex[digest[i]>>4];out+=hex[digest[i]&15];}return out;
}
std::string filename(int i){char n[24];std::snprintf(n,sizeof n,"still-%04d.jpg",i);return n;}
std::string title(const fs::path& p){
    // Strict UTF-8; discard control characters. For undecodable Unix names omit optional display field.
    auto s=p.filename().string();std::string out;
    for(size_t i=0;i<s.size();){
        size_t at=i;unsigned c=static_cast<unsigned char>(s[i++]);size_t extra=0;unsigned v=c;
        if(c>=128){if(c>=194&&c<=223){extra=1;v=c&31;}else if(c>=224&&c<=239){extra=2;v=c&15;}
            else if(c>=240&&c<=244){extra=3;v=c&7;}else return {};
            if(i+extra>s.size())return {};
            for(size_t j=0;j<extra;++j){unsigned z=static_cast<unsigned char>(s[i++]);if((z&192)!=128)return {};v=(v<<6)|(z&63);}
            if((extra==2&&v<2048)||(extra==3&&v<65536)||(v>=0xd800&&v<=0xdfff)||v>0x10ffff)return {};
        }
        if(v==92||v<32||(v>=127&&v<=159)||v==0x2028||v==0x2029||(v>=0x202a&&v<=0x202e)||(v>=0x2066&&v<=0x2069))continue;
        if(out.size()+i-at>255)break;
        out.append(s,at,i-at);
    }
    return out=="."||out==".." ? std::string{} : out;
}
std::string small(const fs::path &p,size_t n){
    if(!fs::is_regular_file(fs::symlink_status(p))||fs::file_size(p)>n)return {};
    std::ifstream file(p,std::ios::binary);std::string out(fs::file_size(p),'\0');
    return file.read(out.data(),out.size())?out:std::string{};
}
bool usable(const fs::path &dir,const std::string& key,int count){
    if(!fs::is_directory(fs::symlink_status(dir))||small(dir/".medusa-heic-v1",65)!=key+"\n")return false;
    if(small(dir/"asset.tsv",256*1024).rfind("MEDUSA_HEIC\t1\n",0)!=0)return false;
    for(int i=-1;i<count;++i){
        auto p=dir/(i<0?"cover.jpg":filename(i));
        if(!fs::is_regular_file(fs::symlink_status(p))||!fs::file_size(p))return false;
    }return true;
}
void write(const fs::path& p,const std::string& s){
    std::ofstream f(p,std::ios::binary);f.exceptions(std::ios::badbit|std::ios::failbit);f<<s;f.close();
}
struct JpegError {jpeg_error_mgr error;std::jmp_buf jump;};
void failJpeg(j_common_ptr c){auto *e=reinterpret_cast<JpegError*>(c->err);std::longjmp(e->jump,1);}
void jpeg(const fs::path& p,int w,int h,const uint8_t* plane,size_t stride,const std::vector<uint8_t>& icc){
    auto closeFile=[](FILE*file){std::fclose(file);};
    std::unique_ptr<FILE,decltype(closeFile)> f(std::fopen(p.c_str(),"wb"),closeFile);require(bool(f),"Cannot create still image");
    // State is allocated before setjmp; no C++ object is skipped by libjpeg's longjmp.
    auto c=std::make_unique<jpeg_compress_struct>();auto e=std::make_unique<JpegError>();
    c->err=jpeg_std_error(&e->error);e->error.error_exit=failJpeg;
    if(setjmp(e->jump)){jpeg_destroy_compress(c.get());throw std::runtime_error("Cannot encode JPEG frame");}
    jpeg_create_compress(c.get());jpeg_stdio_dest(c.get(),f.get());c->image_width=w;c->image_height=h;
    c->input_components=3;c->in_color_space=JCS_RGB;jpeg_set_defaults(c.get());
    jpeg_set_quality(c.get(),94,TRUE);jpeg_start_compress(c.get(),TRUE);
    if(!icc.empty())jpeg_write_icc_profile(c.get(),icc.data(),static_cast<unsigned>(icc.size()));
    while(c->next_scanline<c->image_height){auto *row=const_cast<JSAMPLE*>(plane+c->next_scanline*stride);
        jpeg_write_scanlines(c.get(),&row,1);}
    jpeg_finish_compress(c.get());jpeg_destroy_compress(c.get());
    require(std::fclose(f.release())==0,"Could not flush JPEG frame");
}
using Handle=Owner<heif_image_handle,&heif_image_handle_release>;
Handle getHandle(heif_context* c,heif_item_id id){
    heif_image_handle *raw=nullptr;ok(heif_context_get_image_handle(c,id,&raw));return Handle(raw,heif_image_handle_release);
}
int64_t pixels(int w,int h){
    require(w>0&&h>0&&w<=16384&&h<=16384&&int64_t(w)*h<=framePixels,"HEIC frame dimensions exceed import limit");
    return int64_t(w)*h;
}
void xmp(heif_image_handle* handle, Metadata& meta, std::set<heif_item_id>& seen,size_t& sum){
    int n=heif_image_handle_get_number_of_metadata_blocks(handle,nullptr);require(n>=0&&n<=256,"Too many metadata items");
    std::vector<heif_item_id> ids(n);
    if(n)require(heif_image_handle_get_list_of_metadata_block_IDs(handle,nullptr,ids.data(),n)==n,"Incomplete metadata list");
    for(auto i:ids){
        if(!seen.insert(i).second)continue;
        const char* mime=heif_image_handle_get_metadata_content_type(handle,i);
        if(!mime||std::strcmp(mime,"application/rdf+xml"))continue;
        size_t k=heif_image_handle_get_metadata_size(handle,i);
        require(k>0&&k<=2*MiB&&sum+k<=8*MiB,"Invalid XMP size");sum+=k;
        std::string data(k,'\0');ok(heif_image_handle_get_metadata(handle,i,data.data()));
        // Some writers store a C-style terminator after the XML packet.
        while(!data.empty()&&data.back()=='\0')data.pop_back();
        meta.addXmp(data);
    }
}
int64_t encode(heif_image_handle* h,const fs::path& path){
    Owner<heif_decoding_options,&heif_decoding_options_free> opt(heif_decoding_options_alloc(),heif_decoding_options_free);
    require(bool(opt),"Cannot allocate HEIC decode options");opt->ignore_transformations=0;opt->convert_hdr_to_8bit=1;
    heif_image* raw=nullptr;ok(heif_decode_image(h,&raw,heif_colorspace_RGB,heif_chroma_interleaved_RGB,opt.get()));
    Owner<heif_image,&heif_image_release> im(raw,heif_image_release);
    const int w=heif_image_get_width(raw,heif_channel_interleaved),height=heif_image_get_height(raw,heif_channel_interleaved);
    auto area=pixels(w,height);int stride=0;
    const uint8_t* plane=heif_image_get_plane_readonly(raw,heif_channel_interleaved,&stride);
    require(plane&&stride>=w*3&&heif_image_get_chroma_format(raw)==heif_chroma_interleaved_RGB,"Unexpected decoded pixel layout");
    size_t size=heif_image_handle_get_raw_color_profile_size(h);require(size<=4*MiB,"Oversized ICC profile");
    std::vector<uint8_t> icc(size);if(size)ok(heif_image_handle_get_raw_color_profile(h,icc.data()));
    jpeg(path,w,height,plane,size_t(stride),icc);return area;
}
}
fs::path importFile(const fs::path &input,const fs::path &dataHome){
    require(input.is_absolute()&&dataHome.is_absolute(),"Expected absolute local paths");
    auto bytes=readSource(input);
    bool heic=false;
    for(auto brand:{"heic","heix","hevc","hevx","heim","heis","hevm","hevs"})
        if(heif_read_main_brand(bytes.data(),int(bytes.size()))==heif_fourcc_to_brand(brand)||
           heif_has_compatible_brand(bytes.data(),int(bytes.size()),brand)==1){heic=true;break;}
    require(heic,"Not a HEIC image collection");
    auto key=id(bytes);
    Owner<heif_context,&heif_context_free> ctx(heif_context_alloc(),heif_context_free);require(bool(ctx),"Cannot allocate HEIC context");
    heif_context_set_max_decoding_threads(ctx.get(),2);
#if LIBHEIF_HAVE_VERSION(1,19,0)
    auto limits=heif_context_get_security_limits(ctx.get());
    limits->max_image_size_pixels=framePixels;
    limits->max_memory_block_size=256*MiB;
    limits->max_color_profile_size=4*MiB;
#if LIBHEIF_HAVE_VERSION(1,20,0)
    limits->max_total_memory=1200*MiB;
#endif
#else
    heif_context_set_maximum_image_size_limit(ctx.get(),16384);
#endif
    ok(heif_context_read_from_memory_without_copy(ctx.get(),bytes.data(),bytes.size(),nullptr));
    int count=heif_context_get_number_of_top_level_images(ctx.get());require(count>0&&count<=256,"Invalid top-level HEIC image count");
    std::vector<heif_item_id> ids(count);
    require(heif_context_get_list_of_top_level_image_IDs(ctx.get(),ids.data(),count)==count,"Incomplete top-level image list");
    heif_item_id primary{};ok(heif_context_get_primary_image_ID(ctx.get(),&primary));
    auto it=std::find(ids.begin(),ids.end(),primary);require(it!=ids.end(),"Missing HEIC primary image");
    int index=int(it-ids.begin());auto root=dataHome/"backgrounds/cutefish/user/medusa-heic";
    fs::create_directories(root.parent_path());
    require(::mkdir(root.c_str(),0700)==0||errno==EEXIST,"Cannot create managed wallpaper root");
    struct stat st{};require(lstat(root.c_str(),&st)==0&&S_ISDIR(st.st_mode)&&st.st_uid==getuid(),"Invalid managed wallpaper root");
    fs::path bundle=root/key,cover=bundle/"cover.jpg",lock=root/".publish.lock";

    Metadata metadata;std::set<heif_item_id> visited;size_t sum=0;int64_t area=0;
    for(auto i:ids){auto h=getHandle(ctx.get(),i);area+=pixels(heif_image_handle_get_width(h.get()),heif_image_handle_get_height(h.get()));
        require(area<=allPixels,"Image collection exceeds total pixel limit");xmp(h.get(),metadata,visited,sum);}
    auto records=metadata.records(count);
    // Compare the actual expected rules, not merely the marker, on reuse.
    std::string table="MEDUSA_HEIC\t1\n";
    for(int i=0;i<count;++i)table+="v\t"+std::to_string(i)+"\t"+filename(i)+"\n";
    table+="d\t"+std::to_string(index)+"\n";for(const auto&r:records)table+=r+"\n";
    require(table.size()<250*1024,"Oversized wallpaper table");
    auto complete=[&](){
        if(!usable(bundle,key,count))return false;
        auto existing=small(bundle/"asset.tsv",256*1024);
        if(existing.compare(0,table.size(),table))return false;
        auto suffix=existing.substr(table.size());
        return suffix.empty()||(suffix.rfind("n\t",0)==0&&suffix.size()<=258&&suffix.back()=='\n'&&
                                 suffix.find('\n')==suffix.size()-1);
    };
    { Lock hold(lock);if(complete())return cover; }
    Stage stage(root);auto pkg=stage.path/"bundle";fs::create_directory(pkg);fs::permissions(pkg,fs::perms::owner_all);
    area=0;for(int i=0;i<count;++i){auto h=getHandle(ctx.get(),ids[i]);area+=encode(h.get(),pkg/filename(i));
        require(area<=allPixels,"Decoded image collection exceeds total pixel limit");}
    auto label=title(input);if(!label.empty())table+="n\t"+label+"\n";
    write(pkg/"asset.tsv",table);write(pkg/".medusa-heic-v1",key+"\n");
    fs::copy_file(pkg/filename(index),pkg/"cover.jpg");

    Lock hold(lock);
    // The display name is deliberately excluded from deduplication.
    auto expected=table.find("\nn\t");if(expected!=std::string::npos)table.resize(expected+1);
    if(complete())return cover;
    auto old=stage.path/"old";bool retired=false;
    if(fs::symlink_status(bundle).type()!=fs::file_type::not_found){
        require(fs::is_directory(fs::symlink_status(bundle))&&small(bundle/".medusa-heic-v1",65)==key+"\n",
                "Refusing to replace unmanaged wallpaper");
        // Recover only a recognized bundle containing generated files.
        for(const auto& child:fs::directory_iterator(bundle)){
            auto n=child.path().filename().string();
            bool still=n.size()==14&&n.rfind("still-",0)==0&&n.substr(10)==".jpg"&&
                       n.substr(6,4).find_first_not_of("0123456789")==std::string::npos;
            require((still||n=="asset.tsv"||n=="cover.jpg"||n==".medusa-heic-v1")&&
                     fs::is_regular_file(child.symlink_status()),"Refusing to replace unrelated files");
        }
        fs::rename(bundle,old);retired=true;
    }
    try{fs::rename(pkg,bundle);}catch(...){if(retired)fs::rename(old,bundle);throw;}
    return cover;
}
}
