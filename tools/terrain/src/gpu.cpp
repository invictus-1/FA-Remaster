// The card through Direct3D 12 (gpu.h). Buffers are bound by address, so there are no descriptor tables; everything goes
// through one compute queue, one portion at a time, each measured by the card's own clock.
#include "gpu.h"

#include <chrono>
#include <cstdio>
#include <map>
#include <stdexcept>
#include <thread>

#ifdef _WIN32
#define NOMINMAX
#include <windows.h>
#ifndef CREATE_WAITABLE_TIMER_HIGH_RESOLUTION
#define CREATE_WAITABLE_TIMER_HIGH_RESOLUTION 2
#endif
#include <d3d12.h>
#include <dxgi1_6.h>
#define CROSS_PLATFORM_UUIDOF(interface, spec) struct interface;  // (their numbers are below: this compiler has no __uuidof for them)
#include <dxcapi.h>  // (Microsoft's, of the DirectX Shader Compiler)
#endif

namespace terrain {

const char* const Gpu::kPrelude = R"(
#define FIELD(slot, name) RWStructuredBuffer<float> name : register(u##slot)
#define FIELD4(slot, name) RWStructuredBuffer<float4> name : register(u##slot)
#define SIZE uint nx, nz, firstRow, rows;
// Begins a program's body: i, j are the point, q its place in the rows.
#define POINT(id) const int i = int(id.x), j = int(id.y + firstRow); if (id.x >= nx || id.y >= rows) return; const uint q = uint(j) * nx + uint(i);
bool Inside(int u, int v, uint nx, uint nz) { return u >= 0 && v >= 0 && u < int(nx) && v < int(nz); }
uint Hash(int x, int y, uint seed) {
  uint h = (seed * 0x9E3779B1u) ^ (uint(x) * 0x85EBCA77u) ^ (uint(y) * 0xC2B2AE3Du);
  h ^= h >> 15; h *= 0x2C1B3C6Du;
  h ^= h >> 12; h *= 0x297A2D39u;
  return h ^ (h >> 15);
}
float Hash01(int x, int y, uint seed) { return float(Hash(x, y, seed)) * (1.0f / 4294967296.0f); }
)";

#ifdef _WIN32
namespace {

template <class T>
class Com {
 public:
  Com() = default;
  Com(const Com& o) : p_(o.p_) { if (p_) p_->AddRef(); }
  Com(Com&& o) noexcept : p_(o.p_) { o.p_ = nullptr; }
  Com& operator=(Com o) noexcept { std::swap(p_, o.p_); return *this; }
  ~Com() { if (p_) p_->Release(); }
  T* operator->() const { return p_; }
  T* get() const { return p_; }
  T** put() { *this = Com(); return &p_; }
  explicit operator bool() const { return p_ != nullptr; }
 private:
  T* p_ = nullptr;
};

void Check(HRESULT hr, const char* what) {
  if (SUCCEEDED(hr)) return;
  char t[160];
  std::snprintf(t, sizeof t, "the graphics card failed: %s (0x%08lx)", what, static_cast<unsigned long>(hr));
  throw std::runtime_error(t);
}

std::string Narrow(const std::wstring& w) {
  std::string s(WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), nullptr, 0, nullptr, nullptr), 0);
  WideCharToMultiByte(CP_UTF8, 0, w.c_str(), int(w.size()), s.data(), int(s.size()), nullptr, nullptr);
  return s;
}
std::wstring Widen(const std::string& s) {
  std::wstring w(MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), nullptr, 0), 0);
  MultiByteToWideChar(CP_UTF8, 0, s.c_str(), int(s.size()), w.data(), int(w.size()));
  return w;
}

constexpr GUID kCompiler3 = {0x228B4687, 0x5A6A, 0x4730, {0x90, 0x0C, 0x97, 0x02, 0xB2, 0x20, 0x3F, 0x54}};
constexpr GUID kResult = {0x58346CDA, 0xDDE7, 0x4497, {0x94, 0x61, 0x6F, 0x87, 0xAF, 0x5E, 0x06, 0x59}};
constexpr GUID kBlob = {0x8BA5FB08, 0x5195, 0x40e2, {0xAC, 0x58, 0x0D, 0x98, 0x9C, 0x3A, 0x01, 0x02}};
constexpr GUID kUtf8 = {0x3DA636C9, 0xBA71, 0x4024, {0xA3, 0x01, 0x30, 0xCB, 0xF1, 0x25, 0x30, 0x5B}};
constexpr GUID kCompilerClass = {0x73e22d93, 0xe6ce, 0x47f3, {0xb5, 0xbf, 0xf0, 0x66, 0x4f, 0x39, 0xc1, 0xb0}};

