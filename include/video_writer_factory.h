#ifndef VIDEO_WRITER_FACTORY_H
#define VIDEO_WRITER_FACTORY_H

#include <memory>
#include "video_writer.h"

enum class WriterFormat { MP4, MPEGTS, AAC };

class VideoWriterFactory {
public:
    static std::unique_ptr<VideoWriter> create(WriterFormat format);
};

#endif // VIDEO_WRITER_FACTORY_H
