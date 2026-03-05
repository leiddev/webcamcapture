#ifdef PLATFORM_LINUX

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
#include "webcam_interface.h"
#include "v4l2_capture.h"

static bool g_isJpeg = false;
static long g_actualSize = 0;

static bool isJpegData(uint8_t* data, long size) {
    if (size < 2) return false;
    return data[0] == 0xFF && data[1] == 0xD8;
}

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

V4L2Capture::V4L2Capture(int deviceIndex, int width, int height)
    : WebcamCaptureImpl(width, height), fd(-1), n_buffers(0), current_buffer_index(-1), isStreaming(false) {
    memset(buffers, 0, sizeof(buffers));
    open(deviceIndex);
}

V4L2Capture::~V4L2Capture() {
    release();
}

bool V4L2Capture::open(int deviceIndex) {
    release();
    return initDevice(deviceIndex);
}

void V4L2Capture::release() {
    stopStreaming();

    for (int i = 0; i < n_buffers; ++i) {
        if (buffers[i].start && buffers[i].start != MAP_FAILED) {
            munmap(buffers[i].start, buffers[i].length);
            buffers[i].start = nullptr;
        }
    }
    n_buffers = 0;
    current_buffer_index = -1;

    if (fd >= 0) {
        close(fd);
        fd = -1;
    }
}

bool V4L2Capture::initDevice(int deviceIndex) {
    char devPath[32];
    snprintf(devPath, sizeof(devPath), "/dev/video%d", deviceIndex);

    fd = ::open(devPath, O_RDWR | O_NONBLOCK, 0);
    if (fd < 0) {
        std::cerr << "Cannot open device: " << devPath << std::endl;
        return false;
    }

    devicePath = devPath;

    struct v4l2_capability cap;
    if (xioctl(VIDIOC_QUERYCAP, &cap) < 0) {
        std::cerr << "VIDIOC_QUERYCAP failed" << std::endl;
        return false;
    }

    if (!(cap.capabilities & V4L2_CAP_VIDEO_CAPTURE)) {
        std::cerr << "Device does not support video capture" << std::endl;
        return false;
    }

    if (!(cap.capabilities & V4L2_CAP_STREAMING)) {
        std::cerr << "Device does not support streaming" << std::endl;
        return false;
    }

    memset(&v4l2Format, 0, sizeof(v4l2Format));
    v4l2Format.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;

    if (xioctl(VIDIOC_G_FMT, &v4l2Format) < 0) {
        std::cerr << "VIDIOC_G_FMT failed" << std::endl;
        return false;
    }

    configureFormat(width, height);

    struct v4l2_requestbuffers req;
    memset(&req, 0, sizeof(req));
    req.count = MAX_N_BUFFERS;
    req.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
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
        buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
        buf.memory = V4L2_MEMORY_MMAP;
        buf.index = i;

        if (xioctl(VIDIOC_QUERYBUF, &buf) < 0) {
            std::cerr << "VIDIOC_QUERYBUF failed for buffer " << i << std::endl;
            return false;
        }

        buffers[i].length = buf.length;
        buffers[i].bytesused = 0;
        buffers[i].start = mmap(nullptr, buf.length, PROT_READ | PROT_WRITE,
                               MAP_SHARED, fd, buf.m.offset);
        if (buffers[i].start == MAP_FAILED) {
            std::cerr << "mmap failed for buffer " << i << std::endl;
            buffers[i].start = nullptr;
            return false;
        }

        if (xioctl(VIDIOC_QBUF, &buf) < 0) {
            std::cerr << "VIDIOC_QBUF failed for buffer " << i << std::endl;
            return false;
        }
    }

    return true;
}

bool V4L2Capture::configureFormat(int w, int h) {
    memset(&v4l2Format, 0, sizeof(v4l2Format));
    v4l2Format.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    v4l2Format.fmt.pix.width = w;
    v4l2Format.fmt.pix.height = h;
    v4l2Format.fmt.pix.pixelformat = V4L2_PIX_FMT_MJPEG;
    v4l2Format.fmt.pix.field = V4L2_FIELD_NONE;

    if (xioctl(VIDIOC_S_FMT, &v4l2Format) < 0) {
        std::cerr << "VIDIOC_S_FMT failed" << std::endl;
        return false;
    }

    if (xioctl(VIDIOC_G_FMT, &v4l2Format) < 0) {
        return false;
    }

    width = v4l2Format.fmt.pix.width;
    height = v4l2Format.fmt.pix.height;
    return true;
}

bool V4L2Capture::startStreaming() {
    if (isStreaming) return true;

    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(VIDIOC_STREAMON, &type) < 0) {
        std::cerr << "VIDIOC_STREAMON failed" << std::endl;
        return false;
    }

    isStreaming = true;
    return true;
}

