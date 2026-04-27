#ifdef _WIN32

// Windows DirectShow capture backend implementation
// Replaces deprecated Sample Grabber with custom FrameSinkFilter COM objects

#ifndef WIN32_LEAN_AND_MEAN
#  define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dshow.h>
#include <iostream>
#include <string>
#include <vector>
#include <memory>
#include <atomic>
#include <mutex>
#include <chrono>
#include <initguid.h>
#include <sstream>
#include "webcam_interface.h"
#include "directshow_capture.h"

// Media subtype GUIDs for common webcam formats
// YUY2: Uncompressed YUV 4:2:2 format (16-bit per pixel)
DEFINE_GUID(MEDIASUBTYPE_YUY2, 0x32595559, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71);
// MJPG: Motion-JPEG compressed format (preferred for USB cameras)
DEFINE_GUID(MEDIASUBTYPE_MJPG, 0x47504a4d, 0x0000, 0x0010, 0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71);

// Global state for frame delivery
static std::mutex g_frameMutex;
static std::atomic<bool> g_captureRunning{false};
static FrameQueue<WebcamFrame>* g_frameQueue = nullptr;
static std::chrono::steady_clock::time_point g_startTimestamp;

// Convert PixelFormat enum to DirectShow media subtype GUID
static GUID PixelFormatToSubtype(PixelFormat fmt) {
    switch (fmt) {
        case PixelFormat::MJPG: return MEDIASUBTYPE_MJPG;
        case PixelFormat::YUYV: return MEDIASUBTYPE_YUY2;
        default: return MEDIASUBTYPE_MJPG;
    }
}

// Convert DirectShow media subtype GUID to PixelFormat enum
static PixelFormat SubtypeToPixelFormat(const GUID& subtype) {
    if (subtype == MEDIASUBTYPE_MJPG) return PixelFormat::MJPG;
    if (subtype == MEDIASUBTYPE_YUY2) return PixelFormat::YUYV;
    return PixelFormat::UNKNOWN;
}

// Convert PixelFormat enum to human-readable string
static const char* PixelFormatToString(PixelFormat fmt) {
    switch (fmt) {
        case PixelFormat::MJPG: return "MJPG";
        case PixelFormat::YUYV: return "YUY2";
        default: return "UNKNOWN";
    }
}

// Free allocated format block in AM_MEDIA_TYPE structure
static void FreeMediaType(AM_MEDIA_TYPE* pmt) {
    if (pmt->pbFormat) {
        CoTaskMemFree(pmt->pbFormat);
        pmt->pbFormat = nullptr;
    }
    pmt->cbFormat = 0;
}

// Forward declarations
class FrameSinkFilter;
class FrameSinkInputPin;

// FrameSinkInputPin: Input pin for FrameSinkFilter
// Receives video frames from upstream filter via IMemInputPin interface
class FrameSinkInputPin : public IPin, public IMemInputPin {
public:
    explicit FrameSinkInputPin(FrameSinkFilter* owner);
    virtual ~FrameSinkInputPin();

    // IUnknown
    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    // IPin
    STDMETHODIMP Connect(IPin* pReceivePin, const AM_MEDIA_TYPE* pmt) override;
    STDMETHODIMP ReceiveConnection(IPin* pConnector, const AM_MEDIA_TYPE* pmt) override;
    STDMETHODIMP Disconnect() override;
    STDMETHODIMP ConnectedTo(IPin** ppPin) override;
    STDMETHODIMP ConnectionMediaType(AM_MEDIA_TYPE* pmt) override;
    STDMETHODIMP QueryPinInfo(PIN_INFO* pInfo) override;
    STDMETHODIMP QueryDirection(PIN_DIRECTION* pPinDir) override;
    STDMETHODIMP QueryId(LPWSTR* Id) override;
    STDMETHODIMP QueryAccept(const AM_MEDIA_TYPE* pmt) override;
    STDMETHODIMP EnumMediaTypes(IEnumMediaTypes** ppEnum) override;
    STDMETHODIMP QueryInternalConnections(IPin** apPin, ULONG* nPin) override;
    STDMETHODIMP EndOfStream() override;
    STDMETHODIMP BeginFlush() override;
    STDMETHODIMP EndFlush() override;
    STDMETHODIMP NewSegment(REFERENCE_TIME tStart, REFERENCE_TIME tStop, double dRate) override;

    // IMemInputPin
    STDMETHODIMP GetAllocator(IMemAllocator** ppAllocator) override;
    STDMETHODIMP NotifyAllocator(IMemAllocator* pAllocator, BOOL bReadOnly) override;
    STDMETHODIMP GetAllocatorRequirements(ALLOCATOR_PROPERTIES* pProps) override;
    STDMETHODIMP Receive(IMediaSample* pSample) override;
    STDMETHODIMP ReceiveMultiple(IMediaSample** pSamples, long nSamples, long* nProcessed) override;
    STDMETHODIMP ReceiveCanBlock() override;

    IPin* GetPin() { return static_cast<IPin*>(this); }

private:
    FrameSinkFilter* m_owner;
    LONG m_ref;
    IPin* m_connected;
    IMemAllocator* m_allocator;
    AM_MEDIA_TYPE m_mt;
};

// CEnumPins: Enumerator for FrameSinkFilter pins
// Implements IEnumPins to provide iteration over filter's pins
class CEnumPins : public IEnumPins {
public:
    explicit CEnumPins(FrameSinkFilter* f);
    virtual ~CEnumPins();

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    STDMETHODIMP Next(ULONG cPins, IPin** ppPins, ULONG* pcFetched) override;
    STDMETHODIMP Skip(ULONG cSkip) override;
    STDMETHODIMP Reset() override;
    STDMETHODIMP Clone(IEnumPins** ppEnum) override;

private:
    FrameSinkFilter* m_filter;
    ULONG m_pos;
    LONG m_ref;
};

