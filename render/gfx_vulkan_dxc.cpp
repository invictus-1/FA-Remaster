#include "gfx_vulkan_dxc.h"

#if defined(_WIN32)
#ifndef NOMINMAX
#define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#else
#include <dlfcn.h>
#endif

#include <algorithm>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cctype>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <functional>  // [snowhitch] (std::hash)
#include <map>
#include <mutex>
#include <set>
#include <thread>

#include "log_print.h"

namespace render::gfx {
// The interfaces have external linkage (not in the unnamed namespace below): their only implementations are in
// DXC's library, and with internal linkage and no overrider in this file an optimiser may take the pure calls
// for unreachable.
namespace dxc_abi {

// --- the part of DXC's interface used (dxcapi.h: IDxcCompiler3, IDxcResult, IDxcBlob) ---
struct Guid {
  uint32_t a;
  uint16_t b, c;
  uint8_t d[8];
};
constexpr Guid kClsidCompiler = {0x73e22d93, 0xe6ce, 0x47f3, {0xb5, 0xbf, 0xf0, 0x66, 0x4f, 0x39, 0xc1, 0xb0}};
constexpr Guid kIidCompiler3 = {0x228b4687, 0x5a6a, 0x4730, {0x90, 0x0c, 0x97, 0x02, 0xb2, 0x20, 0x3f, 0x54}};
constexpr Guid kIidResult = {0x58346cda, 0xdde7, 0x4497, {0x94, 0x61, 0x6f, 0x87, 0xaf, 0x5e, 0x06, 0x59}};

struct DxcUnknown {
  virtual int32_t QueryInterface(const Guid& iid, void** out) = 0;
  virtual uint32_t AddRef() = 0;
  virtual uint32_t Release() = 0;
  // (the same three entries on every platform: DXC's IUnknown outside Windows, WinAdapter.h, has had no virtual
  // destructor since v1.7.2212; older Linux and macOS builds, which had one, are not supported)
};
struct DxcBlob : DxcUnknown {
  virtual void* GetBufferPointer() = 0;
  virtual size_t GetBufferSize() = 0;
};
struct DxcBlobEncoding : DxcBlob {
  virtual int32_t GetEncoding(int32_t* known, uint32_t* codePage) = 0;
};
struct DxcOperationResult : DxcUnknown {
  virtual int32_t GetStatus(int32_t* status) = 0;
  virtual int32_t GetResult(DxcBlob** result) = 0;
  virtual int32_t GetErrorBuffer(DxcBlobEncoding** errors) = 0;
};
struct DxcSource {
  const void* ptr;
  size_t size;
  uint32_t encoding;  // 65001: UTF-8
};
struct DxcCompiler3 : DxcUnknown {
  virtual int32_t Compile(const DxcSource* source, const wchar_t** arguments, uint32_t argCount, void* includeHandler, const Guid& iid,
                          void** result) = 0;
  virtual int32_t Disassemble(const DxcSource* object, const Guid& iid, void** result) = 0;
};
using CreateInstanceFn = int32_t (*)(const Guid& clsid, const Guid& iid, void** out);

}  // namespace dxc_abi
using namespace dxc_abi;

namespace {

template <typename T>
struct Ref {
  T* p = nullptr;
  ~Ref() {
    if (p) p->Release();
  }
};

#if defined(_WIN32)
// dxcompiler.dll beside the program: the one place it is taken from (not the system's search path), so that
// whether the shaders are DXC's or Direct3D's own compiler's never depends on what else is on the system.
std::wstring DxcBeside() {
  wchar_t path[2 * MAX_PATH];
  const DWORD n = GetModuleFileNameW(nullptr, path, 2 * MAX_PATH);
  std::wstring p = n > 0 && n < 2 * MAX_PATH ? std::wstring(path, n) : std::wstring();
  const size_t slash = p.find_last_of(L"\\/");
  return (slash == std::wstring::npos ? std::wstring() : p.substr(0, slash + 1)) + L"dxcompiler.dll";
}
#endif

// [nodxc] (DxcLoad) why the library did not load, as the system said it (Windows: GetLastError's number; 0: it loaded,
// or was not tried yet)
unsigned long gDxcLoadError = 0;
// [cardlog] (ShaderCountsNow) shaders compiled, refused, and read back from a cache; and whether DXC is loaded
std::atomic<int> gCompiled{0}, gFailed{0}, gFromCache{0};
std::atomic<int> gCompiling{0};  // [firststart] (compiles running now)
std::atomic<bool> gDxcLoaded{false};

// DXC's DxcCreateInstance, the library loaded the first time it is asked for (null: not there).
CreateInstanceFn DxcCreate() {
  static const CreateInstanceFn create = [] {
    CreateInstanceFn fn = nullptr;
#if defined(_WIN32)
    if (HMODULE lib = LoadLibraryExW(DxcBeside().c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH)) {
      fn = reinterpret_cast<CreateInstanceFn>(reinterpret_cast<void*>(GetProcAddress(lib, "DxcCreateInstance")));
      if (!fn) gDxcLoadError = GetLastError();
    } else {
      gDxcLoadError = GetLastError();
    }
#elif defined(__APPLE__)
    if (void* lib = dlopen("libdxcompiler.dylib", RTLD_NOW | RTLD_LOCAL)) fn = reinterpret_cast<CreateInstanceFn>(dlsym(lib, "DxcCreateInstance"));
#else
    if (void* lib = dlopen("libdxcompiler.so", RTLD_NOW | RTLD_LOCAL)) fn = reinterpret_cast<CreateInstanceFn>(dlsym(lib, "DxcCreateInstance"));
#endif
    return fn;
  }();
  if (create) gDxcLoaded.store(true, std::memory_order_relaxed);  // [cardlog] (DxcPlace)
  return create;
}

// A compiler of its own (one is used by one thread at a time; null: DXC is not there).
DxcCompiler3* NewCompiler() {
  CreateInstanceFn create = DxcCreate();
  void* made = nullptr;
  return create && create(kClsidCompiler, kIidCompiler3, &made) >= 0 ? static_cast<DxcCompiler3*>(made) : nullptr;
}

// The compiler the backends' own thread uses.
DxcCompiler3* Compiler(std::string* error) {
  static DxcCompiler3* compiler = nullptr;
  static bool tried = false;
  if (tried) {
    if (!compiler && error) *error = "DXC (the shader compiler) could not be loaded";
    return compiler;
  }
  tried = true;
  compiler = NewCompiler();
  if (!compiler && error) *error = "DXC (the shader compiler, dxcompiler) not found beside the program";
  return compiler;
}

// The renderer's registers on Vulkan's descriptor sets (gfx_vulkan.cpp lays them out the same way):
// set 0: t0-t47 at 16-63, t0-t1 of space1 at 64-65 (and a compute shader's u0-u1 of space1 there too: card buffers it
// writes), s0-s5 at 66-71, a compute shader's u0-u15 at 80-95 (kVulkanBufferBinding, kVulkanSamplerBinding: gfx.h);
// set 1: b0-b3 at 0-3.
// The shader model: 6.0, every card's driver of the last years takes it; 6.5 for a shader that traces rays
// (RayQuery).
const wchar_t* ShaderProfile(const char* stage, bool rays) {
  if (std::strcmp(stage, "vs") == 0) return rays ? L"vs_6_5" : L"vs_6_0";
  if (std::strcmp(stage, "cs") == 0) return rays ? L"cs_6_5" : L"cs_6_0";
  return rays ? L"ps_6_5" : L"ps_6_0";
}

std::vector<std::wstring> Arguments(const char* entry, const char* stage, bool rays) {
  std::vector<std::wstring> a = {L"-spirv", L"-fspv-target-env=vulkan1.3", L"-fvk-use-dx-layout", L"-O3", L"-fspv-reflect",
                                 L"-HV", L"2018",  // (the shaders are written for Direct3D 12's compiler: HLSL before 2021's rules)
                                 L"-E"};
  a.push_back(std::wstring(entry, entry + std::strlen(entry)));
  a.push_back(L"-T");
  a.push_back(ShaderProfile(stage, rays));
  if (std::strcmp(stage, "vs") == 0) a.push_back(L"-fvk-invert-y");  // (Vulkan's y runs down the screen)
  // (a pixel's SV_Position.w is the distance's w in Direct3D, 1 / w in Vulkan: particles' soft edges read it)
  if (std::strcmp(stage, "ps") == 0) a.push_back(L"-fvk-use-dx-position-w");
  auto bind = [&](const std::wstring& reg, int space, int binding, int set) {
    a.push_back(L"-fvk-bind-register");
    a.push_back(reg);
    a.push_back(std::to_wstring(space));
    a.push_back(std::to_wstring(binding));
    a.push_back(std::to_wstring(set));
  };
  for (int i = 0; i < 4; ++i) bind(L"b" + std::to_wstring(i), 0, i, 1);
  for (int i = 0; i < kTextureSlots; ++i) bind(L"t" + std::to_wstring(i), 0, 16 + i, 0);  // (gfx.h; gfx_vulkan.cpp lays them out the same)
  for (int i = 0; i < 2; ++i) bind(L"t" + std::to_wstring(i), 1, kVulkanBufferBinding + i, 0);
  for (int i = 0; i < 6; ++i) bind(L"s" + std::to_wstring(i), 0, kVulkanSamplerBinding + i, 0);
  if (std::strcmp(stage, "cs") == 0) {  // (only compute shaders write; the others' arguments stay as they were)
    for (int i = 0; i < 16; ++i) bind(L"u" + std::to_wstring(i), 0, 80 + i, 0);
    // [gpuscenery] a card buffer written in a shader buffer's slot (gfx.h, BufferKind::Card): u0-u1 of space1, the same
    // storage buffers as t0-t1 of space1
    for (int i = 0; i < 2; ++i) bind(L"u" + std::to_wstring(i), 1, kVulkanBufferBinding + i, 0);
  }
  return a;
}

// [anyformat] DXC gives a compute shader's `RWTexture2D<float4>` the format Rgba32f (float2: Rg32f, float: R32f) whatever
// the image is, and Vulkan leaves open what is written to an image of another format (ours are RGBA8, RGBA16F, RG16F...).
// The images of floats are given no format here instead: the card then goes by the image's own. The whole numbers' keep
// theirs (theirs are right, and counting in them needs one). Done as a shader is read, not as it is compiled, so the kept
// and the shipped shaders stay the same files. A type may stand only once: those that differed by their format alone
// become one. Left as it was where the card cannot (StorageWithoutFormat): writing without a format is one of its features,
// reading another; where only the reading is missing, a type of which any image is read keeps its format. Whatever this does not
// know its way about in (an image that is not simply loaded and used, handed to a function, or counted in) stays as it was.
std::atomic<bool> gReadAnyFormat{false}, gWriteAnyFormat{false};

std::vector<uint32_t> WithoutImageFormats(const std::vector<uint32_t>& in) {
  if (!gWriteAnyFormat || in.size() < 5) return in;
  struct Type {
    uint32_t id;
    std::vector<uint32_t> kind;  // (its words without the format)
    bool given, read, written;   // it has a format; an image of it is read, is written
    bool counted = false;        // (atomics: they need the format)
  };
  std::vector<Type> types;               // the images of floats that are written (sampled 2)
  std::set<uint32_t> floats;             // the types of floats
  std::map<uint32_t, size_t> typeAt, imageOf;  // a type's id, an image loaded -> its place in `types`
  std::set<uint32_t> every, loaded;            // all types of images, all images loaded
  std::map<uint32_t, uint32_t> pointee, variables;  // a pointer's type -> what it points to, a variable -> its pointer's type
  bool mayRead = false, mayWrite = false;
  for (size_t at = 5; at < in.size();) {
    const uint32_t count = in[at] >> 16, op = in[at] & 0xffff;
    if (count == 0 || at + count > in.size()) return in;
    // (OpImageSparseRead; an OpTypeSampledImage of such a type; a type of an image given twice)
    if (op == 320 || (op == 27 && count >= 3 && typeAt.count(in[at + 2])) || (op == 25 && count >= 2 && every.count(in[at + 1]))) return in;
    if (op == 17 && count >= 2) mayRead = mayRead || in[at + 1] == 55, mayWrite = mayWrite || in[at + 1] == 56;  // OpCapability
    if (op == 22 && count >= 2) floats.insert(in[at + 1]);                                                      // OpTypeFloat
    if (op == 25 && count >= 9 && floats.count(in[at + 2]) && in[at + 7] == 2 && (in[at + 3] == 1 || in[at + 3] == 2)) {  // OpTypeImage
      const uint32_t id = in[at + 1];
      std::vector<uint32_t> kind(in.begin() + static_cast<std::ptrdiff_t>(at + 2), in.begin() + static_cast<std::ptrdiff_t>(at + count));
      kind[6] = 0;
      typeAt[id] = types.size();
      types.push_back({id, std::move(kind), in[at + 8] != 0, false, false});
    }
    if (op == 25 && count >= 2) every.insert(in[at + 1]);
    if (op == 32 && count >= 4) pointee[in[at + 1]] = in[at + 3];      // OpTypePointer
    if (op == 59 && count >= 4) variables[in[at + 2]] = in[at + 1];    // OpVariable
    if (op == 33)                                                      // OpTypeFunction
      for (uint32_t w = 2; w < count; ++w)
        if (typeAt.count(in[at + w])) return in;
    if (op == 60 && count >= 4) {                                      // OpImageTexelPointer
      const auto variable = variables.find(in[at + 3]);
      if (variable == variables.end()) return in;
      const auto type = typeAt.find(pointee[variable->second]);
      if (type != typeAt.end()) types[type->second].counted = true;
    }
    if (op == 61 && count >= 4 && every.count(in[at + 1])) loaded.insert(in[at + 2]);
    if ((op == 98 && count >= 4 && !loaded.count(in[at + 3])) || (op == 99 && count >= 4 && !loaded.count(in[at + 1]))) return in;
    if (op == 61 && count >= 4 && typeAt.count(in[at + 1])) imageOf[in[at + 2]] = typeAt[in[at + 1]];         // OpLoad
    if (op == 98 && count >= 4 && imageOf.count(in[at + 3])) types[imageOf[in[at + 3]]].read = true;      // OpImageRead
    if (op == 99 && count >= 4 && imageOf.count(in[at + 1])) types[imageOf[in[at + 1]]].written = true;   // OpImageWrite
    at += count;
  }
  std::set<uint32_t> images;                        // the types that lose their format
  std::map<std::vector<uint32_t>, uint32_t> first;  // such a type's words -> the first of them
  std::map<uint32_t, uint32_t> same;                // a later one of them -> the first
  bool changed = false, reads = false, writes = false;
  for (const Type& t : types) {
    if (t.counted || (t.read && !gReadAnyFormat)) continue;
    changed = changed || t.given, reads = reads || t.read, writes = writes || t.written;
    images.insert(t.id);
    const auto put = first.insert({t.kind, t.id});
    if (!put.second) same[t.id] = put.first->second;
  }
  if (!changed) return in;
  std::vector<uint32_t> out(in.begin(), in.begin() + 5);
  out.reserve(in.size() + 4);
  if (reads && !mayRead) out.insert(out.end(), {(2u << 16) | 17u, 55u});     // StorageImageReadWithoutFormat
  if (writes && !mayWrite) out.insert(out.end(), {(2u << 16) | 17u, 56u});   // StorageImageWriteWithoutFormat
  for (size_t at = 5; at < in.size(); at += in[at] >> 16) {
    const uint32_t count = in[at] >> 16, op = in[at] & 0xffff;
    if (count >= 2 && same.count(in[at + 1]) && (op == 5 || op == 71 || op == 25)) continue;  // its name, decorations, itself
    const size_t to = out.size();
    out.insert(out.end(), in.begin() + static_cast<std::ptrdiff_t>(at), in.begin() + static_cast<std::ptrdiff_t>(at + count));
    if (op == 25 && count >= 9 && images.count(in[at + 1])) out[to + 8] = 0;
    // where a type stands in an instruction: from which word to which
    uint32_t from = 0, end = 0;
    if (op == 32) from = 3, end = 4;                               // OpTypePointer
    else if (op == 28 || op == 29) from = 2, end = 3;              // OpTypeArray, OpTypeRuntimeArray
    else if (op == 30 || op == 33) from = 2, end = count;          // OpTypeStruct, OpTypeFunction
    else if (op == 1 || op == 54 || op == 55 || op == 57 || op == 61 || op == 81 || op == 83 || op == 169 || op == 245)
      from = 1, end = 2;                                           // OpUndef, OpFunction, its parameter, its call, OpLoad, a part, a copy, OpSelect, OpPhi
    for (uint32_t w = from; w < end && w < count; ++w) {
      const auto one = same.find(out[to + w]);
      if (one != same.end()) out[to + w] = one->second;
    }
  }
  return out;
}

// SPIR-V: the vertex inputs' semantics and locations read (DXC's -fspv-reflect decorations), then those
// decorations and their extensions taken out again (not every driver takes them); and the textures of
// set 0 (and the ray tracing scenes there) with how many each binding holds.
bool Reflect(const std::vector<uint32_t>& made, SpirvShader* out) {
  if (made.size() < 5 || made[0] != 0x07230203u) return false;
  // (every shader ends with OpFunctionEnd. A kept file cut short between two instructions read as a whole one, and the
  // driver fell over it at every start: it is made anew, as one cut within an instruction always was)
  if (made.back() != ((1u << 16) | 56u)) return false;
  const std::vector<uint32_t> in = WithoutImageFormats(made);  // [anyformat]
  std::vector<std::pair<uint32_t, uint32_t>> locations;      // id, location
  std::vector<std::pair<uint32_t, std::string>> semantics;   // id, semantic
  std::vector<uint32_t> inputIds;
  std::map<uint32_t, uint32_t> bindings, sets, pointee, arrays, constants;  // id -> binding, set, type, length id, value
  std::map<uint32_t, uint32_t> images;  // image type id -> SpirvImage::Kind
  std::vector<uint32_t> resources;      // variables of resources
  std::set<uint32_t> wanted, there;     // the functions entered or called, those that are in the file
  out->words.assign(in.begin(), in.begin() + 5);
  for (size_t at = 5; at < in.size();) {
    const uint32_t count = in[at] >> 16, op = in[at] & 0xffff;
    if (count == 0 || at + count > in.size()) return false;
    if (op == 15 && count >= 3) wanted.insert(in[at + 2]);  // OpEntryPoint
    if (op == 57 && count >= 4) wanted.insert(in[at + 3]);  // OpFunctionCall
    if (op == 54 && count >= 3) there.insert(in[at + 2]);   // OpFunction
    auto text = [&](size_t from) {
      std::string s;
      for (size_t w = from; w < at + count; ++w)
        for (int b = 0; b < 4; ++b) {
          const char c = static_cast<char>((in[w] >> (8 * b)) & 0xff);
          if (!c) return s;
          s.push_back(c);
        }
      return s;
    };
    bool keep = true;
    if (op == 71 && count >= 4 && in[at + 2] == 30) locations.push_back({in[at + 1], in[at + 3]});  // OpDecorate Location
    if (op == 59 && count >= 4 && in[at + 3] == 1) inputIds.push_back(in[at + 2]);                  // OpVariable Input
    if (op == 71 && count >= 4 && in[at + 2] == 33) bindings[in[at + 1]] = in[at + 3];              // OpDecorate Binding
    if (op == 71 && count >= 4 && in[at + 2] == 34) sets[in[at + 1]] = in[at + 3];                  // OpDecorate DescriptorSet
    if (op == 59 && count >= 4 && in[at + 3] == 0) {                                                // OpVariable UniformConstant
      resources.push_back(in[at + 2]);
      pointee[in[at + 2]] = in[at + 1];
    }
    if (op == 32 && count >= 4) pointee[in[at + 1]] = in[at + 3];                                   // OpTypePointer
    if (op == 28 && count >= 4) arrays[in[at + 1]] = in[at + 3];                                    // OpTypeArray
    if (op == 43 && count >= 4) constants[in[at + 2]] = in[at + 3];                                 // OpConstant
    if (op == 25 && count >= 9) {                                                                   // OpTypeImage: dim, depth, arrayed, multi-sampled, sampled
      const uint32_t dim = in[at + 3];  // (1 two dimensions, 2 three, 3 a cube)
      images[in[at + 1]] = in[at + 7] == 2 ? (dim == 2 ? SpirvImage::StorageVolume : SpirvImage::Storage)  // (sampled 2: written, a storage image)
                           : dim == 3      ? SpirvImage::Cube
                           : dim == 2      ? SpirvImage::Volume
                           : in[at + 6]    ? SpirvImage::MultiSample
                           : in[at + 5]    ? SpirvImage::Array
                                           : SpirvImage::Plain;
    }
    if (op == 5341 && count >= 2) images[in[at + 1]] = SpirvImage::Scene;  // OpTypeAccelerationStructureKHR (a scene, RayQuery's)
    if (op == 5632 || op == 5633) {  // OpDecorateString, OpMemberDecorateString (UserSemantic, UserTypeGOOGLE)
      if (op == 5632 && count >= 4 && in[at + 2] == 5635) {
        std::string s = text(at + 3);
        for (char& c : s) c = static_cast<char>(std::toupper(static_cast<unsigned char>(c)));
        semantics.push_back({in[at + 1], s});
      }
      keep = false;
    }
    if (op == 10) {  // OpExtension
      const std::string name = text(at + 1);
      if (name == "SPV_GOOGLE_hlsl_functionality1" || name == "SPV_GOOGLE_user_type") keep = false;
    }
    if (keep) out->words.insert(out->words.end(), in.begin() + static_cast<std::ptrdiff_t>(at), in.begin() + static_cast<std::ptrdiff_t>(at + count));
    at += count;
  }
  for (const auto& s : semantics) {
    bool input = false;
    for (uint32_t id : inputIds) input = input || id == s.first;
    if (!input) continue;
    for (const auto& l : locations)
      if (l.first == s.first) {
        std::string semantic = s.second;
        if (semantic.empty() || !std::isdigit(static_cast<unsigned char>(semantic.back()))) semantic += "0";
        out->inputs.push_back({semantic, l.second});
      }
  }
  for (uint32_t f : wanted)  // (cut short behind an earlier function's end)
    if (!there.count(f)) return false;
  for (uint32_t v : resources) {
    if (!bindings.count(v) || (sets.count(v) && sets[v] != 0)) continue;
    uint32_t type = pointee.count(v) && pointee.count(pointee[v]) ? pointee[pointee[v]] : 0;  // (variable -> pointer -> type)
    uint32_t n = 1;
    if (arrays.count(type)) {
      n = constants.count(arrays[type]) ? constants[arrays[type]] : 1;
      // (the array's element type: the instruction's second word)
      for (size_t at = 5; at < in.size(); at += in[at] >> 16)
        if ((in[at] & 0xffff) == 28 && in[at + 1] == type) {
          type = in[at + 2];
          break;
        }
    }
    if (images.count(type)) out->images.push_back({bindings[v], n, images[type]});
  }
  return true;
}

// [dxctag] The compiler library's part in a kept file's name: nothing for the library the builds are shipped with (what every
// player's cache was made with so far, and the shipped shaders' names), a mark of its own for any other: what one compiler made
// is not taken for another's, and nobody's files have to be cleared. Told by the file's size and its two ends (the build's own
// stamps stand there), read once.
struct DxcFile {
  uint64_t size, ends;
};
constexpr DxcFile kShippedDxc[] = {
    {22274872u, 0x92952958ca44bf5bull},  // Windows, dxcompiler.dll, since 1.0
    {31792000u, 0x6b083d6e74319aadull},  // Linux, libdxcompiler.so, since 1.0
};
const std::string& DxcTag() {
  static const std::string tag = [] {
#if defined(_WIN32)
    FILE* f = _wfopen(DxcBeside().c_str(), L"rb");
#else
    Dl_info of{};
    const CreateInstanceFn create = DxcCreate();
    FILE* f = create && dladdr(reinterpret_cast<void*>(create), &of) && of.dli_fname ? fopen(of.dli_fname, "rb") : nullptr;
#endif
    if (!f) return std::string();  // (no compiler: only what is there already can be used)
    constexpr long kEnd = 65536;
    std::vector<uint8_t> part(static_cast<size_t>(kEnd));
    uint64_t h = 1469598103934665603ull;
    auto mix = [&](long at) {
      fseek(f, at, SEEK_SET);
      const size_t n = fread(part.data(), 1, part.size(), f);
      for (size_t i = 0; i < n; ++i) h = (h ^ part[i]) * 1099511628211ull;
    };
    fseek(f, 0, SEEK_END);
    const long size = ftell(f);
    mix(0);
    mix(std::max(0L, size - kEnd));
    fclose(f);
    for (const DxcFile& k : kShippedDxc)
      if (k.size == static_cast<uint64_t>(size) && k.ends == h) return std::string();
    printf("render: shaders: the compiler library is not the one the builds come with (%ld bytes, %016llx): what it compiles is kept under names of its own\n", size,
           static_cast<unsigned long long>(h));
    char name[24];
    snprintf(name, sizeof name, "-%08x", static_cast<unsigned>(h ^ (h >> 32)));
    return std::string(name);
  }();
  return tag;
}

// The file a compile is kept in, under a hash of everything that goes into it (empty: none kept).
std::string CacheFile(const std::string& cacheDir, const char* version, const std::string& source, const std::vector<std::wstring>& args,
                      const char* extension) {
  if (cacheDir.empty()) return {};
  uint64_t h = 1469598103934665603ull;
  auto mix = [&h](const void* data, size_t size) {
    for (size_t i = 0; i < size; ++i) h = (h ^ static_cast<const uint8_t*>(data)[i]) * 1099511628211ull;
  };
  mix(version, std::strlen(version) + 1);
  mix(source.data(), source.size());
  // (each character as two bytes, low one first, then a nought: the bytes of a wchar_t on Windows, whatever a wchar_t is here.
  // The shipped compiled shaders are made on Windows: with Linux's four bytes a character no name of theirs was ever found)
  for (const std::wstring& a : args)
    for (size_t i = 0; i <= a.size(); ++i) {
      const uint32_t c = i < a.size() ? static_cast<uint32_t>(a[i]) : 0;
      const uint8_t two[2] = {static_cast<uint8_t>(c & 0xff), static_cast<uint8_t>((c >> 8) & 0xff)};
      mix(two, sizeof two);
    }
  char name[64];
  snprintf(name, sizeof name, "%016llx%s.%s", static_cast<unsigned long long>(h), DxcTag().c_str(), extension);  // [dxctag]
  return cacheDir + "/" + name;
}

bool ReadWhole(const std::string& path, std::vector<uint8_t>* out);
// [firststart] (gfx_vulkan_dxc.h) the shipped folder; a cached shader read from there, else from the player's cache under
// the same name ([shippedfirst]); whether one of the two has it
std::string gShipped;
std::mutex gDistrustedLock;
std::set<std::string> gDistrusted;  // [lightcheck] (ForgetDxil: once a run; the shipped copy is not taken again either)
std::set<std::string> gDamaged;     // (of them, those not written anew yet: not read, even where the file could not be removed)
bool Damaged(const std::string& cached) {
  std::lock_guard<std::mutex> lock(gDistrustedLock);
  return gDamaged.count(cached) != 0;
}
std::string ShippedName(const std::string& cached) {
  if (gShipped.empty() || cached.empty()) return {};
  {  // [lightcheck]
    std::lock_guard<std::mutex> lock(gDistrustedLock);
    if (gDistrusted.count(cached)) return {};
  }
  const size_t slash = cached.find_last_of("/\\");
  std::string name = slash == std::string::npos ? cached : cached.substr(slash + 1);
  if (const size_t tag = name.find('-'); tag != std::string::npos) name.erase(tag, name.find('.') - tag);  // [dxctag] (theirs have none)
  return gShipped + "/" + name;
}
// [cacheclean] a cached shader that is read is dated today (once a day at most): TidyShaderCache goes by that date
void DateRead(const std::string& cached) {
  std::error_code ec;
  const std::filesystem::path p(cached);
  const auto now = std::filesystem::file_time_type::clock::now();
  const auto was = std::filesystem::last_write_time(p, ec);
  if (!ec && now - was > std::chrono::hours(24)) std::filesystem::last_write_time(p, now, ec);
}
// [shippedfirst] Whether a compiled shader's file looks whole: it starts as one, DXIL says its own size and does not end in
// noughts alone (a power cut's; those shipped end in 12 at most), SPIR-V ends with its last function's end.
bool LooksWhole(const std::vector<uint8_t>& b) {
  uint32_t word = 0;
  if (b.size() < 64) return false;
  if (std::memcmp(b.data(), "DXBC", 4) == 0) {
    std::memcpy(&word, b.data() + 24, 4);
    return word == b.size() && std::any_of(b.end() - 64, b.end(), [](uint8_t v) { return v != 0; });
  }
  std::memcpy(&word, b.data(), 4);
  if (word != 0x07230203u || b.size() % 4 != 0) return false;
  std::memcpy(&word, b.data() + b.size() - 4, 4);
  return word == ((1u << 16) | 56u);
}
// [shippedfirst] The shipped one comes first, the player's own only where none is shipped (or it is not whole): 1.0 kept what ANY
// compiler library made under plain names, so a store filled then may hold another library's under the name of a shipped one.
bool ReadCached(const std::string& cached, std::vector<uint8_t>* out) {
  const std::string shipped = ShippedName(cached);
  if (!shipped.empty() && ReadWhole(shipped, out) && LooksWhole(*out)) return true;
  return !Damaged(cached) && ReadWhole(cached, out) && (DateRead(cached), true);
}
bool CachedThere(const std::string& cached) {
  for (const std::string& path : {cached, ShippedName(cached)}) {
    if (path.empty() || Damaged(path)) continue;
    if (FILE* f = fopen(path.c_str(), "rb")) {
      fclose(f);
      return true;
    }
  }
  return false;
}

bool ReadWhole(const std::string& path, std::vector<uint8_t>* out) {
  FILE* f = fopen(path.c_str(), "rb");
  if (!f) return false;
  fseek(f, 0, SEEK_END);
  const long size = ftell(f);
  fseek(f, 0, SEEK_SET);
  out->resize(size > 0 ? static_cast<size_t>(size) : 0);
  const bool read = !out->empty() && fread(out->data(), 1, out->size(), f) == out->size();
  fclose(f);
  return read;
}

// (under another name first: a half-written file is never read; [snowhitch] a name of the writing thread's own, as two threads
// may keep the same shader at once: the frames' and the device's own, Device::BeginBackgroundPipelines)
// [keptrace] A kept file that is there is NEVER taken away while it holds these bytes. It was "remove the kept file, then
// rename": between the two the file was not there, and a second thread that had just kept the same shader (many
// pipelines share a vertex shader) and read it back in that moment found nothing: the device's own thread then said "its
// shaders could not be compiled on the device's own thread" and the pipeline was made on the frames' thread (a cold
// cache only; seen on both backends). Tried with two writers and a reader (_scratch/render/t1117/race, 10 s): the old
// way, 60 % of the reads found no file; Windows' rename OVER the kept file, still 10 % (it is one step for the disk, not
// for a reader opening the file meanwhile); this way, none of 80,000. So on Windows: renamed into place only where no
// file is there; where one is, it is read: the same bytes (the usual case, by its name), it stays and the new one is
// dropped; other bytes (a file cut short by a crash), it is replaced. Elsewhere rename replaces without a gap by itself.
void WriteWhole(const std::string& path, const void* data, size_t size) {
  const std::string part = path + ".part" + std::to_string(std::hash<std::thread::id>{}(std::this_thread::get_id()) % 1000000007u);
  if (FILE* f = fopen(part.c_str(), "wb")) {
    const bool ok = fwrite(data, 1, size, f) == size;
    fclose(f);
#if defined(_WIN32)
    bool placed = ok && MoveFileExA(part.c_str(), path.c_str(), 0) != 0;  // (not over a file that is there)
    bool same = false;
    if (ok && !placed) {
      std::vector<uint8_t> kept;
      same = ReadWhole(path, &kept) && kept.size() == size && std::memcmp(kept.data(), data, size) == 0;
      if (!same) placed = MoveFileExA(part.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != 0;
    }
#else
    const bool same = false, placed = ok && std::rename(part.c_str(), path.c_str()) == 0;
#endif
    if (!placed) std::remove(part.c_str());
    if (placed || same) {  // [lightcheck] (whole again, or the same bytes were there)
      std::lock_guard<std::mutex> lock(gDistrustedLock);
      gDamaged.erase(path);
    }
  }
}

// [compileonce] A shader being compiled now, by the file it is kept in. Pipelines that differ only in their state share their
// shaders, and the device makes several at once: each found the cache empty and compiled the same shader again (a first start
// on Linux, 2026-12-20: 39 compiles for 18 shaders, the longest six times over). The others now wait here until the first
// is done; each must then look into the cache again before it compiles. One that has waited takes no turn: where the first
// left nothing (a shader refused, a cache that cannot be written), all the others compile at once, as before. A thread holds
// one turn at a time and asks for no other while it does, so none can wait for each other in a ring.
class CompileTurn {
 public:
  explicit CompileTurn(const std::string& file) : file_(file) {  // (empty: no cache, nothing to share)
    if (file_.empty()) return;
    std::unique_lock<std::mutex> hold(Lock());
    taken_ = Running().insert(file_).second;
    if (!taken_) Done().wait(hold, [this] { return Running().count(file_) == 0; });
  }
  ~CompileTurn() {
    if (!taken_) return;
    {
      std::lock_guard<std::mutex> hold(Lock());
      Running().erase(file_);
    }
    Done().notify_all();
  }
  CompileTurn(const CompileTurn&) = delete;
  CompileTurn& operator=(const CompileTurn&) = delete;

 private:
  // (never destroyed: a thread of the device's own may still compile while the program ends)
  static std::mutex& Lock() {
    static auto* lock = new std::mutex;
    return *lock;
  }
  static std::condition_variable& Done() {
    static auto* done = new std::condition_variable;
    return *done;
  }
  static std::set<std::string>& Running() {
    static auto* running = new std::set<std::string>;
    return *running;
  }
  std::string file_;
  bool taken_ = false;
};

// DXC run on `source` with `args`: what it made in `out`, or false with its messages in `error`
// (`missing`: DXC itself is not there).
bool RunWith(DxcCompiler3* compiler, const std::string& source, const std::vector<std::wstring>& args, std::vector<uint8_t>* out,
             std::string* error);
// [firststart] RunWith, counted as a compile running now (ShaderCounts::compiling) and told where asked: every compile
// goes through here, those made ahead at the opening on several threads too (Prewarm).
// (checks) MOHO64_LOG_SHADER_COMPILES: a line for each shader compiled (its entry, its kind, how long, the source's size
// and hash), to learn what a start still compiles although compiled shaders were shipped with the build
bool RunCounted(DxcCompiler3* compiler, const std::string& source, const std::vector<std::wstring>& args, std::vector<uint8_t>* out,
                std::string* error) {
  ++gCompiling;
  const auto began = std::chrono::steady_clock::now();
  const bool made = RunWith(compiler, source, args, out, error);
  --gCompiling;
  static const bool tell = getenv("MOHO64_LOG_SHADER_COMPILES") != nullptr;
  // (checks) MOHO64_DUMP_SHADER_SOURCES=<folder>: each compiled shader's source written there as <hash>.hlsl (the hash
  // the line above prints), so that two programs' sources of one kind can be laid side by side: which switch makes
  // the variant one of them compiles and the other never does
  static const char* const dump = getenv("MOHO64_DUMP_SHADER_SOURCES");
  if (dump && *dump) {
    char name[40];
    snprintf(name, sizeof name, "/%016llx.hlsl", static_cast<unsigned long long>(std::hash<std::string>{}(source)));
    const std::string file = std::string(dump) + name;
    if (FILE* there = fopen(file.c_str(), "rb")) fclose(there);
    else if (FILE* f = fopen(file.c_str(), "wb")) {
      fwrite(source.data(), 1, source.size(), f);
      fclose(f);
    }
  }
  if (tell) {
    std::string entry, kind;
    for (size_t i = 0; i + 1 < args.size(); ++i) {
      std::string* into = args[i] == L"-E" ? &entry : args[i] == L"-T" ? &kind : nullptr;
      if (into)
        for (wchar_t c : args[i + 1]) into->push_back(static_cast<char>(c));
    }
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
    printf("render: shader compiled: %s (%s) in %.0f ms, source of %zu bytes, hash %016llx%s\n", entry.c_str(), kind.c_str(), ms, source.size(),
           static_cast<unsigned long long>(std::hash<std::string>{}(source)), made ? "" : " (FAILED)");
  }
  return made;
}
bool Run(const std::string& source, const std::vector<std::wstring>& args, std::vector<uint8_t>* out, std::string* error, bool* missing) {
  DxcCompiler3* compiler = Compiler(error);
  if (!compiler) {
    if (missing) *missing = true;
    return false;
  }
  const bool made = RunCounted(compiler, source, args, out, error);  // ([firststart])
  ++(made ? gCompiled : gFailed);  // [cardlog]
  return made;
}
// (the same with a given compiler)
bool RunWith(DxcCompiler3* compiler, const std::string& source, const std::vector<std::wstring>& args, std::vector<uint8_t>* out,
             std::string* error) {
  std::vector<const wchar_t*> argv;
  for (const std::wstring& a : args) argv.push_back(a.c_str());
  DxcSource src{source.data(), source.size(), 65001};
  Ref<DxcOperationResult> result;
  void* made = nullptr;
  if (compiler->Compile(&src, argv.data(), static_cast<uint32_t>(argv.size()), nullptr, kIidResult, &made) < 0 || !made) {
    if (error) *error = "DXC did not run";
    return false;
  }
  result.p = static_cast<DxcOperationResult*>(made);
  int32_t status = -1;
  result.p->GetStatus(&status);
  if (status < 0) {
    Ref<DxcBlobEncoding> errors;
    result.p->GetErrorBuffer(&errors.p);
    if (error)
      *error = errors.p && errors.p->GetBufferSize() ? std::string(static_cast<const char*>(errors.p->GetBufferPointer()), errors.p->GetBufferSize())
                                                     : std::string("DXC failed");
    return false;
  }
  Ref<DxcBlob> blob;
  result.p->GetResult(&blob.p);
  if (!blob.p || blob.p->GetBufferSize() < 20) {
    if (error) *error = "DXC gave nothing";
    return false;
  }
  const uint8_t* bytes = static_cast<const uint8_t*>(blob.p->GetBufferPointer());
  out->assign(bytes, bytes + blob.p->GetBufferSize());
  return true;
}

}  // namespace

bool CompileSpirv(const std::string& source, const char* entry, const char* stage, const std::string& cacheDir, SpirvShader* out,
                  std::string* error) {
  const std::vector<std::wstring> args = Arguments(entry, stage, source.find("RayQuery") != std::string::npos);
  // kept from an earlier run when nothing that goes into it has changed
  const std::string cached = CacheFile(cacheDir, "dxc-spirv/2", source, args, "spv");
  std::vector<uint8_t> bytes;
  auto words = [&bytes] {
    std::vector<uint32_t> w(bytes.size() / 4);
    std::memcpy(w.data(), bytes.data(), w.size() * 4);
    return w;
  };
  auto kept = [&] { return !cached.empty() && ReadCached(cached, &bytes) && Reflect(words(), out); };
  if (kept()) return ++gFromCache, true;  // ([cardlog]; [firststart])
  *out = SpirvShader{};
  const CompileTurn turn(cached);  // [compileonce]
  if (kept()) return ++gFromCache, true;
  *out = SpirvShader{};
  if (!Run(source, args, &bytes, error, nullptr)) return false;
  if (!Reflect(words(), out)) {
    if (error) *error = "Vulkan: DXC's SPIR-V could not be read";
    return false;
  }
  if (!cached.empty()) WriteWhole(cached, bytes.data(), bytes.size() / 4 * 4);
  return true;
}

namespace {

std::vector<std::wstring> DxilArguments(const std::string& source, const char* entry, const char* stage) {
  std::vector<std::wstring> args = {L"-O3", L"-HV", L"2018", L"-E"};  // (HLSL 2018's rules, as for Vulkan)
  args.push_back(std::wstring(entry, entry + std::strlen(entry)));
  args.push_back(L"-T");
  args.push_back(ShaderProfile(stage, source.find("RayQuery") != std::string::npos));
  return args;
}

// (signed: the container's digest, the 16 bytes after "DXBC", is all nought where nothing signed it, and
// Direct3D 12 takes no shader that is not; DXC of 2026 signs by itself, older ones through dxil.dll)
bool IsSigned(const std::vector<uint8_t>& code) {
  if (code.size() < 20 || std::memcmp(code.data(), "DXBC", 4) != 0) return false;
  for (size_t i = 4; i < 20; ++i)
    if (code[i]) return true;
  return false;
}

// The jobs the cache lacks, compiled on several threads at once (each with a compiler of its own) and kept, as
// CompileSpirv (`spirv`) or CompileDxil would keep them. Only to fill the cache: what fails here is compiled again,
// with its messages, by the caller's own CompileSpirv / CompileDxil.
void Prewarm(const std::vector<ShaderJob>& jobs, const std::string& cacheDir, bool spirv) {
  if (cacheDir.empty() || !DxcCreate()) return;
  struct Work {
    const ShaderJob* job;
    std::vector<std::wstring> args;
    std::string file;
  };
  std::vector<Work> work;
  std::set<std::string> seen;  // (the same shader asked for by several pipelines: compiled once)
  for (const ShaderJob& j : jobs) {
    Work w{&j, spirv ? Arguments(j.entry.c_str(), j.stage.c_str(), j.source.find("RayQuery") != std::string::npos)
                     : DxilArguments(j.source, j.entry.c_str(), j.stage.c_str()),
           {}};
    w.file = CacheFile(cacheDir, spirv ? "dxc-spirv/2" : "dxc-dxil/1", j.source, w.args, spirv ? "spv" : "dxil");
    if (w.file.empty() || !seen.insert(w.file).second) continue;
    if (CachedThere(w.file)) continue;  // (kept already, or shipped: [firststart])
    work.push_back(std::move(w));
  }
  if (work.empty()) return;
  const unsigned threads = std::clamp(std::thread::hardware_concurrency(), 1u, static_cast<unsigned>(work.size()));
  std::atomic<size_t> next{0};
  auto run = [&] {
    DxcCompiler3* compiler = NewCompiler();
    if (!compiler) return;
    std::vector<uint8_t> out;
    std::string error;
    for (size_t i; (i = next.fetch_add(1)) < work.size();) {
      const Work& w = work[i];
      out.clear();
      const CompileTurn turn(w.file);  // [compileonce]
      if (CachedThere(w.file)) continue;
      if (!RunCounted(compiler, w.job->source, w.args, &out, &error)) continue;  // (compiled again by its pipeline: counted there)
      ++gCompiled;  // [cardlog]
      if (spirv) WriteWhole(w.file, out.data(), out.size() / 4 * 4);
      else if (IsSigned(out)) WriteWhole(w.file, out.data(), out.size());
    }
    compiler->Release();
  };
  std::vector<std::thread> pool;
  for (unsigned t = 1; t < threads; ++t) pool.emplace_back(run);
  run();
  for (std::thread& t : pool) t.join();
}

}  // namespace

bool DxcPresent() {
#if defined(_WIN32)
  return GetFileAttributesW(DxcBeside().c_str()) != INVALID_FILE_ATTRIBUTES;
#else
  return true;  // (dlopen's own search decides, at the first shader compiled)
#endif
}

// [nodxc] (gfx_vulkan_dxc.h)
bool DxcLoad(std::string* where, std::string* why) {
#if defined(_WIN32)
  const std::wstring path = DxcBeside();
  if (where) {
    const int n = WideCharToMultiByte(CP_UTF8, 0, path.c_str(), static_cast<int>(path.size()), nullptr, 0, nullptr, nullptr);
    where->assign(static_cast<size_t>(std::max(n, 0)), '\0');
    if (n > 0) WideCharToMultiByte(CP_UTF8, 0, path.c_str(), static_cast<int>(path.size()), where->data(), n, nullptr, nullptr);
  }
  if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {  // (said without trying: the usual case, a file not copied)
    if (why) *why = "the file is not there";
    return false;
  }
  if (DxcCreate()) return true;
  if (why) {
    char buf[96];
    snprintf(buf, sizeof buf, "the file is there and Windows could not load it (error %lu)", gDxcLoadError);
    *why = buf;
  }
  return false;
#else
#if defined(__APPLE__)
  if (where) *where = "libdxcompiler.dylib";
#else
  if (where) *where = "libdxcompiler.so";
#endif
  if (DxcCreate()) return true;
  if (why) *why = "the system's library search did not find it, or could not load it";
  return false;
#endif
}

bool CompileDxil(const std::string& source, const char* entry, const char* stage, const std::string& cacheDir, std::vector<uint8_t>* out,
                 std::string* error, bool* missing) {
  const std::vector<std::wstring> args = DxilArguments(source, entry, stage);
  const std::string cached = CacheFile(cacheDir, "dxc-dxil/1", source, args, "dxil");
  auto kept = [&] { return !cached.empty() && ReadCached(cached, out) && IsSigned(*out); };
  if (kept()) return ++gFromCache, true;  // ([cardlog]; [firststart])
  const CompileTurn turn(cached);  // [compileonce]
  if (kept()) return ++gFromCache, true;
  if (!Run(source, args, out, error, missing)) return false;
  if (!IsSigned(*out)) {
    if (error) *error = "DXC's shaders come out unsigned (an older DXC needs its dxil.dll beside the program)";
    if (missing) *missing = true;
    return false;
  }
  if (!cached.empty()) WriteWhole(cached, out->data(), out->size());
  return true;
}

// [cardlog] (gfx_vulkan_dxc.h)
void StorageWithoutFormat(bool read, bool write) {  // [anyformat] (gfx_vulkan_dxc.h)
  // (checks) MOHO64_IMAGE_FORMATS=1: as on a card that cannot read without a format; 2: nor write (the shaders as compiled)
  const char* less = getenv("MOHO64_IMAGE_FORMATS");
  const int without = less ? std::atoi(less) : 0;
  gReadAnyFormat = read && without < 1;
  gWriteAnyFormat = write && without < 2;
}

void SetShippedShaderCache(const std::string& folder) { gShipped = folder; }  // [firststart] (gfx_vulkan_dxc.h)

void TidyShaderCache(const std::string& folder, bool playersOwn, int days) {  // [cacheclean] (gfx_vulkan_dxc.h)
  if (folder.empty()) return;
  if (const char* forced = getenv("MOHO64_TIDY_SHADER_CACHE")) days = std::max(0, atoi(forced));
  else if (!playersOwn) return;
  static std::mutex lock;
  static std::set<std::string> done;
  {
    std::lock_guard<std::mutex> hold(lock);
    if (!done.insert(folder).second) return;  // (once in a program's life)
  }
  std::thread([folder, days] {
    namespace fs = std::filesystem;
    std::error_code ec;
    const auto now = fs::file_time_type::clock::now();
    const auto limit = std::chrono::hours(24) * days;
    const fs::path stamp = fs::path(folder) / "tidy.stamp";
    if (!fs::exists(stamp, ec)) {  // (watched from today: nothing is old enough to judge yet)
      if (FILE* f = fopen(stamp.string().c_str(), "wb")) fclose(f);
      printf("render: shader cache: watched from today; compiled shaders that no start reads for %d days are removed after that\n", days);
      return;
    }
    if (now - fs::last_write_time(stamp, ec) < limit || ec) return;
    int removed = 0, kept = 0;
    uintmax_t bytes = 0;
    for (fs::directory_iterator it(folder, ec), end; !ec && it != end; it.increment(ec)) {
      std::error_code one;
      if (!it->is_regular_file(one)) continue;
      const std::string ext = it->path().extension().string();
      if (ext != ".dxil" && ext != ".spv" && ext != ".cso") continue;  // (the driver's pipelines and the stamp stay)
      const auto read = fs::last_write_time(it->path(), one);
      if (one || now - read < limit) {
        ++kept;
        continue;
      }
      const uintmax_t size = it->file_size(one);
      if (fs::remove(it->path(), one) && !one) {  // (one that is open just now stays: the next start takes it)
        ++removed;
        bytes += one ? 0 : size;
      } else ++kept;
    }
    if (removed)
      printf("render: shader cache: %d compiled shaders that no start had read for %d days removed (%.1f MB); %d kept\n", removed, days,
             static_cast<double>(bytes) / (1024.0 * 1024.0), kept);
  }).detach();
}

ShaderCounts ShaderCountsNow() {
  ShaderCounts c;
  c.compiled = gCompiled.load();
  c.failed = gFailed.load();
  c.fromCache = gFromCache.load();
  c.compiling = gCompiling.load();  // [firststart]
  return c;
}

std::string DxcPlace(bool* loaded) {
  if (loaded) *loaded = gDxcLoaded.load(std::memory_order_relaxed);
#if defined(_WIN32)
  const std::wstring path = DxcBeside();
  std::string where;
  const int n = WideCharToMultiByte(CP_UTF8, 0, path.c_str(), static_cast<int>(path.size()), nullptr, 0, nullptr, nullptr);
  where.assign(static_cast<size_t>(std::max(n, 0)), '\0');
  if (n > 0) WideCharToMultiByte(CP_UTF8, 0, path.c_str(), static_cast<int>(path.size()), where.data(), n, nullptr, nullptr);
  // (its file version, from its version resource where it is loaded: the fixed block's signature 0xfeef04bd, then the
  // structure's version, then the file's four numbers, most significant first)
  if (HMODULE lib = GetModuleHandleW(path.c_str())) {
    if (HRSRC res = FindResourceW(lib, MAKEINTRESOURCEW(1), MAKEINTRESOURCEW(16))) {  // (16: RT_VERSION)
      const DWORD size = SizeofResource(lib, res);
      HGLOBAL held = LoadResource(lib, res);
      const uint8_t* data = held ? static_cast<const uint8_t*>(LockResource(held)) : nullptr;
      for (DWORD i = 0; data && i + 16 <= size; i += 4) {
        uint32_t w[4];
        std::memcpy(w, data + i, 16);
        if (w[0] != 0xfeef04bdu) continue;
        char v[64];
        snprintf(v, sizeof v, ", version %u.%u.%u.%u", w[2] >> 16, w[2] & 0xffff, w[3] >> 16, w[3] & 0xffff);
        where += v;
        break;
      }
    }
  }
  return where;
#elif defined(__APPLE__)
  return "libdxcompiler.dylib (the system's library search)";
#else
  return "libdxcompiler.so (the system's library search)";
#endif
}

void PrewarmSpirv(const std::vector<ShaderJob>& jobs, const std::string& cacheDir) { Prewarm(jobs, cacheDir, true); }
void PrewarmDxil(const std::vector<ShaderJob>& jobs, const std::string& cacheDir) { Prewarm(jobs, cacheDir, false); }

bool ForgetDxil(const std::string& source, const char* entry, const char* stage, const std::string& cacheDir) {  // [lightcheck]
  const std::string cached = CacheFile(cacheDir, "dxc-dxil/1", source, DxilArguments(source, entry, stage), "dxil");
  if (cached.empty()) return false;
  {  // (once a run: another thread may have written it anew by now, and a card that refuses a whole one refuses it again)
    std::lock_guard<std::mutex> lock(gDistrustedLock);
    if (!gDistrusted.insert(cached).second) return false;
    gDamaged.insert(cached);
  }
  std::remove(cached.c_str());
  return true;
}

bool CachedDxil(const std::string& source, const char* entry, const char* stage, const std::string& cacheDir, std::vector<uint8_t>* out) {  // [snowhitch]
  const std::string cached = CacheFile(cacheDir, "dxc-dxil/1", source, DxilArguments(source, entry, stage), "dxil");
  if (cached.empty() || !ReadCached(cached, out) || !IsSigned(*out)) return false;  // ([firststart])
  ++gFromCache;  // [cardlog]
  return true;
}

bool CachedSpirv(const std::string& source, const char* entry, const char* stage, const std::string& cacheDir, SpirvShader* out) {  // [snowhitch]
  const std::vector<std::wstring> args = Arguments(entry, stage, source.find("RayQuery") != std::string::npos);
  const std::string cached = CacheFile(cacheDir, "dxc-spirv/2", source, args, "spv");
  std::vector<uint8_t> bytes;
  if (cached.empty() || !ReadCached(cached, &bytes)) return false;  // ([firststart])
  std::vector<uint32_t> words(bytes.size() / 4);
  std::memcpy(words.data(), bytes.data(), words.size() * 4);
  *out = SpirvShader{};
  if (!Reflect(words, out)) return false;
  ++gFromCache;  // [cardlog]
  return true;
}

}  // namespace render::gfx
