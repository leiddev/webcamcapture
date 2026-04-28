#ifdef __unix__

// Linux V4L2 (Video4Linux2) capture backend implementation
// Provides video capture via /dev/videoX devices using memory mapping

#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/time.h>
#include <sys/poll.h>
#include <time.h>
#include <linux/videodev2.h>
#include <errno.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <iostream>
#include <string>
#include <vector>
#include <algorithm>
#include <chrono>
#include "webcam_interface.h"
#include "v4l2_capture.h"

static std::chrono::steady_clock::time_point g_startTimestamp;

// Convert PixelFormat enum to V4L2 fourcc pixel format
static uint32_t pixelFormatToV4L2(PixelFormat fmt) {
    switch (fmt) {
        case PixelFormat::MJPG: return V4L2_PIX_FMT_MJPEG;
        case PixelFormat::YUYV: return V4L2_PIX_FMT_YUYV;
        case PixelFormat::NV12: return V4L2_PIX_FMT_NV12;
        case PixelFormat::NV21: return V4L2_PIX_FMT_NV21;
        case PixelFormat::H264: return V4L2_PIX_FMT_H264;
        case PixelFormat::I420: return V4L2_PIX_FMT_YVU420;
        default: return V4L2_PIX_FMT_MJPEG;
    }
}

// Convert V4L2 fourcc pixel format to PixelFormat enum
static PixelFormat v4l2ToPixelFormat(uint32_t v4l2Fmt) {
    switch (v4l2Fmt) {
        case V4L2_PIX_FMT_MJPEG: return PixelFormat::MJPG;
        case V4L2_PIX_FMT_JPEG: return PixelFormat::MJPG;
        case V4L2_PIX_FMT_YUYV: return PixelFormat::YUYV;
        case V4L2_PIX_FMT_UYVY: return PixelFormat::YUYV;
        case V4L2_PIX_FMT_NV12: return PixelFormat::NV12;
        case V4L2_PIX_FMT_NV21: return PixelFormat::NV21;
        case V4L2_PIX_FMT_H264: return PixelFormat::H264;
        case V4L2_PIX_FMT_YVU420: return PixelFormat::I420;
        default: return PixelFormat::UNKNOWN;
    }
}

// Convert PixelFormat enum to human-readable string
static const char* pixelFormatToString(PixelFormat fmt) {
    switch (fmt) {
        case PixelFormat::MJPG: return "MJPG";
        case PixelFormat::YUYV: return "YUYV";
        case PixelFormat::NV12: return "NV12";
        case PixelFormat::NV21: return "NV21";
        case PixelFormat::H264: return "H264";
        case PixelFormat::I420: return "I420";
        default: return "UNKNOWN";
    }
}

// Check if data buffer contains JPEG magic bytes (FF D8)
static bool isJpegData(uint8_t* data, long size) {
    if (size < 2) return false;
    return data[0] == 0xFF && data[1] == 0xD8;
}

// xioctl: Wrapper for ioctl with retry on EINTR/EAGAIN
// Retries with exponential backoff to handle interrupted system calls
int V4L2Capture::xioctl(int req, void* arg) const {
    struct timespec poll_time;
    int ret;

    while ((ret = ioctl(fd, req, arg))) {
        if (ret == -1 && (EINTR != errno && EAGAIN != errno)) {
            break;
        }
        poll_time.tv_sec = 0;
        poll_time.tv_nsec = 10000000;
        nanosleep(&poll_time, NULL);
    }
    return ret;
}

// ---------------------------------------------------------------------------
// V4L2Capture implementation
// ---------------------------------------------------------------------------

// Constructor: Initialize capture device and open device
V4L2Capture::V4L2Capture(const WebcamConfig& config)
    : WebcamCaptureImpl(config), fd(-1), n_buffers(0), current_buffer_index(-1),
      isStreaming(false), useMplane(false), isDeviceError(false) {
    memset(buffers, 0, sizeof(buffers));
    open();
}