// FrameSinkFilter: Custom DirectShow filter for receiving video frames
// Contains single input pin and pushes frames to FrameQueue
class FrameSinkFilter : public IBaseFilter {
public:
    FrameSinkFilter();
    virtual ~FrameSinkFilter();

    FrameSinkInputPin* InputPin() { return m_pin; }

    STDMETHODIMP QueryInterface(REFIID riid, void** ppv) override;
    STDMETHODIMP_(ULONG) AddRef() override;
    STDMETHODIMP_(ULONG) Release() override;

    STDMETHODIMP GetClassID(CLSID* pClassID) override;
    STDMETHODIMP Stop() override;
    STDMETHODIMP Pause() override;
    STDMETHODIMP Run(REFERENCE_TIME tStart) override;
    STDMETHODIMP GetState(DWORD dwMsTimeout, FILTER_STATE* State) override;
    STDMETHODIMP SetSyncSource(IReferenceClock* pClock) override;
    STDMETHODIMP GetSyncSource(IReferenceClock** ppClock) override;
    STDMETHODIMP EnumPins(IEnumPins** ppEnum) override;
    STDMETHODIMP FindPin(LPCWSTR Id, IPin** ppPin) override;
    STDMETHODIMP QueryFilterInfo(FILTER_INFO* pInfo) override;
    STDMETHODIMP JoinFilterGraph(IFilterGraph* pGraph, LPCWSTR pName) override;
    STDMETHODIMP QueryVendorInfo(LPWSTR* pVendorInfo) override;

private:
    LONG m_ref;
    FILTER_STATE m_state;
    IFilterGraph* m_graph;
    FrameSinkInputPin* m_pin;
};

// ---------------------------------------------------------------------------
// FrameSinkInputPin implementation
// ---------------------------------------------------------------------------

// Constructor: Initialize input pin with owner filter reference
FrameSinkInputPin::FrameSinkInputPin(FrameSinkFilter* owner)
    : m_owner(owner), m_ref(1), m_connected(nullptr), m_allocator(nullptr) {
    ZeroMemory(&m_mt, sizeof(m_mt));
}

// Destructor: Release resources
FrameSinkInputPin::~FrameSinkInputPin() {
    Disconnect();
    FreeMediaType(&m_mt);
    if (m_allocator) {
        m_allocator->Release();
        m_allocator = nullptr;
    }
}

// QueryInterface: Provide IUnknown, IPin and IMemInputPin interfaces
STDMETHODIMP FrameSinkInputPin::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IPin)
        *ppv = static_cast<IPin*>(this);
    else if (riid == IID_IMemInputPin)
        *ppv = static_cast<IMemInputPin*>(this);
    else {
        *ppv = nullptr;
        return E_NOINTERFACE;
    }
    AddRef();
    return S_OK;
}

// AddRef: Increment reference count
STDMETHODIMP_(ULONG) FrameSinkInputPin::AddRef() {
    return (ULONG)InterlockedIncrement(&m_ref);
}

// Release: Decrement reference count, delete if zero
STDMETHODIMP_(ULONG) FrameSinkInputPin::Release() {
    ULONG c = (ULONG)InterlockedDecrement(&m_ref);
    if (c == 0) {
        delete this;
        return 0;
    }
    return c;
}

// Connect: Reject incoming connections (this pin is not connectable)
STDMETHODIMP FrameSinkInputPin::Connect(IPin*, const AM_MEDIA_TYPE*) {
    return E_UNEXPECTED;
}

// ReceiveConnection: Accept connection from upstream filter
// Validates media type (must be MEDIATYPE_Video) and stores connection info
STDMETHODIMP FrameSinkInputPin::ReceiveConnection(IPin* pConnector, const AM_MEDIA_TYPE* pmt) {
    if (m_connected)
        return VFW_E_ALREADY_CONNECTED;
    if (!pmt || pmt->majortype != MEDIATYPE_Video)
        return VFW_E_TYPE_NOT_ACCEPTED;
    m_connected = pConnector;
    m_connected->AddRef();
    FreeMediaType(&m_mt);
    m_mt = *pmt;
    if (pmt->cbFormat && pmt->pbFormat) {
        m_mt.pbFormat = (BYTE*)CoTaskMemAlloc(pmt->cbFormat);
        if (m_mt.pbFormat)
            memcpy(m_mt.pbFormat, pmt->pbFormat, pmt->cbFormat);
    }
    return S_OK;
}

// Disconnect: Release connection to upstream pin
STDMETHODIMP FrameSinkInputPin::Disconnect() {
    if (!m_connected)
        return S_FALSE;
    m_connected->Release();
    m_connected = nullptr;
    FreeMediaType(&m_mt);
    return S_OK;
}

// ConnectedTo: Get the pin this pin is connected to
STDMETHODIMP FrameSinkInputPin::ConnectedTo(IPin** ppPin) {
    if (!ppPin) return E_POINTER;
    if (!m_connected) {
        *ppPin = nullptr;
        return VFW_E_NOT_CONNECTED;
    }
    *ppPin = m_connected;
    (*ppPin)->AddRef();
    return S_OK;
}

// ConnectionMediaType: Get media type of current connection
STDMETHODIMP FrameSinkInputPin::ConnectionMediaType(AM_MEDIA_TYPE* pmt) {
    if (!m_connected) return VFW_E_NOT_CONNECTED;
    *pmt = m_mt;
    if (m_mt.cbFormat && m_mt.pbFormat) {
        pmt->pbFormat = (BYTE*)CoTaskMemAlloc(m_mt.cbFormat);
        if (pmt->pbFormat)
            memcpy(pmt->pbFormat, m_mt.pbFormat, m_mt.cbFormat);
    }
    return S_OK;
}

