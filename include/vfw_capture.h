#ifndef VFW_CAPTURE_HEADER
#define VFW_CAPTURE_HEADER

#ifdef PLATFORM_WINDOWS

#include "webcam_interface.h"
#include "frame_queue.h"
#include <memory>
#include <windows.h>
#include <vfw.h>

class VFWCapture : public WebcamCaptureImpl {
public:
  VFWCapture(int deviceIndex = 0, int width = 640, int height = 480);
  ~VFWCapture() override;

  bool open(int deviceIndex) override;
  bool isOpened() const override { return hwnd != nullptr; }
  void release() override;

  bool read(WebcamFrame& frame) override;
  bool grab() override;
  bool retrieve(WebcamFrame& frame) override;

  bool startCapture();
  void stopCapture();

  double get(int propId) const override;
  bool set(int propId, double value) override;

  void printInfo() const override;

  static int getDeviceCount();
  static bool getDeviceInfo(int index, std::string& name, std::string& path);

private:
  HWND hwnd;
  CAPDRIVERCAPS driverCaps;
  CAPSTATUS status;
  bool isConnected;
  std::string deviceName;
  std::unique_ptr<FrameQueue<WebcamFrame>> frameQueue_;

  bool initCapture(int deviceIndex);
  void cleanup();
};

#endif // PLATFORM_WINDOWS
#endif // VFW_CAPTURE_HEADER