class D3D12 final : public Gpu {
 public:
  bool Start(const std::string& dxcPath, std::string* why) {
    std::wstring path = Widen(dxcPath);
    if (path.empty()) {
      wchar_t me[1024] = {};
      GetModuleFileNameW(nullptr, me, 1023);
      path = me;
      path = path.substr(0, path.find_last_of(L"\\/") + 1) + L"dxcompiler.dll";
    } else {
      wchar_t full[1024] = {};
      if (GetFullPathNameW(path.c_str(), 1023, full, nullptr)) path = full;
    }
    HMODULE dll = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_DLL_LOAD_DIR | LOAD_LIBRARY_SEARCH_SYSTEM32);
    auto create = dll ? reinterpret_cast<DxcCreateInstanceProc>(reinterpret_cast<void*>(GetProcAddress(dll, "DxcCreateInstance"))) : nullptr;
    if (!create || FAILED(create(kCompilerClass, kCompiler3, reinterpret_cast<void**>(compiler_.put())))) {
      *why = "the shader compiler is missing or does not load: " + Narrow(path);
      return false;
    }
    Com<IDXGIFactory6> factory;
    if (FAILED(CreateDXGIFactory2(0, IID_PPV_ARGS(factory.put())))) { *why = "Direct3D 12 is not there"; return false; }
    for (UINT n = 0;; n++) {
      Com<IDXGIAdapter1> a;
      if (FAILED(factory->EnumAdapterByGpuPreference(n, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, IID_PPV_ARGS(a.put())))) break;
      DXGI_ADAPTER_DESC1 d = {};
      a->GetDesc1(&d);
      if (d.Flags & DXGI_ADAPTER_FLAG_SOFTWARE) continue;
      if (FAILED(D3D12CreateDevice(a.get(), D3D_FEATURE_LEVEL_12_0, IID_PPV_ARGS(device_.put())))) continue;
      D3D12_FEATURE_DATA_SHADER_MODEL m = {D3D_SHADER_MODEL_6_0};
      if (FAILED(device_->CheckFeatureSupport(D3D12_FEATURE_SHADER_MODEL, &m, sizeof m)) || m.HighestShaderModel < D3D_SHADER_MODEL_6_0) { device_ = {}; continue; }
      card = Narrow(d.Description);
      break;
    }
    if (!device_) { *why = "no graphics card with Direct3D 12 (shader model 6.0)"; return false; }

