#ifndef DIRECTSHOW_CAPTURE_HEADER
#define DIRECTSHOW_CAPTURE_HEADER

#ifdef _WIN32

#include "webcam_interface.h"
#include "frame_queue.h"
#include <memory>
#include <string>
#include <windows.h>
#include <dshow.h>

#pragma comment(lib, "strmiids.lib")
#pragma comment(lib, "uuid.lib")

struct IBaseFilter;

class DirectShowCapture : public WebcamCaptureImpl {
public:
  explicit DirectShowCapture(const WebcamConfig& config = WebcamConfig());
  ~DirectShowCapture() override;

  bool open() override;
  bool isOpened() const override { return pGraph != nullptr; }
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
  bool initCapture();
  void cleanup();
  static HRESULT EnumerateDevices(REFGUID category, IEnumMoniker** ppEnum);

  IGraphBuilder* pGraph = nullptr;
  IMediaControl* pControl = nullptr;
  IMediaEvent* pEvent = nullptr;
  IBaseFilter* pSinkFilter = nullptr;

  bool isConnected = false;
  std::string deviceName;
  std::unique_ptr<FrameQueue<WebcamFrame>> frameQueue_;
};

#endif // _WIN32
#endif // DIRECTSHOW_CAPTURE_HEADER
