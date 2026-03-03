#ifndef JPEG_HELPER_H
#define JPEG_HELPER_H

#include <jpeglib.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>

struct JpegWriter {
    jpeg_compress_struct cinfo;
    jpeg_error_mgr jerr;
    FILE* outfile;
    uint8_t* rgb_buffer;
    int quality;

    JpegWriter(int q = 95) : outfile(nullptr), rgb_buffer(nullptr), quality(q) {
        cinfo.err = jpeg_std_error(&jerr);
        jerr.error_exit = [](j_common_ptr cinfo) {
            char buffer[JMSG_LENGTH_MAX];
            (*cinfo->err->format_message)(cinfo, buffer);
            std::string msg(buffer);
            //throw std::runtime_error(msg);
            std::cout << msg << std::endl;
        };
        jpeg_create_compress(&cinfo);
    }

    ~JpegWriter() {
        if (outfile) fclose(outfile);
        if (rgb_buffer) delete[] rgb_buffer;
        jpeg_destroy_compress(&cinfo);
    }

    bool open(const char* filename, int width, int height, int channels = 3) {
        outfile = fopen(filename, "wb");
        if (!outfile) return false;

        jpeg_stdio_dest(&cinfo, outfile);

        cinfo.image_width = width;
        cinfo.image_height = height;
        cinfo.input_components = channels;
        cinfo.in_color_space = JCS_RGB;

        jpeg_set_defaults(&cinfo);
        jpeg_set_quality(&cinfo, quality, true);

        rgb_buffer = new uint8_t[width * height * 3];
        return true;
    }

    void write(uint8_t* image_data, int row_stride) {
        jpeg_start_compress(&cinfo, true);

        JSAMPROW row_pointer[1];
        while (cinfo.next_scanline < cinfo.image_height) {
            row_pointer[0] = &image_data[cinfo.next_scanline * row_stride];
            jpeg_write_scanlines(&cinfo, row_pointer, 1);
        }

        jpeg_finish_compress(&cinfo);
    }

    bool save(uint8_t* image_data, int width, int height, const char* filename) {
        if (!open(filename, width, height)) return false;

        uint8_t* src = image_data;
        if (cinfo.input_components == 3 && width * height * 3 == width * height * 3) {
            memcpy(rgb_buffer, image_data, width * height * 3);
            src = rgb_buffer;
        }

        write(src, width * 3);
        //fwrite(image_data, 300000, 1, outfile);
        fclose(outfile);
        outfile = nullptr;
        return true;
    }
};

#endif // JPEG_HELPER_H