// QueryPinInfo: Return pin information (filter reference, direction, name)
STDMETHODIMP FrameSinkInputPin::QueryPinInfo(PIN_INFO* pInfo) {
    if (!pInfo) return E_POINTER;
    pInfo->pFilter = nullptr;
    m_owner->QueryInterface(IID_IBaseFilter, (void**)&pInfo->pFilter);
    pInfo->dir = PINDIR_INPUT;
    wcscpy_s(pInfo->achName, L"FrameSinkIn");
    return S_OK;
}

// QueryDirection: Return pin direction (always input)
STDMETHODIMP FrameSinkInputPin::QueryDirection(PIN_DIRECTION* pPinDir) {
    if (!pPinDir) return E_POINTER;
    *pPinDir = PINDIR_INPUT;
    return S_OK;
}

// QueryId: Return pin identifier
STDMETHODIMP FrameSinkInputPin::QueryId(LPWSTR* Id) {
    if (!Id) return E_POINTER;
    *Id = (LPWSTR)CoTaskMemAlloc(16);
    if (!*Id) return E_OUTOFMEMORY;
    wcscpy_s(*Id, 8, L"In");
    return S_OK;
}

// QueryAccept: Check if media type is acceptable (must be video)
STDMETHODIMP FrameSinkInputPin::QueryAccept(const AM_MEDIA_TYPE* pmt) {
    if (!pmt || pmt->majortype != MEDIATYPE_Video)
        return S_FALSE;
    return S_OK;
}

// EnumMediaTypes: Not implemented (pin accepts any video format)
STDMETHODIMP FrameSinkInputPin::EnumMediaTypes(IEnumMediaTypes** ppEnum) {
    *ppEnum = nullptr;
    return E_NOTIMPL;
}

// QueryInternalConnections: Not implemented
STDMETHODIMP FrameSinkInputPin::QueryInternalConnections(IPin** apPin, ULONG* nPin) {
    return E_NOTIMPL;
}

// EndOfStream: Handle end of stream notification
STDMETHODIMP FrameSinkInputPin::EndOfStream() { return S_OK; }

// BeginFlush: Begin flush operation
STDMETHODIMP FrameSinkInputPin::BeginFlush() { return S_OK; }

// EndFlush: End flush operation
STDMETHODIMP FrameSinkInputPin::EndFlush() { return S_OK; }

// NewSegment: Handle new segment notification
STDMETHODIMP FrameSinkInputPin::NewSegment(REFERENCE_TIME, REFERENCE_TIME, double) { return S_OK; }

// GetAllocator: Provide memory allocator for upstream filter
STDMETHODIMP FrameSinkInputPin::GetAllocator(IMemAllocator** ppAllocator) {
    if (!ppAllocator) return E_POINTER;
    if (!m_allocator) {
        HRESULT hr = CoCreateInstance(CLSID_MemoryAllocator, nullptr, CLSCTX_INPROC_SERVER,
                                      IID_IMemAllocator, (void**)&m_allocator);
        if (FAILED(hr))
            return hr;
    }
    *ppAllocator = m_allocator;
    m_allocator->AddRef();
    return S_OK;
}

// NotifyAllocator: Receive allocator from upstream filter
STDMETHODIMP FrameSinkInputPin::NotifyAllocator(IMemAllocator* pAllocator, BOOL) {
    if (m_allocator) {
        m_allocator->Release();
        m_allocator = nullptr;
    }
    m_allocator = pAllocator;
    if (m_allocator)
        m_allocator->AddRef();
    return S_OK;
}

// GetAllocatorRequirements: Not implemented
STDMETHODIMP FrameSinkInputPin::GetAllocatorRequirements(ALLOCATOR_PROPERTIES* pProps) {
    return E_NOTIMPL;
}

// Receive: Process incoming video frame from upstream filter
// Extracts frame data and pushes to global frame queue
STDMETHODIMP FrameSinkInputPin::Receive(IMediaSample* pSample) {
    if (!pSample || !g_captureRunning.load())
        return S_OK;
    BYTE* pData = nullptr;
    HRESULT hr = pSample->GetPointer(&pData);
    if (FAILED(hr) || !pData)
        return S_OK;
    long len = pSample->GetActualDataLength();
    if (len <= 0)
        return S_OK;
    // Detect JPEG format via subtype or JPEG magic bytes
    bool isJpeg = (m_mt.subtype == MEDIASUBTYPE_MJPG) ||
                  (len > 2 && pData[0] == 0xFF && pData[1] == 0xD8);
    std::lock_guard<std::mutex> lock(g_frameMutex);

    // Capture monotonic timestamp using steady_clock
    auto currentTimestamp = std::chrono::steady_clock::now();
    auto timestampUs = std::chrono::duration_cast<std::chrono::microseconds>(currentTimestamp - g_startTimestamp);

    WebcamFrame frame(pData, (size_t)len, 0, 0, 3, timestampUs.count(), isJpeg);
    if (g_frameQueue)
        g_frameQueue->tryPush(std::move(frame));
    return S_OK;
}

// ReceiveMultiple: Process multiple frames in single call
STDMETHODIMP FrameSinkInputPin::ReceiveMultiple(IMediaSample** pSamples, long nSamples, long* nProcessed) {
    if (nProcessed)
        *nProcessed = 0;
    for (long i = 0; i < nSamples; i++) {
        Receive(pSamples[i]);
        if (nProcessed)
            (*nProcessed)++;
    }
    return S_OK;
}

// ReceiveCanBlock: Indicate that Receive() will not block
STDMETHODIMP FrameSinkInputPin::ReceiveCanBlock() { return S_FALSE; }

