# Webcam Capture Program

A cross-platform webcam capture application with real-time video processing pipeline and RTSP streaming support.

## Features

- **Real-time webcam capture** - Windows (VFW) and Linux (V4L2) support
- **JPEG image capture** - Save snapshots manually or automatically
- **H.264 encoding** - Hardware-accelerated video encoding using x264
- **YUV color space conversion** - Fast I420 conversion using libyuv
- **RTSP streaming** - Built-in RTSP server for live video streaming
- **Multi-threaded pipeline** - Optimized processing with separate capture, conversion, and encoding threads
- **Zero-copy mode** - Optional zero-copy memory optimization for better performance
- **No OpenCV dependency** - Lightweight implementation using native APIs

## Dependencies

- CMake 3.10+
- C++14 compatible compiler
- Windows: Visual Studio 2019+ with Windows SDK (VFW)
- Linux: V4L2 development libraries

All third-party dependencies are integrated in `3rdparty/` and built automatically via CMake ExternalProject:

| Library | Purpose |
|---------|---------|
| libjpeg-turbo | JPEG encoding/decoding |
| libyuv | YUV color space conversion |
| x264 | H.264 video encoding |
| live555 | RTSP streaming server |
| freetype | Font rendering for OSD text |

## Building

### Windows

```bash
mkdir build
cd build
cmake .. -G "Visual Studio 17 2022" -A x64
cmake --build . --config Release
```

### Linux

```bash
mkdir build
cd build
cmake ..
make
```

## Usage

### Basic Modes

- **RTSP streaming mode（默认）**
  - 启动 RTSP 服务器，将摄像头画面编码为 H.264 并通过 RTSP 推流。
- **JPEG 抓拍模式**
  - 不启动 RTSP，仅抓拍 JPEG 图片（手动或定时）。

### Controls（JPEG 模式）

| Key | Action |
|-----|--------|
| `s` | Save current frame as JPEG |
| `q` | Quit program |

### Automatic Features

- Auto-capture: Saves image every 30 frames
- RTSP streaming: Available on configurable port (default 8554)

### Output Files

- Manual capture: `snapshot_<timestamp>.jpg`
- Auto capture: `auto_capture_<timestamp>.jpg`

### Program Arguments

`webcam_capture` 支持通过命令行参数进行配置，参数与 `main.cpp` 中的一致：

```bash
webcam_capture [options]
```

常用选项：

- `--device <index>`：摄像头设备索引（默认：`0`）
- `--jpeg`：启动为 **JPEG 抓拍模式**（默认是 RTSP 模式）
- `--rtsp`：启动为 **RTSP 推流模式**（默认）
- `--port <port>`：RTSP 服务器端口（默认：`8554`）
- `--width <width>`：视频宽度（默认：`1280`）
- `--height <height>`：视频高度（默认：`720`）
- `--fps <fps>`：帧率（默认：`30`）
- `--bitrate <bps>`：视频码率（默认：`2000000`，约 2 Mbps）
- `--no-osd`：**关闭 OSD 叠加**（默认开启 OSD）
- `--help`：显示帮助信息

示例：

```bash
# 默认：RTSP 模式，1280x720@30fps，2Mbps，端口 8554，启用 OSD
webcam_capture

# 以 1920x1080@25fps 且关闭 OSD 的 RTSP 模式
webcam_capture --rtsp --width 1920 --height 1080 --fps 25 --no-osd

# JPEG 抓拍模式
webcam_capture --jpeg --device 1

### RTSP URL

```
rtsp://<server-ip>:8554/live
```

## Architecture

```
camera/
├── CMakeLists.txt              # Main build configuration
├── main.cpp                    # Application entry point
├── 3rdparty/
│   ├── libjpeg.cmake          # libjpeg-turbo integration
│   ├── libyuv.cmake           # libyuv integration
│   ├── x264.cmake             # x264 integration
│   ├── live555.cmake           # live555 integration
│   ├── freetype.cmake          # freetype integration (OSD fonts)
│   ├── libjpeg/               # libjpeg-turbo source
│   ├── libyuv/                # libyuv source
│   ├── x264/                  # x264 source
│   ├── live555/               # live555 source
│   └── freetype/              # freetype source
├── include/
│   ├── webcam_interface.h     # Capture interface abstraction
│   ├── webcam_factory.h       # Factory for platform-specific capture
│   ├── vfw_capture.h          # Windows VFW implementation
│   ├── v4l2_capture.h         # Linux V4L2 implementation
│   ├── jpeg_helper.h          # JPEG encoding utilities
│   ├── pipeline.h             # Video processing pipeline
│   ├── frame_queue.h          # Thread-safe frame queue
│   ├── yuv_converter.h        # YUV conversion
│   ├── h264_encoder.h          # H.264 encoding
│   └── rtsp_server.h           # RTSP streaming server
└── src/
    ├── webcam_interface.cpp
    ├── webcam_factory.cpp
    ├── vfw_capture.cpp         # Windows VFW implementation
    ├── v4l2_capture.cpp        # Linux V4L2 implementation
    ├── pipeline.cpp            # Pipeline implementation
    ├── yuv_converter.cpp
    ├── h264_encoder.cpp
    └── rtsp_server.cpp         # RTSP server implementation
```

## Pipeline Flow

```
Webcam → FrameQueue → YUV Converter → FrameQueue → OSD Renderer → FrameQueue → H.264 Encoder → FrameQueue → RTSP Server → Network
         (capture)              (convert)               (OSD)                 (encode)              (stream)
```

## License

This project is for educational and personal use.