    D3D12_COMMAND_QUEUE_DESC qd = {};
    qd.Type = D3D12_COMMAND_LIST_TYPE_COMPUTE;
    Check(device_->CreateCommandQueue(&qd, IID_PPV_ARGS(queue_.put())), "command queue");
    Check(device_->CreateCommandAllocator(qd.Type, IID_PPV_ARGS(allocator_.put())), "command allocator");
    Check(device_->CreateCommandList(0, qd.Type, allocator_.get(), nullptr, IID_PPV_ARGS(list_.put())), "command list");
    Check(device_->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(fence_.put())), "fence");
    event_ = CreateEventW(nullptr, FALSE, FALSE, nullptr);
    timer_ = CreateWaitableTimerExW(nullptr, nullptr, CREATE_WAITABLE_TIMER_HIGH_RESOLUTION, TIMER_ALL_ACCESS);  // (null before Windows 10 1803)
    D3D12_QUERY_HEAP_DESC hd = {D3D12_QUERY_HEAP_TYPE_TIMESTAMP, 2 * kMostRuns, 0};
    Check(device_->CreateQueryHeap(&hd, IID_PPV_ARGS(clock_.put())), "clock");
    times_ = Resource(D3D12_HEAP_TYPE_READBACK, 16 * kMostRuns, D3D12_RESOURCE_STATE_COPY_DEST);
    Check(queue_->GetTimestampFrequency(&ticks_), "clock");

    D3D12_ROOT_PARAMETER p[1 + kSlots] = {};
    p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS;
    p[0].Constants = {0, 0, kConstants};
    for (int k = 0; k < kSlots; k++) {
      p[1 + k].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
      p[1 + k].Descriptor = {UINT(k), 0};
    }
    D3D12_ROOT_SIGNATURE_DESC rd = {1 + kSlots, p, 0, nullptr, D3D12_ROOT_SIGNATURE_FLAG_NONE};
    Com<ID3DBlob> blob, bad;
    Check(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, blob.put(), bad.put()), "root signature");
    Check(device_->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(root_.put())), "root signature");
    return true;
  }

  ~D3D12() override {
    if (queue_ && open_) { list_->Close(); open_ = false; }  // (after an exception)
    if (queue_) { queue_->Signal(fence_.get(), ++value_); if (fence_->GetCompletedValue() < value_ && SUCCEEDED(fence_->SetEventOnCompletion(value_, event_))) WaitForSingleObject(event_, 5000); }
    if (event_) CloseHandle(event_);
    if (timer_) CloseHandle(timer_);
  }

  Buffer Make(size_t floats, const float* data) override {
    Finish();
    Buffer b = -1;
    for (size_t i = 0; i < buffers_.size() && b < 0; i++) if (!buffers_[i]) b = int(i);
    if (b < 0) { b = int(buffers_.size()); buffers_.emplace_back(); }
    // (made new, a buffer is all 0)
    buffers_[b] = Resource(D3D12_HEAP_TYPE_DEFAULT, floats * 4, D3D12_RESOURCE_STATE_COMMON);
    if (data) Copy(b, floats, [&](float* there, size_t at, size_t n) { std::memcpy(there, data + at, n * 4); }, true);
    return b;
  }
  void Read(Buffer b, float* to, size_t floats) override {
    Finish();
    Copy(b, floats, [&](float* there, size_t at, size_t n) { std::memcpy(to + at, there, n * 4); }, false);
  }
  void Free(Buffer b) override { Finish(); buffers_.at(b) = {}; }

  Kernel Compile(const std::string& hlsl, const char* name) override {
    std::string text = std::string(kPrelude) + hlsl;
    if (!faultFrom.empty())
      if (const size_t at = text.find(faultFrom); at != std::string::npos) { text.replace(at, faultFrom.size(), faultTo); faults++; }
    for (size_t i = 0; i < kernels_.size(); i++) if (kernels_[i].text == text && kernels_[i].name == name) return int(i);
    // (-Gis: exactly the arithmetic that is written, nothing joined or re-ordered, so that it stays close to the processor's)
    const std::wstring entry = Widen(name);
    LPCWSTR args[] = {L"-E", entry.c_str(), L"-T", L"cs_6_0", L"-O3", L"-Gis", L"-WX"};
    DxcBuffer source = {text.data(), text.size(), 65001};
    Com<IDxcResult> made;
    Check(compiler_->Compile(&source, args, UINT(std::size(args)), nullptr, kResult, reinterpret_cast<void**>(made.put())), "shader compiler");
    HRESULT status = E_FAIL;
    made->GetStatus(&status);
    if (FAILED(status)) {
      Com<IDxcBlobUtf8> says;
      made->GetOutput(DXC_OUT_ERRORS, kUtf8, reinterpret_cast<void**>(says.put()), nullptr);
      throw std::runtime_error("shader " + std::string(name) + ": " + (says ? says->GetStringPointer() : "?"));
    }
    Com<IDxcBlob> code;
    Check(made->GetOutput(DXC_OUT_OBJECT, kBlob, reinterpret_cast<void**>(code.put()), nullptr), "shader compiler");
    D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {};
    pd.pRootSignature = root_.get();
    pd.CS = {code->GetBufferPointer(), code->GetBufferSize()};
    Program k;
    k.name = name; k.text = text;
    Check(device_->CreateComputePipelineState(&pd, IID_PPV_ARGS(k.state.put())), name);
    kernels_.push_back(std::move(k));
    return int(kernels_.size()) - 1;
  }

  void Run(Kernel k, std::initializer_list<Buffer> slots, const void* constants, size_t bytes, int nx, int nz) override {
    if (bytes % 4 || bytes / 4 + 4 > kConstants || slots.size() > kSlots) throw std::logic_error("Gpu::Run: too much");
    Program& p = kernels_.at(k);
    for (int row = 0; row < nz;) {
      // As many rows as fit into what is left of the portion; whole pieces of 8 (a group's side).
      const double left = portion - planned_, line = p.each * nx;
      int n = std::min(nz - row, std::max(8, int(std::min(1e9, left / line)) & ~7));
      if (runs_ && (n < std::min(nz - row, 64) || runs_ == kMostRuns)) { Finish(); continue; }
      const uint32_t size[4] = {uint32_t(nx), uint32_t(nz), uint32_t(row), uint32_t(n)};
      open_ = true;
      list_->SetComputeRootSignature(root_.get());
      list_->SetPipelineState(p.state.get());
      list_->SetComputeRoot32BitConstants(0, 4, size, 0);
      if (bytes) list_->SetComputeRoot32BitConstants(0, UINT(bytes / 4), constants, 4);
      int s = 0;
      for (Buffer b : slots) list_->SetComputeRootUnorderedAccessView(UINT(1 + s++), buffers_.at(b)->GetGPUVirtualAddress());
      list_->EndQuery(clock_.get(), D3D12_QUERY_TYPE_TIMESTAMP, UINT(2 * runs_));
      list_->Dispatch(UINT(nx + 7) / 8, UINT(n + 7) / 8, 1);
      D3D12_RESOURCE_BARRIER all = {};
      all.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;  // the next one waits until this one has written
      list_->ResourceBarrier(1, &all);
      list_->EndQuery(clock_.get(), D3D12_QUERY_TYPE_TIMESTAMP, UINT(2 * runs_ + 1));
      run_[runs_++] = {k, double(n) * nx};
      planned_ += line * n;
      row += n;
    }
  }

  void Finish() override {
    if (!open_) return;
    if (runs_) list_->ResolveQueryData(clock_.get(), D3D12_QUERY_TYPE_TIMESTAMP, 0, UINT(2 * runs_), times_.get(), 0);
    Submit();
    if (runs_) {
      uint64_t* t = nullptr;
      const D3D12_RANGE all = {0, size_t(16) * runs_}, none = {0, 0};
      Check(times_->Map(0, &all, reinterpret_cast<void**>(&t)), "clock");
      for (int r = 0; r < runs_; r++) {
        const double each = double(t[2 * r + 1] - t[2 * r]) * 1000 / double(ticks_) / run_[r].points;
        Program& p = kernels_[run_[r].kernel];
        p.each = p.seen ? std::max(each, 0.7 * p.each + 0.3 * each) : each * 1.5;  // slower counts at once, faster by and by
        p.seen = true;
      }
      const double ms = double(t[2 * runs_ - 1] - t[0]) * 1000 / double(ticks_);
      worked += ms;
      longest = std::max(longest, ms);
      portions++;
      times_->Unmap(0, &none);
    }
    runs_ = 0;
    planned_ = 0;
    Rest();
  }

 private:
  // (the system's plain sleep lasts up to 16 ms, whatever is asked)
  void Rest() {
    if (rest <= 0) return;
    LARGE_INTEGER t;
    t.QuadPart = -LONGLONG(rest * 10000);  // 100 ns each, from now
    if (timer_ && SetWaitableTimer(timer_, &t, 0, nullptr, nullptr, FALSE)) WaitForSingleObject(timer_, 1000);
    else std::this_thread::sleep_for(std::chrono::duration<double, std::milli>(rest));
  }
  static constexpr int kMostRuns = 256;
  struct Program { std::string name, text; Com<ID3D12PipelineState> state; double each = 4e-6; bool seen = false; };  // each: ms a point
  struct Ran { Kernel kernel; double points; };

  Com<ID3D12Resource> Resource(D3D12_HEAP_TYPE heap, size_t bytes, D3D12_RESOURCE_STATES state) {
    D3D12_HEAP_PROPERTIES hp = {};
    hp.Type = heap;
    D3D12_RESOURCE_DESC d = {};
    d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER;
    d.Width = std::max<size_t>(bytes, 16); d.Height = 1; d.DepthOrArraySize = 1; d.MipLevels = 1; d.SampleDesc.Count = 1;
    d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
    if (heap == D3D12_HEAP_TYPE_DEFAULT) d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
    Com<ID3D12Resource> r;
    Check(device_->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, state, nullptr, IID_PPV_ARGS(r.put())), "not enough memory");
    return r;
  }
  // In pieces of 16 MB: a short portion each.
  template <class F>
  void Copy(Buffer b, size_t floats, const F& move, bool up) {
    const size_t piece = size_t(4) << 20;
    Com<ID3D12Resource> between = Resource(up ? D3D12_HEAP_TYPE_UPLOAD : D3D12_HEAP_TYPE_READBACK, std::min(piece, floats) * 4, up ? D3D12_RESOURCE_STATE_GENERIC_READ : D3D12_RESOURCE_STATE_COPY_DEST);
    for (size_t at = 0; at < floats; at += piece) {
      const size_t n = std::min(piece, floats - at);
      float* there = nullptr;
      const D3D12_RANGE some = {0, n * 4}, none = {0, 0};
      auto access = [&] { Check(between->Map(0, up ? &none : &some, reinterpret_cast<void**>(&there)), "copy"); move(there, at, n); between->Unmap(0, up ? &some : &none); };
      if (up) access();
      open_ = true;  // (buffers begin and end every portion in the common state: no transitions needed)
      if (up) list_->CopyBufferRegion(buffers_.at(b).get(), at * 4, between.get(), 0, n * 4);
      else list_->CopyBufferRegion(between.get(), 0, buffers_.at(b).get(), at * 4, n * 4);
      Submit();
      if (!up) access();
    }
  }
  void Submit() {
    Check(list_->Close(), "command list");
    open_ = false;
    ID3D12CommandList* l = list_.get();
    queue_->ExecuteCommandLists(1, &l);
    Check(queue_->Signal(fence_.get(), ++value_), "queue");
    if (fence_->GetCompletedValue() < value_) {
      Check(fence_->SetEventOnCompletion(value_, event_), "wait");
      if (WaitForSingleObject(event_, 20000) != WAIT_OBJECT_0) throw std::runtime_error("the graphics card does not answer");
    }
    Check(device_->GetDeviceRemovedReason(), "it was reset by the system");
    Check(allocator_->Reset(), "command allocator");
    Check(list_->Reset(allocator_.get(), nullptr), "command list");
  }

  Com<IDxcCompiler3> compiler_;
  Com<ID3D12Device> device_;
  Com<ID3D12CommandQueue> queue_;
  Com<ID3D12CommandAllocator> allocator_;
  Com<ID3D12GraphicsCommandList> list_;
  Com<ID3D12Fence> fence_;
  Com<ID3D12QueryHeap> clock_;
  Com<ID3D12RootSignature> root_;
  Com<ID3D12Resource> times_;
  std::vector<Com<ID3D12Resource>> buffers_;
  std::vector<Program> kernels_;
  Ran run_[kMostRuns] = {};
  HANDLE event_ = nullptr, timer_ = nullptr;
  UINT64 value_ = 0, ticks_ = 1;
  int runs_ = 0;
  double planned_ = 0;
  bool open_ = false;
};
}  // namespace

