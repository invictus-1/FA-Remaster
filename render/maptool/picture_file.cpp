// (picture_file.h)
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
// (after windows.h)
#include <objbase.h>
#include <oleauto.h>
#include <wincodec.h>

#include <algorithm>

#include "../png.h"
#include "picture_file.h"

namespace maptool {

namespace {
template <class T>
struct Held {
  T* p = nullptr;
  ~Held() {
    if (p) p->Release();
  }
  T* operator->() const { return p; }
};

void StartCom() {
  static const HRESULT com = CoInitializeEx(nullptr, COINIT_MULTITHREADED);  // (one thread writes the pictures)
  (void)com;
}

std::wstring Wide(const std::string& file) {
  std::wstring wide(static_cast<size_t>(MultiByteToWideChar(CP_ACP, 0, file.c_str(), -1, nullptr, 0)), L'\0');
  MultiByteToWideChar(CP_ACP, 0, file.c_str(), -1, wide.data(), static_cast<int>(wide.size()));
  return wide;
}
}  // namespace

bool WritePngAlpha(const std::string& file, const std::vector<uint8_t>& rgba, int width, int height, std::string* why) {
  StartCom();
  std::vector<uint8_t> bgra(rgba);
  for (size_t i = 0; i + 3 < bgra.size(); i += 4) std::swap(bgra[i], bgra[i + 2]);
  Held<IWICImagingFactory> factory;
  Held<IWICStream> stream;
  Held<IWICBitmapEncoder> encoder;
  Held<IWICBitmapFrameEncode> frame;
  const UINT w = static_cast<UINT>(width), h = static_cast<UINT>(height);
  WICPixelFormatGUID format = GUID_WICPixelFormat32bppBGRA;
  if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, reinterpret_cast<void**>(&factory.p))) ||
      FAILED(factory->CreateStream(&stream.p)) || FAILED(stream->InitializeFromFilename(Wide(file).c_str(), GENERIC_WRITE)) ||
      FAILED(factory->CreateEncoder(GUID_ContainerFormatPng, nullptr, &encoder.p)) || FAILED(encoder->Initialize(stream.p, WICBitmapEncoderNoCache)) ||
      FAILED(encoder->CreateNewFrame(&frame.p, nullptr)) || FAILED(frame->Initialize(nullptr)) || FAILED(frame->SetSize(w, h)) || FAILED(frame->SetPixelFormat(&format)) ||
      !IsEqualGUID(format, GUID_WICPixelFormat32bppBGRA) || FAILED(frame->WritePixels(h, w * 4, static_cast<UINT>(bgra.size()), bgra.data())) || FAILED(frame->Commit()) || FAILED(encoder->Commit()))
    return *why = "Windows' picture encoder failed", false;
  return true;
}

bool FileThere(const std::string& file) { return GetFileAttributesA(file.c_str()) != INVALID_FILE_ATTRIBUTES; }

bool WritePicture(const std::string& file, const std::vector<uint32_t>& pixels, int width, int height, std::string* why) {
  auto failed = [why](const char* what) {
    *why = what;
    return false;
  };
  const size_t count = static_cast<size_t>(std::max(width, 0)) * static_cast<size_t>(std::max(height, 0));
  if (!count || pixels.size() < count) return failed("it is empty");
  if (file.size() > 4 && file.substr(file.size() - 4) == ".png") {
    std::vector<uint8_t> rgba(count * 4);
    for (size_t i = 0; i < count; ++i) {
      rgba[i * 4] = static_cast<uint8_t>(pixels[i] >> 16);
      rgba[i * 4 + 1] = static_cast<uint8_t>(pixels[i] >> 8);
      rgba[i * 4 + 2] = static_cast<uint8_t>(pixels[i]);
      rgba[i * 4 + 3] = 255;
    }
    return render::WritePng(file, rgba.data(), width, height) || failed("the file cannot be made");
  }
  std::vector<uint8_t> bgr(count * 3);
  for (size_t i = 0; i < count; ++i) {
    bgr[i * 3] = static_cast<uint8_t>(pixels[i]);
    bgr[i * 3 + 1] = static_cast<uint8_t>(pixels[i] >> 8);
    bgr[i * 3 + 2] = static_cast<uint8_t>(pixels[i] >> 16);
  }
  StartCom();
  const std::wstring wide = Wide(file);
  Held<IWICImagingFactory> factory;
  Held<IWICStream> stream;
  Held<IWICBitmapEncoder> encoder;
  Held<IWICBitmapFrameEncode> frame;
  Held<IPropertyBag2> bag;
  if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_IWICImagingFactory, reinterpret_cast<void**>(&factory.p))))
    return failed("Windows' picture encoder is not there");
  if (FAILED(factory->CreateStream(&stream.p)) || FAILED(stream->InitializeFromFilename(wide.c_str(), GENERIC_WRITE))) return failed("the file cannot be made");
  WICPixelFormatGUID format = GUID_WICPixelFormat24bppBGR;
  wchar_t quality[] = L"ImageQuality";
  PROPBAG2 option = {};
  option.pstrName = quality;
  VARIANT value;
  VariantInit(&value);
  value.vt = VT_R4;
  value.fltVal = 0.92f;
  if (FAILED(factory->CreateEncoder(GUID_ContainerFormatJpeg, nullptr, &encoder.p)) || FAILED(encoder->Initialize(stream.p, WICBitmapEncoderNoCache)) ||
      FAILED(encoder->CreateNewFrame(&frame.p, &bag.p)) || FAILED(bag->Write(1, &option, &value)) || FAILED(frame->Initialize(bag.p)) ||
      FAILED(frame->SetSize(static_cast<UINT>(width), static_cast<UINT>(height))) || FAILED(frame->SetPixelFormat(&format)) ||
      !IsEqualGUID(format, GUID_WICPixelFormat24bppBGR) ||
      FAILED(frame->WritePixels(static_cast<UINT>(height), static_cast<UINT>(width) * 3, static_cast<UINT>(bgr.size()), bgr.data())) || FAILED(frame->Commit()) ||
      FAILED(encoder->Commit()))
    return failed("Windows' picture encoder failed");
  return true;
}

}  // namespace maptool
