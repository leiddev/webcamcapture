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

- **RTSP streaming mode (default)**
  - Start RTSP server, encode camera feed to H.264 and stream via RTSP.
- **JPEG capture mode**
  - No RTSP; capture JPEG snapshots only (manual or periodic).

### Controls (JPEG mode)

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

`webcam_capture` can be configured via command-line options (same as in main.cpp):

```bash
webcam_capture [options]
```

Common options:

- `--device <index>` - Camera device index (default: 0)
- `--jpeg` - Start in **JPEG capture mode** (default is RTSP mode)
- `--rtsp` - Start in **RTSP streaming mode** (default)
- `--port <port>` - RTSP server port (default: 8554)
- `--width <width>` - Video width (default: 1280)
- `--height <height>` - Video height (default: 720)
- `--fps <fps>` - Frame rate (default: 30)
- `--bitrate <bps>` - Video bitrate (default: 2000000, ~2 Mbps)
- `--no-osd` - **Disable OSD overlay** (default: enabled)
- `--help` - Show help

Examples:

```bash
# Default: RTSP mode, 1280x720@30fps, 2Mbps, port 8554, OSD enabled
webcam_capture

# RTSP mode at 1920x1080@25fps with OSD disabled
webcam_capture --rtsp --width 1920 --height 1080 --fps 25 --no-osd

# JPEG capture mode
webcam_capture --jpeg --device 1
```

### RTSP URL

```
rtsp://<server-ip>:8554/live
```

## Pipeline Flow

```
Webcam
    ↓ (capture)
FrameQueue
    ↓ (convert)
YUV Converter
    ↓ (convert)
FrameQueue
    ↓ (OSD)
OSD Renderer
    ↓ (render)
FrameQueue
    ↓ (encode)
H.264 Encoder
    ↓ (encode)
FrameQueue
    ↓ (stream)
RTSP Server
    ↓ (stream)
Network
```

## License

This project is for educational and personal use.