// ---------------------------------------------------------------------------
// CEnumPins implementation
// ---------------------------------------------------------------------------

// Constructor: Initialize enumerator at position 0
CEnumPins::CEnumPins(FrameSinkFilter* f) : m_filter(f), m_pos(0), m_ref(1) {
    m_filter->AddRef();
}

// Destructor: Release filter reference
CEnumPins::~CEnumPins() { m_filter->Release(); }

// QueryInterface: Provide IUnknown and IEnumPins interfaces
STDMETHODIMP CEnumPins::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IEnumPins) {
        *ppv = this;
        AddRef();
        return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
}
// AddRef: Increment reference count
STDMETHODIMP_(ULONG) CEnumPins::AddRef() { return (ULONG)InterlockedIncrement(&m_ref); }

// Release: Decrement reference count, delete if zero
STDMETHODIMP_(ULONG) CEnumPins::Release() {
    ULONG c = (ULONG)InterlockedDecrement(&m_ref);
    if (c == 0) { delete this; return 0; }
    return c;
}

// Next: Get next pin(s) in enumeration
STDMETHODIMP CEnumPins::Next(ULONG cPins, IPin** ppPins, ULONG* pcFetched) {
    ULONG fetched = 0;
    if (!ppPins && cPins > 0) return E_POINTER;
    if (cPins == 0) return S_OK;
    if (m_pos == 0 && cPins >= 1) {
        IPin* p = m_filter->InputPin()->GetPin();
        *ppPins = p;
        p->AddRef();
        fetched = 1;
        m_pos = 1;
    }
    if (pcFetched) *pcFetched = fetched;
    return fetched == cPins ? S_OK : S_FALSE;
}

// Skip: Skip remaining pins (not supported)
STDMETHODIMP CEnumPins::Skip(ULONG) { return S_FALSE; }

// Reset: Reset enumeration to beginning
STDMETHODIMP CEnumPins::Reset() { m_pos = 0; return S_OK; }

// Clone: Create copy of this enumerator
STDMETHODIMP CEnumPins::Clone(IEnumPins** ppEnum) {
    if (!ppEnum) return E_POINTER;
    *ppEnum = new CEnumPins(m_filter);
    return *ppEnum ? S_OK : E_OUTOFMEMORY;
}

// ---------------------------------------------------------------------------
// FrameSinkFilter implementation
// ---------------------------------------------------------------------------

// Constructor: Initialize filter with single input pin
FrameSinkFilter::FrameSinkFilter() : m_ref(1), m_state(State_Stopped), m_graph(nullptr) {
    m_pin = new FrameSinkInputPin(this);
}

// Destructor: Release input pin
FrameSinkFilter::~FrameSinkFilter() {
    if (m_pin) {
        m_pin->Release();
        m_pin = nullptr;
    }
}

// QueryInterface: Provide IUnknown and IBaseFilter interfaces
STDMETHODIMP FrameSinkFilter::QueryInterface(REFIID riid, void** ppv) {
    if (!ppv) return E_POINTER;
    if (riid == IID_IUnknown || riid == IID_IBaseFilter) {
        *ppv = static_cast<IBaseFilter*>(this);
        AddRef();
        return S_OK;
    }
    *ppv = nullptr;
    return E_NOINTERFACE;
}

// AddRef: Increment reference count
STDMETHODIMP_(ULONG) FrameSinkFilter::AddRef() { return (ULONG)InterlockedIncrement(&m_ref); }

// Release: Decrement reference count, delete if zero
STDMETHODIMP_(ULONG) FrameSinkFilter::Release() {
    ULONG c = (ULONG)InterlockedDecrement(&m_ref);
    if (c == 0) { delete this; return 0; }
    return c;
}

// GetClassID: Return filter's class identifier
STDMETHODIMP FrameSinkFilter::GetClassID(CLSID* clsid) {
    if (!clsid) return E_POINTER;
    static const GUID CLSID_FrameSink = {0x7a3f8c91, 0x4e2b, 0x4d5a, {0x9c, 0x1e, 0x88, 0x77, 0x66, 0x55, 0x44, 0x33}};
    *clsid = CLSID_FrameSink;
    return S_OK;
}

// State transitions
STDMETHODIMP FrameSinkFilter::Stop() { m_state = State_Stopped; return S_OK; }
STDMETHODIMP FrameSinkFilter::Pause() { m_state = State_Paused; return S_OK; }
STDMETHODIMP FrameSinkFilter::Run(REFERENCE_TIME) { m_state = State_Running; return S_OK; }

// GetState: Return current filter state
STDMETHODIMP FrameSinkFilter::GetState(DWORD dwMsTimeout, FILTER_STATE* State) {
    (void)dwMsTimeout;
    if (!State) return E_POINTER;
    *State = m_state;
    return S_OK;
}

// SetSyncSource: Set reference clock (not used)
STDMETHODIMP FrameSinkFilter::SetSyncSource(IReferenceClock*) { return S_OK; }

// GetSyncSource: Get reference clock (always returns null)
STDMETHODIMP FrameSinkFilter::GetSyncSource(IReferenceClock** pClock) {
    if (!pClock) return E_POINTER;
    *pClock = nullptr;
    return S_OK;
}

// EnumPins: Create pin enumerator
STDMETHODIMP FrameSinkFilter::EnumPins(IEnumPins** ppEnum) {
    if (!ppEnum) return E_POINTER;
    *ppEnum = new CEnumPins(this);
    return *ppEnum ? S_OK : E_OUTOFMEMORY;
}