bool V4L2Capture::stopStreaming() {
    if (!isStreaming) return true;

    enum v4l2_buf_type type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    if (xioctl(VIDIOC_STREAMOFF, &type) < 0) {
        return false;
    }

    isStreaming = false;
    return true;
}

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

    struct v4l2_buffer buf;
    memset(&buf, 0, sizeof(buf));
    buf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    buf.memory = V4L2_MEMORY_MMAP;

    if (xioctl(VIDIOC_DQBUF, &buf) < 0) {
        if (errno != EAGAIN) {
            std::cerr << "VIDIOC_DQBUF failed" << std::endl;
        }
        return false;
    }

    if (buf.index >= n_buffers) {
        std::cerr << "buffer index out of bounds" << std::endl;
        return false;
    }

    current_buffer_index = buf.index;
    buffers[buf.index].bytesused = buf.bytesused;

    return true;
}

bool V4L2Capture::retrieve(WebcamFrame& frame) {
    if (fd < 0 || current_buffer_index < 0) return false;

    Buffer& buf = buffers[current_buffer_index];
    if (buf.bytesused == 0) return false;

    frame.data = new uint8_t[buf.bytesused];
    memcpy(frame.data, buf.start, buf.bytesused);
    frame.width = width;
    frame.height = height;
    frame.channels = 3;
    frame.isJpeg = isJpegData((uint8_t*)buf.start, buf.bytesused);
    frame.size = buf.bytesused;

    struct v4l2_buffer qbuf;
    memset(&qbuf, 0, sizeof(qbuf));
    qbuf.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
    qbuf.memory = V4L2_MEMORY_MMAP;
    qbuf.index = current_buffer_index;

    if (xioctl(VIDIOC_QBUF, &qbuf) < 0) {
        return false;
    }

    current_buffer_index = -1;
    return true;
}

bool V4L2Capture::read(WebcamFrame& frame) {
    if (fd < 0) return false;

    if (!grab()) return false;
    return retrieve(frame);
}

double V4L2Capture::get(int propId) const {
    if (fd < 0) return 0;

    switch (propId) {
        case CAP_PROP_FRAME_WIDTH:
            return width;
        case CAP_PROP_FRAME_HEIGHT:
            return height;
        case CAP_PROP_FPS: {
            struct v4l2_streamparm parm;
            memset(&parm, 0, sizeof(parm));
            parm.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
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

bool V4L2Capture::set(int propId, double value) {
    if (fd < 0) return false;

    switch (propId) {
        case CAP_PROP_FRAME_WIDTH:
            return configureFormat((int)value, height);
        case CAP_PROP_FRAME_HEIGHT:
            return configureFormat(width, (int)value);
        case CAP_PROP_FPS: {
            struct v4l2_streamparm parm;
            memset(&parm, 0, sizeof(parm));
            parm.type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
            parm.parm.capture.timeperframe.numerator = 1;
            parm.parm.capture.timeperframe.denominator = (int)value;
            return xioctl(VIDIOC_S_PARM, &parm) >= 0;
        }
        default:
            return false;
    }
}

void V4L2Capture::printInfo() const {
    std::cout << "V4L2 Camera Info:" << std::endl;
    std::cout << "  Device: " << devicePath << std::endl;
    std::cout << "  Resolution: " << width << "x" << height << std::endl;
    std::cout << "  Format: MJPG" << std::endl;
}

int V4L2Capture::getDeviceCount() {
    int count = 0;
    char devPath[32];

    for (int i = 0; i < 16; i++) {
        snprintf(devPath, sizeof(devPath), "/dev/video%d", i);
        int fd = ::open(devPath, O_RDONLY | O_NONBLOCK);
        if (fd >= 0) {
            struct v4l2_capability cap;
            if (ioctl(fd, VIDIOC_QUERYCAP, &cap) >= 0) {
                if (cap.capabilities & V4L2_CAP_VIDEO_CAPTURE) {
                    count++;
                }
            }
            close(fd);
        }
    }
    return count;
}

bool V4L2Capture::getDeviceInfo(int index, std::string& name, std::string& path) {
    int count = 0;
    char devPath[32];

    for (int i = 0; i < 16; i++) {
        snprintf(devPath, sizeof(devPath), "/dev/video%d", i);
        int fd = ::open(devPath, O_RDONLY | O_NONBLOCK);
        if (fd >= 0) {
            struct v4l2_capability cap;
            if (ioctl(fd, VIDIOC_QUERYCAP, &cap) >= 0) {
                if (cap.capabilities & V4L2_CAP_VIDEO_CAPTURE) {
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

#endif // PLATFORM_LINUX
