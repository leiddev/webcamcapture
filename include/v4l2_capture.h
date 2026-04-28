#ifndef V4L2_CAPTURE_HEADER
#define V4L2_CAPTURE_HEADER

#ifdef __unix__

#include "webcam_interface.h"
#include <fcntl.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/videodev2.h>
#include <string>
#include <vector>

class V4L2Capture : public WebcamCaptureImpl {
public:
  explicit V4L2Capture(const WebcamConfig& config = WebcamConfig());
  ~V4L2Capture() override;

  bool open() override;
  bool isOpened() const override { return fd >= 0; }
  void release() override;

  bool read(WebcamFrame& frame) override;
  bool grab() override;
  bool retrieve(WebcamFrame& frame) override;

  double get(int propId) const override;
  bool set(int propId, double value) override;

  bool setFormat(PixelFormat format);
  PixelFormat getFormat() const { return pixelFormat; }

  bool checkDeviceStatus();

  void printInfo() const override;

  static int getDeviceCount();
  static bool getDeviceInfo(int index, std::string& name, std::string& path);
  static std::vector<PixelFormat> getSupportedFormats(int deviceIndex);

private:
  static const int MAX_N_BUFFERS = 4;
  static const int MAX_PLANES = 3;

  struct Buffer {
    void* start[MAX_PLANES];
    size_t length[MAX_PLANES];
    size_t bytesused;
    int num_planes;
    long long int timestampUs;
  };

  int fd;
  Buffer buffers[MAX_N_BUFFERS];
  int n_buffers;
  int current_buffer_index;
  struct v4l2_buffer v4l2Buf;
  struct v4l2_format v4l2Format;
  bool isStreaming;
  bool isDeviceError;
  std::string devicePath;
  bool useMplane;

  bool initDevice();
  bool configureFormat(int width, int height, PixelFormat format);
  bool startStreaming();
  bool stopStreaming();
  int xioctl(int req, void* arg) const;

  bool setupBuffers();
  void cleanupBuffers();
};

#endif // PLATFORM_LINUX
#endif // V4L2_CAPTURE_HEADER