// FindPin: Locate pin by identifier ("In" or "Input")
STDMETHODIMP FrameSinkFilter::FindPin(LPCWSTR Id, IPin** ppPin) {
    if (!ppPin || !Id) return E_POINTER;
    if (wcscmp(Id, L"In") == 0 || wcscmp(Id, L"Input") == 0) {
        *ppPin = m_pin->GetPin();
        (*ppPin)->AddRef();
        return S_OK;
    }
    *ppPin = nullptr;
    return VFW_E_NOT_FOUND;
}

// QueryFilterInfo: Return filter information (name, graph reference)
STDMETHODIMP FrameSinkFilter::QueryFilterInfo(FILTER_INFO* pInfo) {
    if (!pInfo) return E_POINTER;
    pInfo->achName[0] = 0;
    pInfo->pGraph = m_graph;
    if (m_graph) m_graph->AddRef();
    return S_OK;
}

// JoinFilterGraph: Called when filter is added/removed from graph
STDMETHODIMP FrameSinkFilter::JoinFilterGraph(IFilterGraph* pGraph, LPCWSTR) {
    m_graph = pGraph;
    return S_OK;
}

// QueryVendorInfo: Not implemented
STDMETHODIMP FrameSinkFilter::QueryVendorInfo(LPWSTR* pVendorInfo) {
    if (pVendorInfo) *pVendorInfo = nullptr;
    return E_NOTIMPL;
}

// ---------------------------------------------------------------------------
// Helper functions
// ---------------------------------------------------------------------------

// TrySetCaptureFormat: Attempt to configure capture format on camera filter
// Enumerates stream capabilities and sets matching resolution and pixel format
static bool TrySetCaptureFormat(IBaseFilter* cap, int w, int h, const GUID& subtype) {
    IEnumPins* pen = nullptr;
    if (FAILED(cap->EnumPins(&pen)) || !pen)
        return false;
    IPin* pOut = nullptr;
    while (pen->Next(1, &pOut, nullptr) == S_OK) {
        PIN_DIRECTION dir = PINDIR_OUTPUT;
        pOut->QueryDirection(&dir);
        if (dir != PINDIR_OUTPUT) {
            pOut->Release();
            pOut = nullptr;
            continue;
        }
        IAMStreamConfig* cfg = nullptr;
        if (SUCCEEDED(pOut->QueryInterface(IID_IAMStreamConfig, (void**)&cfg)) && cfg) {
            int cnt = 0, sz = 0;
            cfg->GetNumberOfCapabilities(&cnt, &sz);
            if (sz > 0 && cnt > 0) {
                std::vector<BYTE> buf((size_t)sz);
                for (int i = 0; i < cnt; i++) {
                    AM_MEDIA_TYPE* pmt = nullptr;
                    if (FAILED(cfg->GetStreamCaps(i, &pmt, buf.data())) || !pmt)
                        continue;
                    if (pmt->formattype == FORMAT_VideoInfo && pmt->pbFormat &&
                        pmt->subtype == subtype) {
                        VIDEOINFOHEADER* vih = (VIDEOINFOHEADER*)pmt->pbFormat;
                        if (vih->bmiHeader.biWidth == w && abs(vih->bmiHeader.biHeight) == h) {
                            HRESULT hr = cfg->SetFormat(pmt);
                            FreeMediaType(pmt);
                            CoTaskMemFree(pmt);
                            cfg->Release();
                            pOut->Release();
                            pen->Release();
                            return SUCCEEDED(hr);
                        }
                    }
                    FreeMediaType(pmt);
                    CoTaskMemFree(pmt);
                }
            }
            cfg->Release();
        }
        pOut->Release();
        pOut = nullptr;
    }
    pen->Release();
    return false;
}

// ---------------------------------------------------------------------------
// DirectShowCapture implementation
// ---------------------------------------------------------------------------

// Constructor: Initialize COM, create frame queue and open capture device
DirectShowCapture::DirectShowCapture(const WebcamConfig& config)
    : WebcamCaptureImpl(config), pGraph(nullptr), pControl(nullptr), pEvent(nullptr), pSinkFilter(nullptr),
      isConnected(false) {
    frameQueue_ = std::make_unique<FrameQueue<WebcamFrame>>(10);
    HRESULT hr = CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    if (FAILED(hr) && hr != RPC_E_CHANGED_MODE)
        std::cerr << "DirectShow: COM initialization failed" << std::endl;
    open();
}

// Destructor: Release resources and uninitialize COM
DirectShowCapture::~DirectShowCapture() {
    release();
    CoUninitialize();
}

// cleanup: Release all DirectShow COM objects
void DirectShowCapture::cleanup() {
    g_captureRunning = false;
    g_frameQueue = nullptr;
    isConnected = false;

    if (pControl) {
        pControl->Stop();
        pControl->Release();
        pControl = nullptr;
    }

    if (pSinkFilter) {
        pSinkFilter->Release();
        pSinkFilter = nullptr;
    }

    if (pGraph) {
        pGraph->Release();
        pGraph = nullptr;
    }

    if (pEvent) {
        pEvent->Release();
        pEvent = nullptr;
    }
}