// Destructor: Release all resources
V4L2Capture::~V4L2Capture() {
    release();
}

// open: Reinitialize capture device with current settings
bool V4L2Capture::open() {
    release();
    return initDevice();
}

// release: Stop streaming, cleanup buffers, and close device file descriptor
void V4L2Capture::release() {
    stopStreaming();
    cleanupBuffers();

    if (fd >= 0) {
        close(fd);
        fd = -1;
    }
}

// cleanupBuffers: Unmap all memory-mapped buffers and reset buffer state
void V4L2Capture::cleanupBuffers() {
    for (int i = 0; i < n_buffers; ++i) {
        for (int p = 0; p < MAX_PLANES; ++p) {
            if (buffers[i].start[p] && buffers[i].start[p] != MAP_FAILED) {
                munmap(buffers[i].start[p], buffers[i].length[p]);
                buffers[i].start[p] = nullptr;
            }
        }
    }
    n_buffers = 0;
    current_buffer_index = -1;
}

// initDevice: Open V4L2 device and configure capture parameters
// Steps: open device -> query capabilities -> set format -> setup buffers
bool V4L2Capture::initDevice() {
    char devPath[32];
    snprintf(devPath, sizeof(devPath), "/dev/video%d", deviceIndex);

    fd = ::open(devPath, O_RDWR | O_NONBLOCK, 0);
    if (fd < 0) {
        std::cerr << "Cannot open device: " << devPath << std::endl;
        return false;
    }

    devicePath = devPath;
    isDeviceError = false;

    struct v4l2_capability cap;
    if (xioctl(VIDIOC_QUERYCAP, &cap) < 0) {
        std::cerr << "VIDIOC_QUERYCAP failed" << std::endl;
        return false;
    }

    if (!(cap.capabilities & V4L2_CAP_VIDEO_CAPTURE) && !(cap.capabilities & V4L2_CAP_VIDEO_CAPTURE_MPLANE)) {
        std::cerr << "Device does not support video capture" << std::endl;
        return false;
    }

    if (!(cap.capabilities & V4L2_CAP_STREAMING)) {
        std::cerr << "Device does not support streaming" << std::endl;
        return false;
    }

    useMplane = (cap.capabilities & V4L2_CAP_VIDEO_CAPTURE_MPLANE) != 0;

    if (!configureFormat(width, height, pixelFormat)) {
        return false;
    }

    if (!set(CAP_PROP_FPS, fps)) {
        std::cerr << "Failed to set FPS to " << fps << std::endl;
    }

    return setupBuffers();
}

// configureFormat: Set video capture format (resolution and pixel format)
// Queries device to verify format support and updates width/height/pixelFormat
bool V4L2Capture::configureFormat(int w, int h, PixelFormat format) {
    uint32_t v4l2FormatType = useMplane ? V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE : V4L2_BUF_TYPE_VIDEO_CAPTURE;

    memset(&v4l2Format, 0, sizeof(v4l2Format));
    v4l2Format.type = v4l2FormatType;

    if (useMplane) {
        v4l2Format.fmt.pix_mp.width = w;
        v4l2Format.fmt.pix_mp.height = h;
        v4l2Format.fmt.pix_mp.pixelformat = pixelFormatToV4L2(format);
        v4l2Format.fmt.pix_mp.field = V4L2_FIELD_NONE;
    } else {
        v4l2Format.fmt.pix.width = w;
        v4l2Format.fmt.pix.height = h;
        v4l2Format.fmt.pix.pixelformat = pixelFormatToV4L2(format);
        v4l2Format.fmt.pix.field = V4L2_FIELD_NONE;
    }

    if (xioctl(VIDIOC_S_FMT, &v4l2Format) < 0) {
        std::cerr << "VIDIOC_S_FMT failed" << std::endl;
        return false;
    }

    if (xioctl(VIDIOC_G_FMT, &v4l2Format) < 0) {
        return false;
    }

    if (useMplane) {
        width = v4l2Format.fmt.pix_mp.width;
        height = v4l2Format.fmt.pix_mp.height;
        pixelFormat = v4l2ToPixelFormat(v4l2Format.fmt.pix_mp.pixelformat);
    } else {
        width = v4l2Format.fmt.pix.width;
        height = v4l2Format.fmt.pix.height;
        pixelFormat = v4l2ToPixelFormat(v4l2Format.fmt.pix.pixelformat);
    }
    return true;
}

