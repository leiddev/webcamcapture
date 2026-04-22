# Webcam Capture Program

A cross-platform webcam capture application with real-time video processing pipeline, RTSP streaming support, and CNN-based face detection.

## Features

- **Real-time webcam capture** - Windows (DirectShow + VFW) and Linux (V4L2) support
- **JPEG image capture** - Save snapshots manually or automatically
- **H.264 encoding** - Hardware-accelerated video encoding via Rockchip MPP (Linux) or x264 (cross-platform)
- **AAC audio encoding** - Real-time audio capture and encoding via ALSA (Linux) or WaveIn (Windows)
- **YUV color space conversion** - Fast I420 conversion using libyuv
- **RTSP streaming** - Built-in RTSP server for live video and audio streaming
- **MP4/MPEG-TS recording** - Save video and audio stream to MP4 or MPEG-TS file (with mp4v2)
- **Multi-threaded pipeline** - Optimized processing with separate capture, conversion, and encoding threads
- **No OpenCV dependency** - Lightweight implementation using native APIs
- **Face detection** - CNN-based face detection with bounding box overlay using libfacedetection

## Dependencies

- CMake 3.10+
- C++14 compatible compiler
- Windows: Visual Studio 2019+ with Windows SDK (DirectShow / VFW)
- Linux: V4L2 development libraries

All third-party dependencies are integrated in `3rdparty/` and built automatically via CMake ExternalProject:


| Library          | Purpose                                       |
| ---------------- | --------------------------------------------- |
| libjpeg-turbo    | JPEG encoding/decoding                        |
| libyuv           | YUV color space conversion                    |
| x264             | H.264 software encoding (cross-platform)      |
| rockchip-mpp     | H.264 hardware encoding (Linux/Rockchip only) |
| live555          | RTSP streaming server                         |
| freetype         | Font rendering for OSD text                   |
| libfacedetection | CNN-based face detection                      |
| mp4v2            | MP4 file recording                            |
| ALSA             | Audio capture (Linux)                         |
| fdk-aac          | AAC audio encoding                            |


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
# Install dependencies
sudo apt-get update
sudo apt-get install libomp-dev    # Required for libfacedetection OpenMP support
sudo apt-get install nasm          # Required for x264 assembly code building
sudo apt-get install libasound2-plugins    # Required for ALSA (pulse plugin)

# Build (rockchip-mpp hardware encoder is auto-built on Linux)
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


| Key | Action                     |
| --- | -------------------------- |
| `s` | Save current frame as JPEG |
| `q` | Quit program               |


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

- `--vfw` - Use VFW capture backend (default: DirectShow) (Windows only)
- `--device <index>` - Camera device index (default: 0)
- `--jpeg` - Start in **JPEG capture mode** (default is RTSP mode)
- `--rtsp` - Start in **RTSP streaming mode** (default)
- `--port <port>` - RTSP server port (default: 8554)
- `--width <width>` - Video width (default: 1280)
- `--height <height>` - Video height (default: 720)
- `--fps <fps>` - Frame rate (default: 30)
- `--bitrate <bps>` - Video bitrate (default: 2000000, ~2 Mbps)
- `--encoder <enc>` - Encoder type: `x264` (cross-platform, default) or `rockchip` (Linux, hardware-accelerated)
- `--no-osd` - **Disable OSD overlay** (default: enabled)
- `--detect` - **Enable face detection** with bounding box overlay (default: disabled)
- `--audio` - **Enable audio capture** (default: disabled)
- `--audio-device <idx>` - Audio device index: 0,1,2,... (default: auto)
- `--audio-sample-rate <hz>` - Audio sample rate (default: 16000)
- `--audio-channels <n>` - Audio channels: 1=mono, 2=stereo (default: 1)
- `--audio-bitrate <bps>` - Audio bitrate (default: 128000, FDK-AAC)
- `--record [file]` - **Enable recording**, optional specify output filename (default: `record_<timestamp>.<format>`)
- `--format <fmt>` - Recording format: `mp4` or `ts` (default: mp4)
- `--help` - Show help

Examples:

```bash
# Default: RTSP mode, 1280x720@30fps, 2Mbps, port 8554, OSD enabled, x264 encoder
webcam_capture

# RTSP mode at 1280x720@30fps with OSD disabled
webcam_capture --rtsp --width 1280 --height 720 --fps 30 --no-osd

# RTSP mode with audio capture (default: 16000Hz, mono, 128kbps FDK-AAC)
webcam_capture --audio

# RTSP mode with audio capture on specific device
webcam_capture --audio --audio-device 1

# RTSP mode with stereo audio at 16kHz and 128kbps
webcam_capture --audio --audio-sample-rate 16000 --audio-channels 2 --audio-bitrate 128000

# RTSP mode with Rockchip hardware encoder (Linux/Rockchip boards only)
webcam_capture --rtsp --encoder rockchip

# RTSP mode with Rockchip hardware encoder and MP4 recording
webcam_capture --rtsp --encoder rockchip --record output

# RTSP mode with MP4 recording (video only)
webcam_capture --rtsp --record output

# RTSP mode with audio and MP4 recording
webcam_capture --audio --record output

# RTSP mode with MPEG-TS recording
webcam_capture --rtsp --record output --format ts

# JPEG capture mode
webcam_capture --jpeg
```