// initCapture: Build DirectShow filter graph for camera capture
// Steps: create graph -> enumerate devices -> add capture filter -> add frame sink
//        -> connect pins -> get media control interface
bool DirectShowCapture::initCapture() {
    // Create DirectShow Filter Graph
    HRESULT hr = CoCreateInstance(CLSID_FilterGraph, nullptr, CLSCTX_INPROC_SERVER, IID_IGraphBuilder,
                                (void**)&pGraph);
    if (FAILED(hr) || !pGraph) {
        std::cerr << "DirectShow: Failed to create Filter Graph" << std::endl;
        return false;
    }

    // Enumerate video capture devices
    IEnumMoniker* pEnum = nullptr;
    hr = EnumerateDevices(CLSID_VideoInputDeviceCategory, &pEnum);
    if (FAILED(hr) || !pEnum) {
        std::cerr << "DirectShow: Failed to enumerate devices" << std::endl;
        cleanup();
        return false;
    }

    // Bind to selected device by index
    IMoniker* pMoniker = nullptr;
    int idx = 0;
    IBaseFilter* pCap = nullptr;

    while (pEnum->Next(1, &pMoniker, nullptr) == S_OK) {
        if (idx == deviceIndex) {
            hr = pMoniker->BindToObject(nullptr, nullptr, IID_IBaseFilter, (void**)&pCap);
            if (FAILED(hr) || !pCap) {
                pMoniker->Release();
                break;
            }
            // Read device friendly name from property bag
            IPropertyBag* bag = nullptr;
            if (SUCCEEDED(pMoniker->BindToStorage(nullptr, nullptr, IID_IPropertyBag, (void**)&bag)) && bag) {
                VARIANT v;
                VariantInit(&v);
                if (SUCCEEDED(bag->Read(L"FriendlyName", &v, nullptr)) && v.vt == VT_BSTR) {
                    char nb[256];
                    WideCharToMultiByte(CP_UTF8, 0, v.bstrVal, -1, nb, sizeof(nb), nullptr, nullptr);
                    deviceName = nb;
                }
                VariantClear(&v);
                bag->Release();
            }
            pMoniker->Release();
            break;
        }
        pMoniker->Release();
        idx++;
    }
    pEnum->Release();

    if (!pCap) {
        std::cerr << "DirectShow: Failed to connect to device " << deviceIndex << std::endl;
        cleanup();
        return false;
    }

    // Add capture filter to graph
    hr = pGraph->AddFilter(pCap, L"Video Capture");
    if (FAILED(hr)) {
        pCap->Release();
        std::cerr << "DirectShow: AddFilter capture failed" << std::endl;
        cleanup();
        return false;
    }

    // Configure desired capture format (resolution and pixel format)
    GUID wantSub = PixelFormatToSubtype(pixelFormat);
    TrySetCaptureFormat(pCap, width, height, wantSub);

    // Create and add frame sink filter to graph
    FrameSinkFilter* sink = new FrameSinkFilter();
    hr = sink->QueryInterface(IID_IBaseFilter, (void**)&pSinkFilter);
    sink->Release();
    if (FAILED(hr) || !pSinkFilter) {
        pCap->Release();
        std::cerr << "DirectShow: Failed to create frame sink" << std::endl;
        cleanup();
        return false;
    }

    hr = pGraph->AddFilter(pSinkFilter, L"Frame Sink");
    if (FAILED(hr)) {
        pCap->Release();
        std::cerr << "DirectShow: AddFilter sink failed" << std::endl;
        cleanup();
        return false;
    }

    // Try ICaptureGraphBuilder2 first (preferred method)
    ICaptureGraphBuilder2* pBuild = nullptr;
    hr = CoCreateInstance(CLSID_CaptureGraphBuilder2, nullptr, CLSCTX_INPROC_SERVER, IID_ICaptureGraphBuilder2,
                          (void**)&pBuild);
    if (SUCCEEDED(hr) && pBuild) {
        pBuild->SetFiltergraph(pGraph);
        hr = pBuild->RenderStream(&PIN_CATEGORY_CAPTURE, &MEDIATYPE_Video, pCap, nullptr, pSinkFilter);
        pBuild->Release();
    }

    // Fallback: manual pin connection if RenderStream fails
    if (FAILED(hr)) {
        IPin* capOut = nullptr;
        IEnumPins* ep = nullptr;
        pCap->EnumPins(&ep);
        if (ep) {
            while (ep->Next(1, &capOut, nullptr) == S_OK) {
                PIN_DIRECTION d;
                capOut->QueryDirection(&d);
                if (d == PINDIR_OUTPUT)
                    break;
                capOut->Release();
                capOut = nullptr;
            }
            ep->Release();
        }
        IPin* sinkIn = nullptr;
        IEnumPins* es = nullptr;
        pSinkFilter->EnumPins(&es);
        if (es) {
            while (es->Next(1, &sinkIn, nullptr) == S_OK) {
                PIN_DIRECTION d;
                sinkIn->QueryDirection(&d);
                if (d == PINDIR_INPUT)
                    break;
                sinkIn->Release();
                sinkIn = nullptr;
            }
            es->Release();
        }
        if (capOut && sinkIn) {
            hr = pGraph->Connect(capOut, sinkIn);
            if (sinkIn) sinkIn->Release();
            if (capOut) capOut->Release();
        } else {
            if (capOut) capOut->Release();
            if (sinkIn) sinkIn->Release();
        }
    }

    pCap->Release();

    // Check if graph was successfully built
    if (FAILED(hr)) {
        std::cerr << "DirectShow: Failed to build capture graph (hr=0x" << std::hex << (unsigned)hr << std::dec
                  << ")" << std::endl;
        cleanup();
        return false;
    }

    // Get media control and event interfaces
    pGraph->QueryInterface(IID_IMediaControl, (void**)&pControl);
    pGraph->QueryInterface(IID_IMediaEvent, (void**)&pEvent);
    g_frameQueue = frameQueue_.get();
    isConnected = true;
    std::cout << "DirectShow: Graph ready, format " << PixelFormatToString(pixelFormat) << " " << width << "x"
              << height << std::endl;
    
    // Record the start time
    g_startTimestamp = std::chrono::steady_clock::now();

    return true;
}

// open: Reinitialize capture device with current settings
bool DirectShowCapture::open() {
    release();
    return initCapture();
}

// release: Stop capture and release all resources
void DirectShowCapture::release() {
    stopCapture();
    cleanup();
}

