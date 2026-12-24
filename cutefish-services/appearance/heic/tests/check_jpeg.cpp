// SPDX-License-Identifier: BSD-3-Clause
#include <cstdio>
#include <jpeglib.h>
#include <algorithm>
#include <cstdlib>
#include <vector>
int main(int argc,char** argv){
    if(argc!=5)return 2;
    FILE* f=std::fopen(argv[1],"rb");if(!f)return 1;
    jpeg_decompress_struct d{};jpeg_error_mgr e{};d.err=jpeg_std_error(&e);
    jpeg_create_decompress(&d);jpeg_stdio_src(&d,f);jpeg_read_header(&d,TRUE);d.out_color_space=JCS_RGB;jpeg_start_decompress(&d);
    bool ok=d.output_width==static_cast<unsigned>(std::atoi(argv[2]))&&d.output_height==static_cast<unsigned>(std::atoi(argv[3]));
    std::vector<unsigned char> row(d.output_width*3);int channel=std::atoi(argv[4]);if(channel<0||channel>2)return 2;
    while(d.output_scanline<d.output_height){auto p=row.data();jpeg_read_scanlines(&d,&p,1);auto pixel=&row[d.output_width/2*3];
        ok=ok&&pixel[channel]>180&&pixel[(channel+1)%3]<80&&pixel[(channel+2)%3]<80;}
    jpeg_finish_decompress(&d);jpeg_destroy_decompress(&d);std::fclose(f);return ok?0:1;
}