// startStreaming: Start video capture by issuing VIDIOC_STREAMON
bool V4L2Capture::startStreaming() {
    if (isStreaming) return true;

    enum v4l2_buf_type type = useMplane ? V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE : V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(VIDIOC_STREAMON, &type) < 0) {
        std::cerr << "VIDIOC_STREAMON failed" << std::endl;
        isDeviceError = true;
        return false;
    }

    isStreaming = true;
    return true;
}

// stopStreaming: Stop video capture by issuing VIDIOC_STREAMOFF
bool V4L2Capture::stopStreaming() {
    if (!isStreaming) return true;

    enum v4l2_buf_type type = useMplane ? V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE : V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(VIDIOC_STREAMOFF, &type) < 0) {
        return false;
    }

    isStreaming = false;
    return true;
}

// setupBuffers: Request and mmap buffers for streaming capture
// Allocates MAX_N_BUFFERS buffers using V4L2_MEMORY_MMAP
bool V4L2Capture::setupBuffers() {
    cleanupBuffers();

    uint32_t bufType = useMplane ? V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE : V4L2_BUF_TYPE_VIDEO_CAPTURE;

    struct v4l2_requestbuffers req;
    memset(&req, 0, sizeof(req));
    req.count = MAX_N_BUFFERS;
    req.type = bufType;
    req.memory = V4L2_MEMORY_MMAP;

    if (xioctl(VIDIOC_REQBUFS, &req) < 0) {
        std::cerr << "VIDIOC_REQBUFS failed" << std::endl;
        return false;
    }

    if (req.count < 2) {
        std::cerr << "Insufficient buffer memory! Buffer count: " << req.count << std::endl;
        return false;
    }

    n_buffers = req.count;

    for (int i = 0; i < n_buffers; ++i) {
        struct v4l2_buffer buf;
        memset(&buf, 0, sizeof(buf));
        buf.type = bufType;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = i;

        if (useMplane) {
            buf.length = MAX_PLANES;
            buf.m.planes = new struct v4l2_plane[MAX_PLANES];
            memset(buf.m.planes, 0, sizeof(struct v4l2_plane) * MAX_PLANES);
        }

        if (xioctl(VIDIOC_QUERYBUF, &buf) < 0) {
            std::cerr << "VIDIOC_QUERYBUF failed for buffer " << i << std::endl;
            if (useMplane) delete[] buf.m.planes;
            return false;
        }

        if (useMplane) {
            int numPlanes = v4l2Format.fmt.pix_mp.num_planes;
            if (numPlanes == 0) numPlanes = 1;
            buffers[i].num_planes = numPlanes;
            for (int p = 0; p < numPlanes; ++p) {
                buffers[i].length[p] = buf.m.planes[p].length;
                buffers[i].start[p] = mmap(nullptr, buf.m.planes[p].length,
                                           PROT_READ | PROT_WRITE, MAP_SHARED,
                                           fd, buf.m.planes[p].m.mem_offset);
                if (buffers[i].start[p] == MAP_FAILED) {
                    std::cerr << "mmap failed for buffer " << i << " plane " << p << std::endl;
                    buffers[i].start[p] = nullptr;
                    if (useMplane) delete[] buf.m.planes;
                    return false;
                }
            }
            buffers[i].bytesused = 0;
        } else {
            buffers[i].num_planes = 1;
            buffers[i].length[0] = buf.length;
            buffers[i].bytesused = 0;
            buffers[i].start[0] = mmap(nullptr, buf.length, PROT_READ | PROT_WRITE,
                                       MAP_SHARED, fd, buf.m.offset);
            if (buffers[i].start[0] == MAP_FAILED) {
                std::cerr << "mmap failed for buffer " << i << std::endl;
                buffers[i].start[0] = nullptr;
                return false;
            }
        }

        if (xioctl(VIDIOC_QBUF, &buf) < 0) {
            std::cerr << "VIDIOC_QBUF failed for buffer " << i << std::endl;
            if (useMplane) delete[] buf.m.planes;
            return false;
        }

        if (useMplane) delete[] buf.m.planes;
    }

    // Record the start time
    g_startTimestamp = std::chrono::steady_clock::now();

    return true;
}