### RTSP URL

```
rtsp://<server-ip>:8554/live
```

## Pipeline Flow

```
Webcam Capture
    ↓
FrameQueue
    ↓
YUV Converter
    ↓
FrameQueue
    ↓
Detector (optional)
    ↓
FrameQueue
    ↓
OSD Renderer (optional)
    ↓
FrameQueue
    ↓
H264Encoder (abstraction layer)
    ├─ X264Encoder         (x264, cross-platform)
    └─ RockchipEncoder     (Rockchip MPP, Linux/Rockchip boards)
    ↓
FrameQueue
    ↓
RTSP Server ←→ Video Writer (parallel)
    ↓              ↓
Network       MP4/TS File

```

## Audio Pipeline (parallel)
```
Audio Capture (ALSA/WaveIn)
    ↓
FrameQueue
    ↓
AACEncoder (FDK-AAC)
    ↓
FrameQueue
    ├─→ RTSP Server (audio stream)
    └─→ Video Writer (MP4/TS recording)
```

## DirectShow Backend (Windows)

On Windows, the capture backend uses **DirectShow** instead of the deprecated Sample Grabber filter. The architecture is built from scratch with two custom COM objects:

### FrameSinkFilter

A minimal DirectShow filter with a single input pin that implements:

- `IBaseFilter` — filter lifecycle (AddRef/Release, state transitions, graph management)
- `IEnumPins` — enumerates the single input pin
- `IPin` (input) — receives connection requests and media type negotiation
- `IMemInputPin` — receives video frames via `Receive()`

### Frame Flow

```
Camera Filter (Capture Device)
        ↓ (PIN_CATEGORY_CAPTURE)
FrameSinkFilter::FrameSinkInputPin::Receive()
        ↓
FrameQueue<WebcamFrame>
```

Frames arrive as compressed `IMediaSample` buffers (e.g. MJPG, YUY2) and are pushed directly into the `FrameQueue` without any intermediate copy through Sample Grabber callbacks.

### Format Support


| Format | GUID              | Notes                          |
| ------ | ----------------- | ------------------------------ |
| MJPG   | MEDIASUBTYPE_MJPG | Preferred for USB cameras      |
| YUY2   | MEDIASUBTYPE_YUY2 | Uncompressed, higher bandwidth |


### Fallback

If `ICaptureGraphBuilder2::RenderStream` fails to build the graph automatically, the code falls back to manual pin enumeration and `IGraphBuilder::Connect`.

## Troubleshooting

### ALSA: `Cannot open shared library libasound_module_conf_pulse.so`

When running the program on Linux, you may encounter the following error:

```
ALSA lib ...: Cannot open shared library libasound_module_conf_pulse.so
ALSA lib ...: Unknown PCM default
```

This occurs because the ALSA library used by the program cannot locate the PulseAudio plugin. Here are two solutions:

**Method 1: Set the plugin directory via environment variable (temporary)**

1. First, locate `libasound_module_conf_pulse.so` on your system:

```bash
find / -name libasound_module_conf_pulse.so 2>/dev/null
```

The output typically looks like:

```
/usr/lib/aarch64-linux-gnu/alsa-lib/libasound_module_conf_pulse.so
```

1. Run the program with the plugin directory specified:

```bash
ALSA_PLUGIN_DIR=/usr/lib/aarch64-linux-gnu/alsa-lib/ ./webcam_capture --device 1 --encoder rockchip --audio
```

**Method 2: Create symbolic links (permanent)**

If you prefer not to set the environment variable every time, create symbolic links pointing to the system's ALSA plugins:

```bash
sudo mkdir -p <build-dir>/3rdparty/alsa-lib-install/lib/alsa-lib/
sudo ln -s /usr/lib/aarch64-linux-gnu/alsa-lib/libasound_module_conf_pulse.so <build-dir>/3rdparty/alsa-lib-install/lib/alsa-lib/
sudo ln -s /usr/lib/aarch64-linux-gnu/alsa-lib/libasound_module_pcm_pulse.so <build-dir>/3rdparty/alsa-lib-install/lib/alsa-lib/
```

Replace `<build-dir>` with your actual build directory, e.g. `build` or `out/build/x64-Debug`.

## License

This project is for educational and personal use.