#include "video_writer_factory.h"
#include "mp4_writer.h"
#include "mpegts_writer.h"
#include "aac_writer.h"

std::unique_ptr<VideoWriter> VideoWriterFactory::create(WriterFormat format) {
    switch (format) {
        case WriterFormat::MPEGTS:
            return std::make_unique<MpegTsWriter>();
        case WriterFormat::AAC:
            return std::make_unique<AacWriter>();
        case WriterFormat::MP4:
        default:
            return std::make_unique<Mp4Writer>();
    }
}