// grab: Dequeue next frame from capture device (with 2s timeout)
// Uses poll() to wait for frame availability, then VIDIOC_DQBUF to dequeue
bool V4L2Capture::grab() {
    if (fd < 0) return false;

    if (!isStreaming) {
        if (!startStreaming()) return false;
    }

    struct pollfd poll_fds[1];
    poll_fds[0].fd = fd;
    poll_fds[0].events = POLLIN;

    int ret = poll(poll_fds, 1, 2000);
    if (ret < 0) {
        std::cerr << "poll() failed" << std::endl;
        return false;
    }

    if (ret == 0) {
        std::cerr << "poll() timeout" << std::endl;
        return false;
    }

    if (poll_fds[0].revents & (POLLERR | POLLHUP)) {
        std::cerr << "V4L2: Device lost (poll error/hup)" << std::endl;
        isStreaming = false;
        isDeviceError = true;
        return false;
    }

    struct v4l2_buffer buf;
    memset(&buf, 0, sizeof(buf));
    buf.type = useMplane ? V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE : V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;

    if (useMplane) {
        buf.length = MAX_PLANES;
        buf.m.planes = new struct v4l2_plane[MAX_PLANES];
        memset(buf.m.planes, 0, sizeof(struct v4l2_plane) * MAX_PLANES);
    }

    if (xioctl(VIDIOC_DQBUF, &buf) < 0) {
        if (errno == EIO) {
            std::cerr << "V4L2: I/O error (device disconnected)" << std::endl;
            isStreaming = false;
            isDeviceError = true;
            if (useMplane) delete[] buf.m.planes;
            return false;
        }
        if (errno != EAGAIN) {
            std::cerr << "VIDIOC_DQBUF failed" << std::endl;
        }
        if (useMplane) delete[] buf.m.planes;
        return false;
    }

    if (buf.index >= n_buffers) {
        std::cerr << "buffer index out of bounds" << std::endl;
        if (useMplane) delete[] buf.m.planes;
        return false;
    }

    current_buffer_index = buf.index;
    if (useMplane) {
        buffers[buf.index].bytesused = buf.m.planes[0].bytesused;
    } else {
        buffers[buf.index].bytesused = buf.bytesused;
    }

    // Capture monotonic timestamp using steady_clock
    auto currentTimestamp = std::chrono::steady_clock::now();
    auto timestampUs = std::chrono::duration_cast<std::chrono::microseconds>(currentTimestamp - g_startTimestamp);
    buffers[buf.index].timestampUs = timestampUs.count();

    if (useMplane) delete[] buf.m.planes;
    return true;
}