// startCapture: Start the filter graph (begin continuous frame capture)
bool DirectShowCapture::startCapture() {
    if (!isConnected || !pControl)
        return false;
    if (g_captureRunning)
        return true;
    HRESULT hr = pControl->Run();
    if (SUCCEEDED(hr)) {
        g_captureRunning = true;
        std::cout << "DirectShow: Continuous capture started" << std::endl;
        return true;
    }
    std::cerr << "DirectShow: Failed to start capture" << std::endl;
    return false;
}

// stopCapture: Stop the filter graph (halt frame capture)
void DirectShowCapture::stopCapture() {
    if (pControl && g_captureRunning) {
        pControl->Stop();
        g_captureRunning = false;
        std::cout << "DirectShow: Continuous capture stopped" << std::endl;
    }
}

// grab: Ensure capture is running (used in open-read-retrieve pattern)
bool DirectShowCapture::grab() {
    if (!isConnected || !pControl)
        return false;
    if (!g_captureRunning && !startCapture())
        return false;
    return true;
}

// retrieve: Pop the next available frame from queue
bool DirectShowCapture::retrieve(WebcamFrame& frame) {
    if (!frameQueue_ || frameQueue_->isEmpty())
        return false;
    if (frameQueue_->tryPop(frame)) {
        frame.width = width;
        frame.height = height;
        return true;
    }
    return false;
}

// checkDeviceStatus: Poll DirectShow events and detect device disconnection
// Returns false if device is lost or error occurred. Call this periodically from
// the capture loop or user code to detect async device events (EC_DEVICE_LOST,
// EC_ERRORABORT, etc.).
bool DirectShowCapture::checkDeviceStatus() {
    if (!pEvent || !isConnected)
        return false;

    long evCode = 0;
    LONG_PTR param1 = 0, param2 = 0;

    // Poll with 0 timeout - non-blocking so it doesn't stall the caller's thread
    while (pEvent->GetEvent(&evCode, &param1, &param2, 0) == S_OK) {
        bool fatal = false;
        std::ostringstream msg;

        switch (evCode) {
            case EC_DEVICE_LOST:
                msg << "Device lost (disconnected)";
                if (param2 == 0) {
                    // param2 == 0: device is genuinely gone
                    // param2 != 0: device temporarily lost (re-enumeration in progress)
                    msg << " - permanently removed";
                    fatal = true;
                } else {
                    msg << " - temporarily unavailable";
                }
                break;
            case EC_ERRORABORT:
                msg << "Capture error abort (hr=0x" << std::hex << (HRESULT)param1 << std::dec << ")";
                fatal = true;
                break;
            case EC_STREAM_ERROR_STOPPED:
                msg << "Stream error - capture stopped";
                fatal = true;
                break;
            case EC_COMPLETE:
                msg << "Capture complete (end of stream)";
                break;
            default:
                break;
        }

        pEvent->FreeEventParams(evCode, param1, param2);

        if (!msg.str().empty()) {
            std::cerr << "DirectShow: " << msg.str() << std::endl;
        }

        if (fatal) {
            isConnected = false;
            return false;
        }
    }

    return true;
}

// setFormat: Update pixel format (applied on next open)
bool DirectShowCapture::setFormat(PixelFormat format) {
    pixelFormat = format;
    return true;
}

// getSupportedFormats: Enumerate supported pixel formats for specified device
std::vector<PixelFormat> DirectShowCapture::getSupportedFormats(int deviceIndex) {
    std::vector<PixelFormat> formats;
    ICreateDevEnum* pDevEnum = nullptr;
    if (FAILED(CoCreateInstance(CLSID_SystemDeviceEnum, nullptr, CLSCTX_INPROC_SERVER, IID_ICreateDevEnum,
                                (void**)&pDevEnum)) ||
        !pDevEnum)
        return formats;
    IEnumMoniker* pEnum = nullptr;
    if (FAILED(pDevEnum->CreateClassEnumerator(CLSID_VideoInputDeviceCategory, &pEnum, 0)) || !pEnum) {
        pDevEnum->Release();
        return formats;
    }
    pDevEnum->Release();

    int cur = 0;
    IMoniker* mk = nullptr;
    while (pEnum->Next(1, &mk, nullptr) == S_OK) {
        if (cur == deviceIndex) {
            IBaseFilter* cap = nullptr;
            if (SUCCEEDED(mk->BindToObject(nullptr, nullptr, IID_IBaseFilter, (void**)&cap)) && cap) {
                IEnumPins* ep = nullptr;
                cap->EnumPins(&ep);
                if (ep) {
                    IPin* pin = nullptr;
                    while (ep->Next(1, &pin, nullptr) == S_OK) {
                        PIN_DIRECTION d;
                        pin->QueryDirection(&d);
                        if (d == PINDIR_OUTPUT) {
                            IAMStreamConfig* sc = nullptr;
                            if (SUCCEEDED(pin->QueryInterface(IID_IAMStreamConfig, (void**)&sc)) && sc) {
                                int n = 0, sz = 0;
                                sc->GetNumberOfCapabilities(&n, &sz);
                                if (sz > 0 && n > 0) {
                                    std::vector<BYTE> buf((size_t)sz);
                                    for (int i = 0; i < n; i++) {
                                        AM_MEDIA_TYPE* pmt = nullptr;
                                        if (SUCCEEDED(sc->GetStreamCaps(i, &pmt, buf.data())) && pmt) {
                                            PixelFormat f = SubtypeToPixelFormat(pmt->subtype);
                                            if (f != PixelFormat::UNKNOWN) {
                                                bool dup = false;
                                                for (auto x : formats)
                                                    if (x == f) dup = true;
                                                if (!dup) formats.push_back(f);
                                            }
                                            FreeMediaType(pmt);
                                            CoTaskMemFree(pmt);
                                        }
                                    }
                                }
                                sc->Release();
                            }
                        }
                        pin->Release();
                    }
                    ep->Release();
                }
                cap->Release();
            }
            mk->Release();
            break;
        }
        mk->Release();
        cur++;
    }
    pEnum->Release();
    if (formats.empty()) {
        formats.push_back(PixelFormat::MJPG);
        formats.push_back(PixelFormat::YUYV);
    }
    return formats;
}