std::unique_ptr<Gpu> Gpu::Open(const std::string& dxc, std::string* why) {
  try {
    auto g = std::make_unique<D3D12>();
    if (g->Start(dxc, why)) return g;
  } catch (const std::exception& e) {
    *why = e.what();
  }
  return nullptr;
}
#else
std::unique_ptr<Gpu> Gpu::Open(const std::string&, std::string* why) {
  *why = "the card's version needs Direct3D 12, which is Windows only";
  return nullptr;
}
#endif

void Worker::Choose(bool wanted, const std::string& dxc) {
  card = "processor";
  if (!wanted) return;
  gpu = Gpu::Open(dxc, &why);
  if (gpu) card = gpu->card;
}
namespace {
template <class F>
bool OnCard(Worker& by, const F& step) {
  if (!by.gpu) return false;
  try {
    step(*by.gpu);
    return true;
  } catch (const std::exception& e) {
    by.why = e.what();
    by.card = "processor (begun by " + by.card + ")";
    by.gpu.reset();
    std::printf("%s; the processor does it instead\n", by.why.c_str());
    return false;
  }
}
}  // namespace
void RunWater(Worker& by, const Json& settings, uint32_t seed, Land* land) {
  if (!settings.Flag("on", true)) return;
  const int storms = std::max(1, int(settings.Num("storms", 1)));  // each begins and ends dry, with its own `steps`
  const Json* between = settings.Find("between");                  // what stands too steep slides after each: the words of "gravity"
  for (int k = 0; k < storms; k++) {
    if (!OnCard(by, [&](Gpu& g) { WaterState none; RunWater(g, settings, seed + 7919 * k, land, &none); })) RunWater(settings, seed + 7919 * k, land);
    if (between) Slide(by, *between, land);
  }
}
void Slide(Worker& by, const Json& settings, Land* land) {
  if (!OnCard(by, [&](Gpu& g) { Slide(g, settings, land); })) Slide(settings, land);
}

}  // namespace terrain