// retrieve: Copy dequeued frame data into WebcamFrame and requeue buffer
bool V4L2Capture::retrieve(WebcamFrame& frame) {
    if (fd < 0 || current_buffer_index < 0) return false;

    Buffer& buf = buffers[current_buffer_index];
    if (buf.bytesused == 0) return false;

    frame.data = new uint8_t[buf.bytesused];
    memcpy(frame.data, buf.start[0], buf.bytesused);
    frame.width = width;
    frame.height = height;
    frame.channels = 3;
    frame.isJpeg = isJpegData((uint8_t*)buf.start[0], buf.bytesused);
    frame.size = buf.bytesused;
    frame.timestampUs = buf.timestampUs;

    struct v4l2_buffer qbuf;
    memset(&qbuf, 0, sizeof(qbuf));
    qbuf.type = useMplane ? V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE : V4L2_BUF_TYPE_VIDEO_CAPTURE;
    qbuf.memory = V4L2_MEMORY_MMAP;
    qbuf.index = current_buffer_index;

    if (useMplane) {
        qbuf.length = MAX_PLANES;
        qbuf.m.planes = new struct v4l2_plane[MAX_PLANES];
        memset(qbuf.m.planes, 0, sizeof(struct v4l2_plane) * MAX_PLANES);
    }

    if (xioctl(VIDIOC_QBUF, &qbuf) < 0) {
        if (useMplane) delete[] qbuf.m.planes;
        return false;
    }

    if (useMplane) delete[] qbuf.m.planes;
    current_buffer_index = -1;
    return true;
}

// read: Blocking read of single frame (grab + retrieve)
bool V4L2Capture::read(WebcamFrame& frame) {
    if (fd < 0) return false;

    if (!grab()) return false;
    return retrieve(frame);
}

// get: Get capture property value (width, height, fps, format)
double V4L2Capture::get(int propId) const {
    if (fd < 0) return 0;

    switch (propId) {
        case CAP_PROP_FRAME_WIDTH:
            return width;
        case CAP_PROP_FRAME_HEIGHT:
            return height;
        case CAP_PROP_FORMAT:
            return static_cast<int>(pixelFormat);
        case CAP_PROP_FPS: {
            struct v4l2_streamparm parm;
            memset(&parm, 0, sizeof(parm));
            parm.type = useMplane ? V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE : V4L2_BUF_TYPE_VIDEO_CAPTURE;
            if (xioctl(VIDIOC_G_PARM, &parm) >= 0) {
                if (parm.parm.capture.timeperframe.numerator > 0) {
                    return (double)parm.parm.capture.timeperframe.denominator /
                           parm.parm.capture.timeperframe.numerator;
                }
            }
            return fps;
        }
        default:
            return 0;
    }
}

// set: Set capture property value (width, height, format, fps)
bool V4L2Capture::set(int propId, double value) {
    if (fd < 0) return false;

    switch (propId) {
        case CAP_PROP_FRAME_WIDTH:
            return configureFormat((int)value, height, pixelFormat);
        case CAP_PROP_FRAME_HEIGHT:
            return configureFormat(width, (int)value, pixelFormat);
        case CAP_PROP_FORMAT:
            return setFormat(static_cast<PixelFormat>((int)value));
        case CAP_PROP_FPS: {
            struct v4l2_streamparm parm;
            memset(&parm, 0, sizeof(parm));
            parm.type = useMplane ? V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE : V4L2_BUF_TYPE_VIDEO_CAPTURE;
            parm.parm.capture.timeperframe.numerator = 1;
            parm.parm.capture.timeperframe.denominator = (int)value;
            return xioctl(VIDIOC_S_PARM, &parm) >= 0;
        }
        default:
            return false;
    }
}

// setFormat: Change pixel format (reconfigures device and buffers)
// Stops streaming, changes format, and restarts buffer allocation
bool V4L2Capture::setFormat(PixelFormat format) {
    if (fd < 0) return false;

    stopStreaming();
    cleanupBuffers();

    if (!configureFormat(width, height, format)) {
        return false;
    }

    return setupBuffers();
}