// read: Blocking read of single frame (with timeout)
bool DirectShowCapture::read(WebcamFrame& frame) {
    if (!isConnected)
        return false;
    if (!g_captureRunning && !startCapture())
        return false;
    for (int i = 0; i < 20; i++) {
        if (retrieve(frame))
            return true;
        Sleep(10);
    }
    return false;
}

// get: Get capture property value (width, height, fps, format)
double DirectShowCapture::get(int propId) const {
    switch (propId) {
        case CAP_PROP_FRAME_WIDTH: return (double)width;
        case CAP_PROP_FRAME_HEIGHT: return (double)height;
        case CAP_PROP_FPS: return (double)fps;
        case CAP_PROP_FORMAT: return (double)pixelFormat;
        default: return 0;
    }
}

// set: Set capture property value (width, height, format)
bool DirectShowCapture::set(int propId, double value) {
    switch (propId) {
        case CAP_PROP_FRAME_WIDTH: width = (int)value; return true;
        case CAP_PROP_FRAME_HEIGHT: height = (int)value; return true;
        case CAP_PROP_FORMAT: return setFormat(static_cast<PixelFormat>((int)value));
        default: return false;
    }
}

// printInfo: Print camera information to stdout
void DirectShowCapture::printInfo() const {
    std::cout << "DirectShow Camera Info:" << std::endl;
    std::cout << "  Device: " << deviceName << std::endl;
    std::cout << "  Resolution: " << width << "x" << height << std::endl;
    std::cout << "  Format: " << PixelFormatToString(pixelFormat) << std::endl;
    std::cout << "  FPS: " << fps << std::endl;
    std::cout << "  Supported formats:" << std::endl;
    std::vector<PixelFormat> formats = getSupportedFormats(deviceIndex);
    for (const auto& format : formats) {
        std::cout << "    " << PixelFormatToString(format) << std::endl;
    }
}

// getDeviceCount: Get total number of available video capture devices
int DirectShowCapture::getDeviceCount() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    
    ICreateDevEnum* de = nullptr;
    if (FAILED(CoCreateInstance(CLSID_SystemDeviceEnum, nullptr, CLSCTX_INPROC_SERVER, IID_ICreateDevEnum,
                                (void**)&de)) ||
        !de) {
        CoUninitialize();
        return 0;
    }
        
    IEnumMoniker* en = nullptr;
    if (FAILED(de->CreateClassEnumerator(CLSID_VideoInputDeviceCategory, &en, 0)) || !en) {
        de->Release();
        CoUninitialize();
        return 0;
    }
    de->Release();
    int c = 0;
    IMoniker* m = nullptr;
    while (en->Next(1, &m, nullptr) == S_OK) {
        c++;
        m->Release();
    }
    en->Release();
    CoUninitialize();
    return c;
}

// getDeviceInfo: Get device name and path by index
bool DirectShowCapture::getDeviceInfo(int index, std::string& name, std::string& path) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);

    ICreateDevEnum* de = nullptr;
    if (FAILED(CoCreateInstance(CLSID_SystemDeviceEnum, nullptr, CLSCTX_INPROC_SERVER, IID_ICreateDevEnum,
                                (void**)&de)) ||
        !de) {
        CoUninitialize();
        return false;
    }
    
    IEnumMoniker* en = nullptr;
    if (FAILED(de->CreateClassEnumerator(CLSID_VideoInputDeviceCategory, &en, 0)) || !en) {
        de->Release();
        CoUninitialize();
        return false;
    }
    de->Release();
    int cur = 0;
    IMoniker* m = nullptr;
    while (en->Next(1, &m, nullptr) == S_OK) {
        if (cur == index) {
            IPropertyBag* bag = nullptr;
            if (SUCCEEDED(m->BindToStorage(nullptr, nullptr, IID_IPropertyBag, (void**)&bag)) && bag) {
                VARIANT v;
                VariantInit(&v);
                if (SUCCEEDED(bag->Read(L"FriendlyName", &v, nullptr)) && v.vt == VT_BSTR) {
                    char nb[256];
                    WideCharToMultiByte(CP_UTF8, 0, v.bstrVal, -1, nb, sizeof(nb), nullptr, nullptr);
                    name = nb;
                    path = "dshow://" + std::to_string(index);
                }
                VariantClear(&v);
                bag->Release();
            }
            m->Release();
            en->Release();
            CoUninitialize();
            return !name.empty();
        }
        m->Release();
        cur++;
    }
    en->Release();
    CoUninitialize();
    return false;
}

// EnumerateDevices: Create device enumerator for specified category
// category: CLSID_VideoInputDeviceCategory for cameras, etc.
HRESULT DirectShowCapture::EnumerateDevices(REFGUID category, IEnumMoniker** ppEnum) {
    ICreateDevEnum* de = nullptr;
    HRESULT hr = CoCreateInstance(CLSID_SystemDeviceEnum, nullptr, CLSCTX_INPROC_SERVER, IID_ICreateDevEnum,
                                  (void**)&de);
    if (FAILED(hr))
        return hr;
    hr = de->CreateClassEnumerator(category, ppEnum, 0);
    de->Release();
    return hr;
}

#endif // _WIN32
