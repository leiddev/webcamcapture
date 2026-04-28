#ifndef VFW_CAPTURE_HEADER
#define VFW_CAPTURE_HEADER

#ifdef _WIN32

#include "webcam_interface.h"
#include "frame_queue.h"
#include <memory>
#include <windows.h>
#include <vfw.h>

class VFWCapture : public WebcamCaptureImpl {
public:
  explicit VFWCapture(const WebcamConfig& config = WebcamConfig());
  ~VFWCapture() override;

  bool open() override;
  bool isOpened() const override { return hwnd != nullptr; }
  void release() override;

  bool read(WebcamFrame& frame) override;
  bool grab() override;
  bool retrieve(WebcamFrame& frame) override;

  bool startCapture();
  void stopCapture();

  double get(int propId) const override;
  bool set(int propId, double value) override;

  bool setFormat(PixelFormat format);
  PixelFormat getFormat() const { return pixelFormat; }

  void printInfo() const override;

  static int getDeviceCount();
  static bool getDeviceInfo(int index, std::string& name, std::string& path);
  static std::vector<PixelFormat> getSupportedFormats(int deviceIndex);
  bool checkDeviceStatus();

private:
  HWND hwnd;
  CAPDRIVERCAPS driverCaps;
  CAPSTATUS status;
  bool isConnected;
  std::string deviceName;
  std::unique_ptr<FrameQueue<WebcamFrame>> frameQueue_;

  bool initCapture();
  void cleanup();
};

#endif // PLATFORM_WINDOWS
#endif // VFW_CAPTURE_HEADER
