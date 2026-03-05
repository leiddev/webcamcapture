#ifndef V4L2_CAPTURE_HEADER
#define V4L2_CAPTURE_HEADER

#ifdef PLATFORM_LINUX

#include "webcam_interface.h"
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/videodev2.h>
#include <string>

class V4L2Capture : public WebcamCaptureImpl {
public:
  V4L2Capture(int deviceIndex = 0, int width = 640, int height = 480);
  ~V4L2Capture() override;

  bool open(int deviceIndex) override;
  bool isOpened() const override { return fd >= 0; }
  void release() override;

  bool read(WebcamFrame& frame) override;
  bool grab() override;
  bool retrieve(WebcamFrame& frame) override;

  double get(int propId) const override;
  bool set(int propId, double value) override;

  void printInfo() const override;

  static int getDeviceCount();
  static bool getDeviceInfo(int index, std::string& name, std::string& path);

private:
  static const int MAX_N_BUFFERS = 4;

  struct Buffer {
    void* start;
    size_t length;
    size_t bytesused;
  };

  int fd;
  Buffer buffers[MAX_N_BUFFERS];
  int n_buffers;
  int current_buffer_index;
  struct v4l2_buffer v4l2Buf;
  struct v4l2_format v4l2Format;
  bool isStreaming;
  std::string devicePath;

  bool initDevice(int deviceIndex);
  bool configureFormat(int width, int height);
  bool startStreaming();
  bool stopStreaming();
  int xioctl(int req, void* arg) const;
};

#endif // PLATFORM_LINUX
#endif // V4L2_CAPTURE_HEADER