// printInfo: Print camera information to stdout
void V4L2Capture::printInfo() const {
    std::cout << "V4L2 Camera Info:" << std::endl;
    std::cout << "  Device: " << devicePath << std::endl;
    std::cout << "  Resolution: " << width << "x" << height << std::endl;
    std::cout << "  Format: " << pixelFormatToString(pixelFormat) << std::endl;
    std::cout << "  FPS: " << fps << std::endl;
    std::cout << "  Mode: " << (useMplane ? "MPLANE" : "PLANE") << std::endl;
    std::cout << "  Supported formats: " << std::endl;
    std::vector<PixelFormat> formats = getSupportedFormats(deviceIndex);
    for (const auto& format : formats) {
        std::cout << "    " << pixelFormatToString(format) << std::endl;
    }
}

// getDeviceCount: Get total number of available V4L2 capture devices
int V4L2Capture::getDeviceCount() {
    int count = 0;
    char devPath[32];

    for (int i = 0; i < 16; i++) {
        snprintf(devPath, sizeof(devPath), "/dev/video%d", i);
        int fd = ::open(devPath, O_RDONLY | O_NONBLOCK);
        if (fd >= 0) {
            struct v4l2_capability cap;
            if (ioctl(fd, VIDIOC_QUERYCAP, &cap) >= 0) {
                if (cap.capabilities & V4L2_CAP_VIDEO_CAPTURE || cap.capabilities & V4L2_CAP_VIDEO_CAPTURE_MPLANE) {
                    count++;
                }
            }
            close(fd);
        }
    }
    return count;
}

// getDeviceInfo: Get device name and path by index
bool V4L2Capture::getDeviceInfo(int index, std::string& name, std::string& path) {
    int count = 0;
    char devPath[32];

    for (int i = 0; i < 16; i++) {
        snprintf(devPath, sizeof(devPath), "/dev/video%d", i);
        int fd = ::open(devPath, O_RDONLY | O_NONBLOCK);
        if (fd >= 0) {
            struct v4l2_capability cap;
            if (ioctl(fd, VIDIOC_QUERYCAP, &cap) >= 0) {
                if (cap.capabilities & V4L2_CAP_VIDEO_CAPTURE || cap.capabilities & V4L2_CAP_VIDEO_CAPTURE_MPLANE) {
                    if (count == index) {
                        name = (const char*)cap.card;
                        path = devPath;
                        close(fd);
                        return true;
                    }
                    count++;
                }
            }
            close(fd);
        }
    }
    return false;
}

// getSupportedFormats: Enumerate supported pixel formats for specified device
std::vector<PixelFormat> V4L2Capture::getSupportedFormats(int deviceIndex) {
    std::vector<PixelFormat> formats;
    char devPath[32];
    snprintf(devPath, sizeof(devPath), "/dev/video%d", deviceIndex);

    int fd = ::open(devPath, O_RDONLY | O_NONBLOCK);
    if (fd < 0) {
        return formats;
    }

    struct v4l2_fmtdesc fmtdesc;
    memset(&fmtdesc, 0, sizeof(fmtdesc));
    fmtdesc.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

    while (ioctl(fd, VIDIOC_ENUM_FMT, &fmtdesc) >= 0) {
        PixelFormat fmt = v4l2ToPixelFormat(fmtdesc.pixelformat);
        formats.push_back(fmt);
        fmtdesc.index++;
    }

    fmtdesc.type = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
    fmtdesc.index = 0;
    while (ioctl(fd, VIDIOC_ENUM_FMT, &fmtdesc) >= 0) {
        PixelFormat fmt = v4l2ToPixelFormat(fmtdesc.pixelformat);
        bool found = false;
        for (const auto& f : formats) {
          if (f == fmt) {
            found = true;
            break;
          }
        }
        if (!found) {
          formats.push_back(fmt);
        }
        fmtdesc.index++;
    }

    close(fd);
    return formats;
}

bool V4L2Capture::checkDeviceStatus() {
    return !isDeviceError;
}

#endif // PLATFORM_LINUX
