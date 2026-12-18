// Native Apple Silicon backend. DXC owns the register layout and reflection, just as on Vulkan.
// One ordered queue and tracked resources carry dependencies across render, compute, AS and blit passes.
#import <Foundation/Foundation.h>
#import <Metal/Metal.h>
#import <QuartzCore/CAMetalLayer.h>
#include <dispatch/dispatch.h>
#include <mach/mach_time.h>
#include <spirv_cross/spirv_cross_c.h>

#include "gfx.h"
#include "gfx_vulkan_dxc.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <bit>
#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <mutex>
#include <sstream>
#include <unordered_map>
#include <utility>

namespace render::gfx {
namespace {

using Bytes = id<MTLBuffer>;
using Image = id<MTLTexture>;
using Command = id<MTLCommandBuffer>;
using Render = id<MTLRenderCommandEncoder>;
using Compute = id<MTLComputeCommandEncoder>;
using AS = id<MTLAccelerationStructure>;
using Times = std::vector<std::pair<const char*, double>>;
constexpr int kFrames = 3;
constexpr unsigned kLengths = 29, kVertices = 30, kScene = 6;
constexpr unsigned kTexture = 16, kStorage = 80, kWritable = 48;

bool Fail(std::string* error, const std::string& reason) {
  if (error) *error = "Metal: " + reason;
  return false;
}

std::string Message(NSError* error) {
  std::string out = error.localizedDescription.UTF8String ?: "no diagnostic from the driver";
  if (NSArray<id<MTLCommandBufferEncoderInfo>>* infos = error.userInfo[MTLCommandBufferEncoderInfoErrorKey]) {
    for (id<MTLCommandBufferEncoderInfo> info in infos) {
      if (info.errorState == MTLCommandEncoderErrorStateFaulted || info.errorState == MTLCommandEncoderErrorStateAffected) {
        out += " [encoder=";
        out += info.label.UTF8String ?: "?";
        out += info.errorState == MTLCommandEncoderErrorStateFaulted ? " faulted]" : " affected]";
      }
    }
  }
  return out;
}

NSUInteger Align(NSUInteger n, NSUInteger alignment = 256) {
  return (n + alignment - 1) & ~(alignment - 1);
}

MTLPixelFormat Pixel(Format f) {
  switch (f) {
    case Format::R8:
    case Format::A8: return MTLPixelFormatR8Unorm;
    case Format::RG8: return MTLPixelFormatRG8Unorm;
    case Format::RGBA8: return MTLPixelFormatRGBA8Unorm;
    case Format::RGBA8_sRGB: return MTLPixelFormatRGBA8Unorm_sRGB;
    case Format::BGRA8: return MTLPixelFormatBGRA8Unorm;
    case Format::BGRA8_sRGB: return MTLPixelFormatBGRA8Unorm_sRGB;
    case Format::R16: return MTLPixelFormatR16Unorm;
    case Format::R16F: return MTLPixelFormatR16Float;
    case Format::RG16F: return MTLPixelFormatRG16Float;
    case Format::RGBA16F: return MTLPixelFormatRGBA16Float;
    case Format::R32F: return MTLPixelFormatR32Float;
    case Format::R32UI: return MTLPixelFormatR32Uint;
    case Format::RGBA32F: return MTLPixelFormatRGBA32Float;
    case Format::D32: return MTLPixelFormatDepth32Float;
    case Format::BC1: return MTLPixelFormatBC1_RGBA;
    case Format::BC1_sRGB: return MTLPixelFormatBC1_RGBA_sRGB;
    case Format::BC2: return MTLPixelFormatBC2_RGBA;
    case Format::BC2_sRGB: return MTLPixelFormatBC2_RGBA_sRGB;
    case Format::BC3: return MTLPixelFormatBC3_RGBA;
    case Format::BC3_sRGB: return MTLPixelFormatBC3_RGBA_sRGB;
    case Format::BC4: return MTLPixelFormatBC4_RUnorm;
    case Format::BC5: return MTLPixelFormatBC5_RGUnorm;
    case Format::BC7: return MTLPixelFormatBC7_RGBAUnorm;
    case Format::Unknown: return MTLPixelFormatInvalid;
  }
  return MTLPixelFormatInvalid;
}

MTLVertexFormat Attribute(AttrType type) {
  switch (type) {
    case AttrType::Float1: return MTLVertexFormatFloat;
    case AttrType::Float2: return MTLVertexFormatFloat2;
    case AttrType::Float3: return MTLVertexFormatFloat3;
    case AttrType::Float4: return MTLVertexFormatFloat4;
    case AttrType::UByte4: return MTLVertexFormatUChar4;
    case AttrType::UByte4N: return MTLVertexFormatUChar4Normalized;
    case AttrType::Short2N: return MTLVertexFormatShort2Normalized;
    case AttrType::Short4N: return MTLVertexFormatShort4Normalized;
  }
  return MTLVertexFormatInvalid;
}

// Keep these two functions in step with gfx_vulkan.cpp.
uint32_t RelevantShaderFeatures(std::string_view src) {
  if (src.empty()) return 0;
  // Never strip shadow-baking shaders themselves.
  if (src.find("kDriftTexels") != std::string_view::npos || src.find("kCloudTexels") != std::string_view::npos) return 0;
  auto has = [&](const char* s) { return src.find(s) != std::string_view::npos; };
  uint32_t m = 0;
  if (has("if (weather.x + weather.y > 0)")) m |= kFeatWeather;
  if (has("if (falling.x > 0 && N.y > 0.6 && toEye < 140)") || has("if (falling.x > 0 && distance < 220)")) m |= kFeatRain;
  if (has("if (snowShadeHere > 0)")) m |= kFeatSnow;
  if (has("if (softShadows.x > 0.5)")) m |= kFeatSoftShadows;
  if (has("if (lightGrid.w > 0.5)")) m |= kFeatSmallLights;
  if (has("if (skyTable.x > 0.5)")) m |= kFeatSkyTable;
  if (has("if (skyZenith.w > 0.5)") || has("skyZenith.w > 0.5 ?")) m |= kFeatEnvSky;
  if (has("if (skyZenith.w < 0.5 || skyClouds.x <= 0) return 1;")) m |= kFeatClouds;
  if (has("return 1 - cloudDrift.y * DriftHeaps(q);") || has("return 1 - 0.75 * CloudFrom(CloudField(q));")) m |= kFeatCloudProc;
  if (has("if (inspect.x > 0.5)") || has("if (inspect.x > 6.5 && inspect.x < 7.5)") || has("if (inspect.x > 9.5 && inspect.x < 10.5)"))
    m |= kFeatInspect;
  if (has("if (bounce.x > 0.5)")) m |= kFeatBounce;
  if (has("if (oceanLook.w > 0.5)") || has("if (surfLook3.x > 0.5 && surfLook3.x < 2.5)") || has("if (rippleLook.w > 0.5)"))
    m |= kFeatWaterDebug;
  if (has("look > 0.5") || has("look < 0.5")) m |= kFeatModernLook;
  if (has("rayEffects.x > 0.5") || has("rayEffects.x <= 0.5")) m |= kFeatRayReflect;
  if (has("rayLights.x > 0.5") || has("rayLights.x <= 0.5")) m |= kFeatRayLights;
  if (has("if (smokeShadow.x < 0.5) return 1;")) m |= kFeatSmokeShadow;
  if (has("tracksInfo.z > 0.5") || has("holeInfo.z > 0.5") || has("holeInfo.z < 0.5")) m |= kFeatDeepTracks;
  if (has("weather.y > 0")) m |= kFeatWeatherSnow;
  if (has("if (shadowMask.x > 0.5)")) m |= kFeatShadowMask;
  if (has("if (air.x > 0.5)")) m |= kFeatAirVolume;
  if (has("mist.x > 0 || weather.z > 1e-4 ? 1 : 0")) m |= kFeatAirSmooth;
  if (has("if (fxMirror.x > 0.5)")) m |= kFeatFxMirror;
  if (has("groundInfo.w > 0.5")) m |= kFeatStrongMirror;
  return m;
}

std::string SpecializeShaderSource(const std::string& src, uint32_t active) {
  std::string out = src;
  auto rep = [&](const char* from, const char* to) {
    const size_t n = std::strlen(from), m = std::strlen(to);
    for (size_t p = 0; (p = out.find(from, p)) != std::string::npos; p += m) out.replace(p, n, to);
  };
  if (!(active & kFeatWeather)) rep("if (weather.x + weather.y > 0)", "if (false)");
  if (!(active & kFeatRain)) {
    rep("if (falling.x > 0 && N.y > 0.6 && toEye < 140)", "if (false)");
    rep("if (falling.x > 0 && distance < 220)", "if (false)");
  }
  if (!(active & kFeatSnow)) rep("if (snowShadeHere > 0)", "if (false)");
  if (!(active & kFeatSoftShadows)) rep("if (softShadows.x > 0.5)", "if (false)");
  else rep("if (softShadows.x > 0.5)", "if (true)");
  if (!(active & kFeatSmallLights)) rep("if (lightGrid.w > 0.5)", "if (false)");
  if (!(active & kFeatSkyTable)) rep("if (skyTable.x > 0.5)", "if (false)");
  else rep("if (skyTable.x > 0.5)", "if (true)");
  if (active & kFeatEnvSky) {
    rep("if (skyZenith.w > 0.5)", "if (false)");
    rep("skyZenith.w > 0.5 ?", "false ?");
  } else {
    rep("if (skyZenith.w > 0.5)", "if (true)");
    rep("skyZenith.w > 0.5 ?", "true ?");
  }
  if (!(active & kFeatClouds)) rep("if (skyZenith.w < 0.5 || skyClouds.x <= 0) return 1;", "return 1;");
  else if (!(active & kFeatCloudProc)) {
    rep("return 1 - cloudDrift.y * DriftHeaps(q);", "return 1;");
    rep("return 1 - 0.75 * CloudFrom(CloudField(q));", "return 1;");
  }
  if (!(active & kFeatInspect)) {
    rep("if (inspect.x > 0.5)", "if (false)");
    rep("if (inspect.x > 6.5 && inspect.x < 7.5)", "if (false)");
    rep("if (inspect.x > 9.5 && inspect.x < 10.5)", "if (false)");
  }
  if (!(active & kFeatBounce)) rep("if (bounce.x > 0.5)", "if (false)");
  if (!(active & kFeatWaterDebug)) {
    rep("if (oceanLook.w > 0.5)", "if (false)");
    rep("if (surfLook3.x > 0.5 && surfLook3.x < 2.5)", "if (false)");
    rep("if (rippleLook.w > 0.5)", "if (false)");
  }
  if (active & kFeatModernLook) {
    rep("if (look > 0.5)", "if (true)");
    rep("look > 0.5 ?", "true ?");
    rep("&& look > 0.5", "&& true");
    rep("look > 0.5 &&", "true &&");
    rep("look < 0.5 ?", "false ?");
    rep("if (look < 0.5)", "if (false)");
  }
  if (!(active & kFeatRayReflect)) {
    rep("if (rayEffects.x > 0.5)", "if (false)");
    rep("if (rayEffects.x > 0.5 && roughness < 0.5)", "if (false)");
    rep("rayEffects.x <= 0.5", "true");
  }
  if (!(active & kFeatRayLights)) {
    rep("if (rayLights.x > 0.5)", "if (false)");
    rep("rayLights.x > 0.5 &&", "false &&");
    rep("rayLights.x <= 0.5", "true");
  }
  if (!(active & kFeatSmokeShadow)) rep("if (smokeShadow.x < 0.5) return 1;", "return 1;");
  if (!(active & kFeatDeepTracks)) {
    rep("if (tracksInfo.z > 0.5)", "if (false)");
    rep("if (holeInfo.z < 0.5) return 1;", "return 1;");
    rep("&& holeInfo.z > 0.5", "&& false");
    rep("&& tracksInfo.z > 0.5", "&& false");
  }
  if (!(active & kFeatWeatherSnow)) {
    rep("if (weather.y > 0)", "if (false)");
    rep("&& weather.y > 0", "&& false");
  }
  if (!(active & kFeatShadowMask)) rep("if (shadowMask.x > 0.5)", "if (false)");
  else rep("if (shadowMask.x > 0.5)", "if (true)");
  if (active & kFeatAirVolume) rep("if (air.x > 0.5)", "if (true)");
  else rep("if (air.x > 0.5)", "if (false)");
  if (!(active & kFeatAirSmooth)) rep("mist.x > 0 || weather.z > 1e-4 ? 1 : 0", "0");
  if (!(active & kFeatFxMirror)) rep("if (fxMirror.x > 0.5)", "if (false)");
  if (active & kFeatStrongMirror) rep("groundInfo.w > 0.5", "true");
  else rep("groundInfo.w > 0.5", "false");
  return out;
}

struct Shader {
  id<MTLFunction> function = nil;
  std::vector<SpirvImage> images;
  bool lengths = false;
  uint64_t depthSlots = 0, uintSlots = 0;
  size_t mslBytes = 0;
  MTLSize group = {1, 1, 1};
};

uint64_t ShaderKey(const SpirvShader& spv) {
  uint64_t hash = 14695981039346656037ull;
  auto add = [&](std::string_view bytes) {
    for (unsigned char c : bytes) hash = (hash ^ c) * 1099511628211ull;
  };
  add("fa-metal-3.1/4");
  add(spvc_get_commit_revision_and_timestamp());
  add({reinterpret_cast<const char*>(spv.words.data()), spv.words.size() * sizeof(uint32_t)});
  return hash;
}

bool Translate(const SpirvShader& spv, const char* entry, Shader& shader, std::string& name, std::string& source,
               std::string* error) {
  spvc_context ctx = nullptr;
  if (spvc_context_create(&ctx) != SPVC_SUCCESS) return Fail(error, "could not create SPIRV-Cross context");
  std::unique_ptr<spvc_context_s, decltype(&spvc_context_destroy)> owner(ctx, spvc_context_destroy);
  auto failed = [&] { return Fail(error, std::string("SPIRV-Cross: ") + spvc_context_get_last_error_string(ctx)); };
  spvc_parsed_ir ir;
  spvc_compiler c;
  spvc_compiler_options options;
  if (spvc_context_parse_spirv(ctx, spv.words.data(), spv.words.size(), &ir) != SPVC_SUCCESS ||
      spvc_context_create_compiler(ctx, SPVC_BACKEND_MSL, ir, SPVC_CAPTURE_MODE_TAKE_OWNERSHIP, &c) != SPVC_SUCCESS ||
      spvc_compiler_create_compiler_options(c, &options) != SPVC_SUCCESS) return failed();
  const SpvExecutionModel stage = spvc_compiler_get_execution_model(c);
  if (spvc_compiler_options_set_uint(options, SPVC_COMPILER_OPTION_MSL_VERSION, SPVC_MAKE_MSL_VERSION(3, 1, 0)) ||
      spvc_compiler_options_set_uint(options, SPVC_COMPILER_OPTION_MSL_PLATFORM, SPVC_MSL_PLATFORM_MACOS) ||
      spvc_compiler_options_set_uint(options, SPVC_COMPILER_OPTION_MSL_BUFFER_SIZE_BUFFER_INDEX, kLengths) ||
      spvc_compiler_options_set_bool(options, SPVC_COMPILER_OPTION_RELAX_NAN_CHECKS, SPVC_TRUE) ||
      (stage == SpvExecutionModelVertex && spvc_compiler_options_set_bool(options, SPVC_COMPILER_OPTION_FLIP_VERTEX_Y, SPVC_TRUE)) ||
      spvc_compiler_install_compiler_options(c, options)) return failed();

  auto bind = [&](unsigned set, unsigned binding, unsigned buffer, unsigned texture, unsigned sampler, unsigned count = 1) {
    spvc_msl_resource_binding_2 b;
    spvc_msl_resource_binding_init_2(&b);
    b.stage = stage;
    b.desc_set = set;
    b.binding = binding;
    b.count = count;
    b.msl_buffer = buffer;
    b.msl_texture = texture;
    b.msl_sampler = sampler;
    return spvc_compiler_msl_add_resource_binding_2(c, &b) == SPVC_SUCCESS;
  };
  for (unsigned i = 0; i < 4; ++i) if (!bind(1, i, i, 0, 0)) return failed();
  for (unsigned i = 0; i < 2; ++i) if (!bind(0, 62 + i, 4 + i, 0, 0)) return failed();
  for (unsigned i = 0; i < 6; ++i) if (!bind(0, 64 + i, 0, 0, i)) return failed();
  for (const auto& image : spv.images) {
    const bool write = image.kind >= SpirvImage::Storage;
    const unsigned slot = image.binding - (write ? kStorage : kTexture);
    const unsigned limit = write ? 16 : kTextureSlots;
    if (slot >= limit || !image.count || image.count > limit - slot || (write && stage != SpvExecutionModelGLCompute))
      return Fail(error, "shader image binding outside the device layout");
    if (image.kind == SpirvImage::Scene) {
      if (!bind(0, image.binding, kScene, 0, 0)) return failed();
    } else if (!bind(0, image.binding, 0, write ? kWritable + slot : slot, 0, image.count)) return failed();
  }
  if (stage == SpvExecutionModelGLCompute) {
    auto dim = [&](unsigned axis) {
      return std::max(1u, spvc_compiler_get_execution_mode_argument_by_index(c, SpvExecutionModeLocalSize, axis));
    };
    shader.group = MTLSizeMake(dim(0), dim(1), dim(2));
  }
  const char* text = nullptr;
  if (spvc_compiler_compile(c, &text) != SPVC_SUCCESS || !text) return failed();
  const char* cleansed = spvc_compiler_get_cleansed_entry_point_name(c, entry, stage);
  if (!cleansed || !*cleansed) return failed();
  name = cleansed;
  shader.lengths = spvc_compiler_msl_needs_buffer_size_buffer(c);
  // Unbound comparison and integer images need matching pixel types even when the branch
  // sampling them is disabled. SpirvImage records dimensions, but not the scalar type.
  spvc_resources resources;
  const spvc_reflected_resource* images = nullptr;
  size_t count = 0;
  if (spvc_compiler_create_shader_resources(c, &resources) ||
      spvc_resources_get_resource_list_for_type(resources, SPVC_RESOURCE_TYPE_SEPARATE_IMAGE, &images, &count))
    return failed();
  shader.depthSlots = shader.uintSlots = 0;
  for (size_t i = 0; i < count; ++i) {
    const auto& r = images[i];
    const unsigned slot = spvc_compiler_get_decoration(c, r.id, SpvDecorationBinding) - kTexture;
    if (slot >= kTextureSlots) continue;
    auto image = spvc_compiler_get_type_handle(c, r.base_type_id);
    auto scalar = spvc_compiler_get_type_handle(c, spvc_type_get_image_sampled_type(image));
    if (spvc_compiler_variable_is_depth_or_compare(c, r.id) || spvc_type_get_image_is_depth(image))
      shader.depthSlots |= uint64_t{1} << slot;
    if (scalar && spvc_type_get_basetype(scalar) == SPVC_BASETYPE_UINT32)
      shader.uintSlots |= uint64_t{1} << slot;
  }
  source = text;
  return true;
}

id<MTLLibrary> Library(id<MTLDevice> device, NSString* source, NSError** error) {
  MTLCompileOptions* options = [MTLCompileOptions new];
  if (@available(macOS 15.0, *)) {
    options.languageVersion = MTLLanguageVersion3_2;
    options.mathMode = std::getenv("MOHO64_METAL_NO_FASTMATH") ? MTLMathModeSafe : MTLMathModeFast;
    options.preserveInvariance = NO;
  } else {
    options.languageVersion = MTLLanguageVersion3_1;
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wdeprecated-declarations"
    options.fastMathEnabled = !std::getenv("MOHO64_METAL_NO_FASTMATH");
#pragma clang diagnostic pop
  }
  return [device newLibraryWithSource:source options:options error:error];
}

// Only generated source and its entry-point metadata go on disk. Metal owns its driver-specific cache.
bool CompileMSL(id<MTLDevice> device, const std::string& folder, uint64_t key, const SpirvShader& spv,
                const char* entry, Shader& shader, std::string* error) {
  NSString* file = folder.empty() ? nil : [NSString stringWithFormat:@"%s/%016llx.msl", folder.c_str(), key];
  NSString* cached = file ? [NSString stringWithContentsOfFile:file encoding:NSUTF8StringEncoding error:nil] : nil;
  shader.images = spv.images;
  for (int attempt = 0; attempt < 2; ++attempt) {
    std::string name;
    NSString* source = nil;
    if (!attempt) {
      if (!cached) continue;
      std::istringstream meta(cached.UTF8String);
      std::string magic;
      if (!(meta >> magic >> name >> shader.lengths >> shader.group.width >> shader.group.height >> shader.group.depth
                >> shader.depthSlots >> shader.uintSlots) ||
          magic != "//FA31" || !shader.group.width || !shader.group.height || !shader.group.depth) continue;
      source = cached;
    } else {
      std::string text;
      if (!Translate(spv, entry, shader, name, text, error)) return false;
      source = [NSString stringWithFormat:@"//FA31 %s %d %lu %lu %lu %llu %llu\n%s", name.c_str(), int(shader.lengths),
                          shader.group.width, shader.group.height, shader.group.depth, shader.depthSlots, shader.uintSlots, text.c_str()];
    }
    NSError* why = nil;
    id<MTLLibrary> lib = Library(device, source, &why);
    shader.function = [lib newFunctionWithName:[NSString stringWithUTF8String:name.c_str()]];
    if (!shader.function) {
      if (!attempt) continue;
      return Fail(error, name + ": " + (lib ? "entry point missing" : Message(why)));
    }
    shader.mslBytes = source.length;
    if (attempt && file) [source writeToFile:file atomically:YES encoding:NSUTF8StringEncoding error:nil];
    return true;
  }
  return false;
}

void BlendState(MTLRenderPipelineColorAttachmentDescriptor* a, const PipelineDesc& d) {
  a.pixelFormat = Pixel(d.colorFormat);
  a.writeMask = !d.colorWrite ? MTLColorWriteMaskNone : d.alphaWrite ? MTLColorWriteMaskAll :
      MTLColorWriteMaskRed | MTLColorWriteMaskGreen | MTLColorWriteMaskBlue;
  a.blendingEnabled = d.blend != Blend::Opaque;
  switch (d.blend) {
    case Blend::Opaque: break;
    case Blend::Alpha:
    case Blend::Premultiplied:
      a.sourceRGBBlendFactor = d.blend == Blend::Alpha ? MTLBlendFactorSourceAlpha : MTLBlendFactorOne;
      a.destinationRGBBlendFactor = a.destinationAlphaBlendFactor = MTLBlendFactorOneMinusSourceAlpha;
      break;
    case Blend::Additive:
      a.sourceRGBBlendFactor = MTLBlendFactorSourceAlpha;
      a.destinationRGBBlendFactor = a.destinationAlphaBlendFactor = MTLBlendFactorOne;
      break;
    case Blend::Multiply:
    case Blend::InverseModulate:
      a.sourceRGBBlendFactor = a.sourceAlphaBlendFactor = MTLBlendFactorZero;
      a.destinationRGBBlendFactor = d.blend == Blend::Multiply ? MTLBlendFactorSourceColor : MTLBlendFactorOneMinusSourceColor;
      a.destinationAlphaBlendFactor = MTLBlendFactorOne;
      break;
  }
}

struct Pipe {
  std::shared_ptr<PendingPipeline> source;
  std::vector<std::string> semantics;
  std::once_flag once;
  std::atomic<bool> ready{false};
  bool background = false;
  std::string error;
  Shader vertex, pixel, kernel;
  id<MTLRenderPipelineState> render = nil;
  id<MTLComputePipelineState> compute = nil;
  id<MTLDepthStencilState> depth = nil;
  MTLPrimitiveType primitive = MTLPrimitiveTypeTriangle;
  bool needsVertex = false;
  NSUInteger samples = 1;
  uint32_t relevant = 0;
  bool isVariant = false;
  std::mutex variantsMutex;
  std::unordered_map<uint32_t, std::shared_ptr<Pipe>> variants;

  explicit Pipe(std::shared_ptr<PendingPipeline> p) : source(std::move(p)) {
    // PendingPipeline owns the texts, but VertexAttr::semantic can belong to the caller too.
    semantics.reserve(source->desc.attrs.size());
    for (auto& a : source->desc.attrs) {
      semantics.emplace_back(a.semantic ?: "");
      a.semantic = semantics.back().c_str();
    }
  }
  bool Made() const { return ready.load() && (render || compute); }
};

struct Slice {
  Bytes buffer = nil;
  NSUInteger offset = 0, size = 0;
  void* CPU() const { return buffer ? static_cast<uint8_t*>(buffer.contents) + offset : nullptr; }
};

struct BufferRec final : Device::Prepared {
  BufferKind kind;
  uint32_t stride;
  bool dynamic;
  uint64_t frame = 0;
  Slice data;
};

struct TextureRec final : Device::Prepared {
  Image texture = nil, view = nil;
  Format format = Format::Unknown;
  bool target = false, storage = false;
  std::vector<Image> levels;
};

struct StructureRec {
  AS structure = nil;
  MTLInstanceAccelerationStructureDescriptor* scene = nil;
  // The descriptor's NSArray owns these. Metal's useResources takes a contiguous borrowed array.
  std::vector<__unsafe_unretained id<MTLResource>> resources;
};

template<class T>
struct Table {
  std::unordered_map<uint32_t, std::shared_ptr<T>> items;
  uint32_t next = 0;
  uint32_t Add(std::shared_ptr<T> value) {
    do { ++next; } while (!next || items.contains(next));
    items.emplace(next, std::move(value));
    return next;
  }
  std::shared_ptr<T> Get(uint32_t key) const {
    auto it = items.find(key);
    return it == items.end() ? nullptr : it->second;
  }
};

struct Frame {
  Command submitted = nil;
  std::vector<Bytes> pages;
  NSUInteger page = 0, cursor = 0;
  id<MTLCounterSampleBuffer> counters = nil;
  std::vector<const char*> marks;
  std::vector<std::pair<const char*, NSUInteger>> computeMarks;
  MTLTimestamp cpu = 0, gpu = 0;
};

struct Readback {
  Bytes bytes = nil;
  Command submitted = nil;
  NSUInteger width = 0, height = 0, pitch = 0;
  int Take(std::vector<uint8_t>* out, bool wait) {
    if (!out || !submitted || !bytes) return -1;
    if (wait) [submitted waitUntilCompleted];
    if (submitted.status == MTLCommandBufferStatusError) return -1;
    if (submitted.status != MTLCommandBufferStatusCompleted) return 0;
    out->resize(width * height * 4);
    for (NSUInteger y = 0; y < height; ++y)
      std::memcpy(out->data() + y * width * 4, static_cast<uint8_t*>(bytes.contents) + y * pitch, width * 4);
    return 1;
  }
};

// nextDrawable can block even with display sync off. Keep one drawable ahead on an independent queue.
struct ExtraWindow {
  CAMetalLayer* layer = nil;
  std::mutex mutex;
  id<CAMetalDrawable> available = nil, held = nil;
  bool fetching = false;
  Image picture = nil;
  int width = 0, height = 0;
  std::vector<uint8_t>* capture = nullptr;
};

void Acquire(std::shared_ptr<ExtraWindow> window) {
  std::lock_guard lock(window->mutex);
  if (window->fetching || window->available || !window->width || !window->height) return;
  window->fetching = true;
  dispatch_async(dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^{
    @autoreleasepool {
      id<CAMetalDrawable> drawable = [window->layer nextDrawable];
      std::lock_guard done(window->mutex);
      window->available = drawable;
      window->fetching = false;
    }
  });
}

struct Bindings {
  std::shared_ptr<Pipe> pipe;
  Slice buffers[6], vertex, index;
  uint32_t indexStride = 0;
  Texture textures[kTextureSlots]{};
  Structure scenes[kTextureSlots]{};
};

class MetalDevice;

class DrawRecorder final : public Recorder {
 public:
  explicit DrawRecorder(MetalDevice& device) : device_(device) {}
  Bindings state;
  Render encoder = nil;
  int draws = 0;
  bool pipelineDirty = true, texturesDirty = true, buffersDirty = true;
  __unsafe_unretained id<MTLAccelerationStructure> boundVertexScene = nil, boundFragmentScene = nil;
  void Start(Render enc);
  void SetPipeline(Pipeline pipeline) override;
  void SetConstants(int slot, const void* data, uint32_t size) override;
  void SetTexture(int slot, Texture texture) override;
  void SetVertexBuffer(Buffer buffer) override;
  void SetIndexBuffer(Buffer buffer) override;
  void SetShaderBuffer(Buffer buffer, int slot) override;
  void Draw(uint32_t count, uint32_t first, uint32_t instances) override;
  void DrawIndexed(uint32_t count, uint32_t first, int32_t base, uint32_t instances) override;
  void DrawIndexedIndirect(Buffer arguments, uint32_t offset) override;
 private:
  MetalDevice& device_;
  bool Bind();
};

class MetalDevice final : public Device {
 public:
  bool Init(const DeviceDesc& desc, std::string* error);
  ~MetalDevice() override;
  const char* BackendName() const override { return "Metal"; }
  std::string AdapterName() const override { return device_.name.UTF8String ?: "unknown"; }
  int Width() const override { return width_; }
  int Height() const override { return height_; }
  void Resize(int width, int height) override;
  void SetVsync(bool on) override { vsync_ = on; layer_.displaySyncEnabled = on; }
  void SetDisplayRefresh(int hz) override { refresh_ = std::max(0, hz); }
  bool SetLatencyLimiter(bool on) override;
  bool LatencyLimiter() const override { return limited_; }
  void WaitForNextFrame() override;
  uint64_t MemoryInUse() override { return device_.currentAllocatedSize; }
  uint64_t CardMemory() override { return memory_ ? memory_ : device_.recommendedMaxWorkingSetSize; }
  bool MemoryBudget(uint64_t* budget, uint64_t* used) override;
  std::vector<std::string> Report() override;
  bool Lost() const override { return lost_.load(); }
  std::string LostReason() const override { std::lock_guard lock(mutex_); return loss_; }
  bool LoseForTest() override { Lose("simulated device loss"); return true; }

  Buffer CreateBuffer(const BufferDesc& desc) override;
  std::unique_ptr<Prepared> PrepareBuffer(const BufferDesc& desc) override;
  Buffer FinishBuffer(std::unique_ptr<Prepared> prepared) override;
  std::unique_ptr<Prepared> PrepareTexture(const TextureDesc& desc) override;
  Texture FinishTexture(std::unique_ptr<Prepared> prepared) override;
  std::unique_ptr<Prepared> PrepareTarget(const TargetDesc& desc) override;
  Texture FinishTarget(std::unique_ptr<Prepared> prepared) override { return FinishTexture(std::move(prepared)); }
  void UpdateBuffer(Buffer b, const void* data, uint32_t size) override;
  void* WriteBuffer(Buffer b, uint32_t size) override;
  bool IndirectDraws() const override { return true; }
  uint64_t MostShaderBufferBytes() const override { return device_.maxBufferLength; }
  void UpdateBufferRange(Buffer b, uint32_t offset, const void* data, uint32_t size) override;
  bool UpdateBufferRanges(Buffer b, const BufferRange* ranges, size_t count) override;
  Texture CreateTexture(const TextureDesc& desc) override { return FinishTexture(PrepareTexture(desc)); }
  void UpdateTexture(Texture t, int x, int y, int width, int height, const void* data, uint32_t pitch) override;
  Texture CreateTarget(const TargetDesc& desc) override { return FinishTarget(PrepareTarget(desc)); }
  void Destroy(Buffer b) override { Retire(buffers_, b.id); }
  void Destroy(Texture t) override { Retire(textures_, t.id); }
  void Destroy(Pipeline p) override { Retire(pipelines_, p.id); }
  void Destroy(Structure s) override { Retire(structures_, s.id); }

  Pipeline CreatePipeline(const PipelineDesc& d, std::string* e) override { return Request(PendingPipeline::Of(d), e); }
  Pipeline CreateCompute(const ComputeDesc& d, std::string* e) override { return Request(PendingPipeline::Of(d), e); }
  void BeginPipelineBatch() override { batching_ = !shaderCache_.empty(); }
  bool EndPipelineBatch(std::string* error) override;
  void BeginBackgroundPipelines() override { background_ = !shaderCache_.empty(); }
  void EndBackgroundPipelines() override { background_ = false; }
  int BackgroundPipelinesWaiting() override { return waiting_.load(); }
  bool PipelineReady(Pipeline p) override { auto r = pipelines_.Get(p.id); return !r || !r->background || r->ready.load(); }
  bool PipelineMade(Pipeline p) override { auto r = pipelines_.Get(p.id); return r && r->Made(); }
  void SetShaderFeatures(uint32_t f) override { features_ = f; }
  bool PreferSpecializedShaders() const override { return specializeShaders_ && !shaderCache_.empty(); }

  bool RayTracing() const override { return rayTracing_; }
  std::string RayTracingWhyNot() const override { return rayReason_; }
  Structure CreateGeometry(const GeometryPart* parts, int count) override;
  void BuildScene(Structure* scene, const SceneInstance* instances, uint32_t count) override;
  bool RefitScene(Structure* scene, const SceneInstance* instances, uint32_t count, bool rebuild) override;
  void SetScene(int slot, Structure scene) override;

  void BeginFrame(const float clear[4]) override;
  void BeginPass(const PassDesc& pass) override;
  void Resolve(Texture from, Texture to) override;
  bool SupportsTextureCopy() const override { return true; }
  bool CopyTexture(Texture from, Texture to) override;
  void SetPipeline(Pipeline pipeline) override;
  void SetConstants(int slot, const void* data, uint32_t size) override { main_.SetConstants(slot, data, size); }
  void SetTexture(int slot, Texture texture) override { main_.SetTexture(slot, texture); }
  void SetStorage(int slot, Texture texture, int mip) override;
  void Dispatch(uint32_t x, uint32_t y, uint32_t z) override;
  void SetVertexBuffer(Buffer b) override { main_.SetVertexBuffer(b); }
  void SetIndexBuffer(Buffer b) override { main_.SetIndexBuffer(b); }
  void SetShaderBuffer(Buffer b, int slot) override { main_.SetShaderBuffer(b, slot); }
  void Draw(uint32_t n, uint32_t first, uint32_t instances) override { main_.Draw(n, first, instances); }
  void DrawIndexed(uint32_t n, uint32_t first, int32_t base, uint32_t instances) override {
    main_.DrawIndexed(n, first, base, instances);
  }
  void DrawIndexedIndirect(Buffer args, uint32_t offset) override { main_.DrawIndexedIndirect(args, offset); }
  int ParallelRecorders() const override {
    // MTLParallelRenderCommandEncoder splits the active TBDR pass and triggers GPU hangs on macOS when child
    // encoders call useResources: for MTLAccelerationStructure (BLASes). Single-threaded Metal encoding is
    // both faster on Apple Silicon and hang-free (set MOHO64_METAL_PARALLEL=1 to opt back in).
    static const bool enable = std::getenv("MOHO64_METAL_PARALLEL") != nullptr;
    return enable ? 16 : 0;
  }
  bool BeginParallel(int count) override;
  Recorder* Parallel(int i) override { return i >= 0 && size_t(i) < recorders_.size() ? recorders_[i].get() : nullptr; }
  void EndParallel() override;

  void EndFrame(std::vector<uint8_t>* capture, bool present) override;
  bool SetPhotoWindow(int width, int height) override;
  bool CapturesLater() const override { return true; }
  void CaptureLater(bool later) override { later_ = later; }
  int TakeCapture(std::vector<uint8_t>* out) override;
  int AddWindow(const WindowDesc& desc, std::string* error) override;
  void RemoveWindow(int w) override { if (!cmd_) windows_.items.erase(w); }
  void ResizeWindow(int w, int width, int height) override;
  bool ShowInWindow(int w, Texture picture) override;
  void CaptureInWindow(int w, std::vector<uint8_t>* out) override;
  void Mark(const char* name) override;
  void TakeTimes(Times* out) override { if (out) { std::lock_guard lock(mutex_); *out = times_; } }

 private:
  friend class DrawRecorder;
  id<MTLDevice> device_ = nil;
  id<MTLCommandQueue> queue_ = nil;
  CAMetalLayer* layer_ = nil;
  int width_ = 0, height_ = 0, refresh_ = 0, resizeW_ = -1, resizeH_ = -1;
  bool vsync_ = true, limited_ = false, wantLimited_ = false, reserved_ = false;
  uint64_t memory_ = 0, number_ = 0;
  dispatch_semaphore_t slots_ = dispatch_semaphore_create(kFrames);
  dispatch_group_t submitted_ = dispatch_group_create();
  Command cmd_ = nil;
  Frame frames_[kFrames];
  Frame* frame_ = nullptr;
  Bytes zero_ = nil, marker_ = nil, scratch_ = nil;
  id<MTLSamplerState> samplers_[6]{};
  Image dummy_[5]{}, dummyDepthArray_ = nil, dummyUint_ = nil;
  Image back_ = nil, depth_ = nil, photoBack_ = nil, photoDepth_ = nil;
  bool photo_ = false, later_ = false;
  Readback pending_;
  Table<ExtraWindow> windows_;
  id<MTLRenderPipelineState> presenter_ = nil;
  DrawRecorder main_{*this};
  MTLRenderPassDescriptor* pass_ = nil;
  id<MTLParallelRenderCommandEncoder> parallel_ = nil;
  std::vector<std::unique_ptr<DrawRecorder>> recorders_;
  std::shared_ptr<Pipe> compute_;
  Image storage_[16]{};
  Table<BufferRec> buffers_;
  Table<TextureRec> textures_;
  Table<Pipe> pipelines_;
  Table<StructureRec> structures_;
  bool rayTracing_ = false;
  std::string rayReason_;
  Structure emptyScene_;

  std::string shaderCache_;
  bool batching_ = false, background_ = false, specializeShaders_ = false;
  std::vector<std::shared_ptr<Pipe>> batch_;
  std::atomic<int> waiting_{0};
  std::atomic<bool> shuttingDown_{false};
  std::atomic<uint32_t> features_{kFeatAll};
  dispatch_queue_t workers_ = dispatch_queue_create("FA.Metal.pipelines", DISPATCH_QUEUE_CONCURRENT);
  dispatch_group_t compiling_ = dispatch_group_create();
  struct Function {
    std::once_flag once;
    Shader shader;
    std::string error;
  };
  std::mutex functionsMutex_, uploadMutex_;
  std::unordered_map<uint64_t, std::shared_ptr<Function>> functions_;
  mutable std::mutex mutex_;
  std::atomic<bool> lost_{false};
  std::string loss_;
  Times times_;
  const char* pendingComputeMark_ = nullptr;
  const char* lastMark_ = "frame";
  // Single-frame isolated GPU profiler (MOHO64_METAL_PROFILE=<world_frame_index>).
  int profileTarget_ = 0, worldFrames_ = 0;
  bool profiling_ = false, profileHasWork_ = false;
  int profileDraws_ = 0, profileEncoders_ = 0, profileSplits_ = 0, profileUseRes_ = 0, profileBindImg_ = 0;
  struct ProfileEntry { std::string label; double ms; int draws; int encs; };
  std::vector<ProfileEntry> profileEntries_;
  void FlushProfile(const char* label);
  using Garbage = std::vector<std::shared_ptr<void>>;
  Garbage retired_;
  template<class T> void Retire(Table<T>& table, uint32_t key) {
    auto item = table.items.extract(key);
    if (!item) return;
    std::lock_guard lock(mutex_);
    if (cmd_ || dispatch_group_wait(submitted_, DISPATCH_TIME_NOW)) retired_.push_back(std::move(item.mapped()));
  }

  void Lose(std::string reason);
  void Configure(CAMetalLayer* layer, int w, int h, bool sync);
  bool MakePresenter(std::string* error);
  bool MakeDefaults();
  bool WindowImages(int w, int h, Image __strong& color, Image __strong& depth);
  void ApplyLimit();
  void Show(Image picture, id<CAMetalDrawable> drawable);
  Readback Capture(Image picture);
  void Timestamp();
  void Finished(Command command, const Frame& frame);
  NSUInteger Samples(int requested) const;
  Slice Allocate(NSUInteger size);
  Slice Bound(Buffer b, BufferKind kind, uint32_t* stride = nullptr) const;
  void Pause();
  void EndPass();
  bool encoderDepth_ = false;
  bool Resume(bool depth);
  Image Target(const TargetDesc& d);
  Image Sampled(Texture t, const Shader& shader, const SpirvImage& image) const;
  bool BuildAS(StructureRec& rec, MTLAccelerationStructureDescriptor* desc, bool refit);
  bool MakeScene(Structure* scene, const SceneInstance* instances, uint32_t count, bool allowRefit, bool rebuild);
  bool BindImages(const Shader& shader, const Bindings& state, Render render, Compute compute, bool vertex,
                  __unsafe_unretained id<MTLAccelerationStructure>* boundScene = nullptr);
  void BindBuffers(const Bindings& state, Render render, Compute compute, bool lengths);
  Pipeline Request(std::shared_ptr<PendingPipeline> source, std::string* error);
  void Schedule(std::shared_ptr<Pipe> p, bool variant);
  void Realize(Pipe& p, bool warm = false);
  bool BuildPipe(Pipe& p);
  std::shared_ptr<Pipe> Choose(std::shared_ptr<Pipe> p);
};

NSUInteger MetalDevice::Samples(int requested) const {
  for (unsigned n = std::bit_floor(unsigned(std::max(1, requested))); n > 1; n >>= 1)
    if ([device_ supportsTextureSampleCount:n]) return n;
  return 1;
}

Pipeline MetalDevice::Request(std::shared_ptr<PendingPipeline> source, std::string* error) {
  if (Lost()) return {};
  auto p = std::make_shared<Pipe>(std::move(source));
  if (PreferSpecializedShaders()) p->relevant = RelevantShaderFeatures(p->source->pixelSource);
  if (batching_) batch_.push_back(p);
  else if (background_) {
    p->background = true;
    Schedule(p, false);
  }
  else {
    Realize(*p);
    if (!p->Made()) {
      if (error) *error = p->error;
      return {};
    }
  }
  return {pipelines_.Add(p)};
}

void MetalDevice::Schedule(std::shared_ptr<Pipe> p, bool variant) {
  if (!variant) ++waiting_;
  dispatch_group_async(compiling_, workers_, ^{
    @autoreleasepool {
      if (!shuttingDown_.load(std::memory_order_acquire)) {
        Realize(*p, true);
        if (!p->Made()) std::fprintf(stderr, "render: %s\n", p->error.c_str());
      }
      if (!variant) --waiting_;
    }
  });
}

bool MetalDevice::EndPipelineBatch(std::string* error) {
  batching_ = false;
  if (batch_.empty()) return true;
  std::vector<ShaderJob> jobs;
  for (const auto& p : batch_) if (!p->ready) p->source->Jobs(&jobs);
  PrewarmSpirv(jobs, shaderCache_);
  dispatch_apply(batch_.size(), dispatch_get_global_queue(QOS_CLASS_USER_INITIATED, 0), ^(size_t i) {
    Realize(*batch_[i]);
  });
  bool ok = true;
  for (const auto& p : batch_) {
    if (ok && !p->Made()) {
      if (error) *error = p->error;
      ok = false;
    }
  }
  batch_.clear();
  return ok;
}

// A foreground bind can claim a job still in the queue, or wait for the worker already making it.
void MetalDevice::Realize(Pipe& p, bool warm) {
  std::call_once(p.once, [&] {
    @autoreleasepool {
      if (warm) {
        std::vector<ShaderJob> jobs;
        p.source->Jobs(&jobs);
        PrewarmSpirv(jobs, shaderCache_);
      }
      if (!BuildPipe(p)) p.error = p.source->name + ": " + p.error;
      p.ready = true;
    }
  });
}

std::shared_ptr<Pipe> MetalDevice::Choose(std::shared_ptr<Pipe> p) {
  if (!p) return {};
  Realize(*p);
  if (!p->Made()) return {};
  if (!p->relevant) return p;
  uint32_t want = features_.load() & p->relevant;
  if (!(want & kFeatClouds)) want &= ~kFeatCloudProc;
  if (!(want & kFeatAirVolume)) want &= ~kFeatAirSmooth;
  constexpr uint32_t kBidirectional =
      kFeatEnvSky | kFeatModernLook | kFeatAirVolume | kFeatStrongMirror | kFeatSoftShadows | kFeatSkyTable | kFeatShadowMask;
  if (want == p->relevant && !(p->relevant & kBidirectional)) return p;
  std::lock_guard lock(p->variantsMutex);
  auto it = p->variants.find(want);
  if (it != p->variants.end()) return it->second->Made() ? it->second : p;
  if (p->variants.size() < 32) {
    const std::string text = SpecializeShaderSource(p->source->pixelSource, want);
    PipelineDesc desc = p->source->desc;
    desc.pixelSource = text;
    auto variant = std::make_shared<Pipe>(PendingPipeline::Of(desc));
    variant->isVariant = true;
    p->variants.emplace(want, variant);
    Schedule(variant, true);
  }
  return p;
}

bool MetalDevice::BuildPipe(Pipe& p) {
  const auto& src = *p.source;
  SpirvShader vs;
  auto load = [&](Shader& shader, const std::string& text, const std::string& entry, const char* stage, SpirvShader& spv) {
    if (shaderCache_.empty() || !CachedSpirv(text, entry.c_str(), stage, shaderCache_, &spv)) {
      // CompileSpirv's fallback compiler is shared. PrewarmSpirv uses independent DXC instances.
      static std::mutex dxc;
      std::lock_guard lock(dxc);
      spv = {};
      if (!CompileSpirv(text, entry.c_str(), stage, shaderCache_, &spv, &p.error)) return false;
    }
    for (const auto& image : spv.images)
      if (image.kind == SpirvImage::Scene && !rayTracing_) return Fail(&p.error, rayReason_);
    const uint64_t key = ShaderKey(spv);
    std::shared_ptr<Function> fn;
    {
      std::lock_guard lock(functionsMutex_);
      auto& slot = functions_[key];
      if (!slot) slot = std::make_shared<Function>();
      fn = slot;
    }
    std::call_once(fn->once, [&] {
      CompileMSL(device_, shaderCache_, key, spv, entry.c_str(), fn->shader, &fn->error);
    });
    shader = fn->shader;
    if (!shader.function) p.error = fn->error;
    return shader.function != nil;
  };
  NSError* why = nil;
  if (src.compute) {
    if (!load(p.kernel, src.source, src.entry, "cs", vs)) return false;
    p.compute = [device_ newComputePipelineStateWithFunction:p.kernel.function error:&why];
    return p.compute || Fail(&p.error, Message(why));
  }
  if (!load(p.vertex, src.vertexSource, src.vertexEntry, "vs", vs)) return false;
  SpirvShader ps;
  if (!src.pixelSource.empty() && !load(p.pixel, src.pixelSource, src.pixelEntry, "ps", ps)) return false;
  const auto& d = src.desc;
  MTLRenderPipelineDescriptor* desc = [MTLRenderPipelineDescriptor new];
  desc.label = [NSString stringWithUTF8String:d.name];
  desc.vertexFunction = p.vertex.function;
  desc.fragmentFunction = p.pixel.function;
  desc.rasterSampleCount = p.samples = Samples(d.samples);
  desc.alphaToCoverageEnabled = d.alphaToCoverage && desc.rasterSampleCount > 1;
  if (d.depthTarget) desc.depthAttachmentPixelFormat = MTLPixelFormatDepth32Float;
  if (!d.depthOnly) BlendState(desc.colorAttachments[0], d);
  if (!vs.inputs.empty()) {
    if (!d.stride) return Fail(&p.error, "missing vertex stride");
    MTLVertexDescriptor* layout = [MTLVertexDescriptor vertexDescriptor];
    layout.layouts[kVertices].stride = d.stride;
    layout.layouts[kVertices].stepFunction = MTLVertexStepFunctionPerVertex;
    for (const auto& [semantic, index] : vs.inputs) {
      auto a = std::find_if(d.attrs.begin(), d.attrs.end(), [&](const VertexAttr& attr) {
        std::string key = attr.semantic;
        for (char& c : key) c = char(std::toupper(static_cast<unsigned char>(c)));
        return key + std::to_string(attr.index) == semantic;
      });
      if (index >= 31 || a == d.attrs.end()) return Fail(&p.error, "missing vertex attribute " + semantic);
      layout.attributes[index].bufferIndex = kVertices;
      layout.attributes[index].offset = a->offset;
      layout.attributes[index].format = Attribute(a->type);
    }
    desc.vertexDescriptor = layout;
    p.needsVertex = true;
  }
  p.primitive = d.topology == Topology::Lines ? MTLPrimitiveTypeLine : MTLPrimitiveTypeTriangle;
  MTLDepthStencilDescriptor* depth = [MTLDepthStencilDescriptor new];
  depth.depthCompareFunction = d.depthTarget && d.depthTest ? MTLCompareFunctionGreaterEqual : MTLCompareFunctionAlways;
  depth.depthWriteEnabled = d.depthTarget && d.depthTest && d.depthWrite;
  p.depth = [device_ newDepthStencilStateWithDescriptor:depth];
  if (!p.depth) return Fail(&p.error, "could not make depth state");
  p.render = [device_ newRenderPipelineStateWithDescriptor:desc error:&why];
  return p.render || Fail(&p.error, Message(why));
}

// Each frame owns its upload pages until the command buffer completes. Parallel encoders share
// allocation only, never the contents of a slice. Repeated dynamic updates get disjoint slices.
Slice MetalDevice::Allocate(NSUInteger size) {
  if (!frame_ || !size || Align(size) > device_.maxBufferLength) return {};
  std::lock_guard lock(uploadMutex_);
  Frame& f = *frame_;
  const NSUInteger need = Align(size);
  while (f.page < f.pages.size() && f.cursor + need > f.pages[f.page].length) {
    ++f.page;
    f.cursor = 0;
  }
  if (f.page == f.pages.size()) {
    const NSUInteger capacity = std::min(device_.maxBufferLength, std::bit_ceil(std::max<NSUInteger>(4 << 20, need)));
    Bytes page = [device_ newBufferWithLength:capacity options:MTLResourceStorageModeShared];
    if (!page) return {};
    f.pages.push_back(page);
  }
  Slice result{f.pages[f.page], f.cursor, size};
  f.cursor += need;
  return result;
}

Buffer MetalDevice::CreateBuffer(const BufferDesc& d) {
  if (!d.dynamic) return FinishBuffer(PrepareBuffer(d));
  if (Lost() || d.kind == BufferKind::Card) return {};
  auto b = std::make_shared<BufferRec>();
  b->kind = d.kind;
  b->dynamic = true;
  b->stride = d.stride;
  return {buffers_.Add(b)};
}

// Preparation never touches the handle tables. A loading worker can fill a new shared
// resource directly since no GPU command can reference it until Finish publishes it.
std::unique_ptr<Device::Prepared> MetalDevice::PrepareBuffer(const BufferDesc& d) {
  @autoreleasepool {
    if (Lost() || d.dynamic || !d.size || Align(d.size, 4) > device_.maxBufferLength) return {};
    auto b = std::make_unique<BufferRec>();
    b->kind = d.kind;
    b->dynamic = d.dynamic;
    b->stride = d.stride;
    Bytes data = [device_ newBufferWithLength:Align(d.size, 4) options:MTLResourceStorageModeShared];
    if (!data) return {};
    if (d.data) std::memcpy(data.contents, d.data, d.size);
    else if (!d.blank) std::memset(data.contents, 0, d.size);
    b->data = {data, 0, d.size};
    return b;
  }
}

Buffer MetalDevice::FinishBuffer(std::unique_ptr<Prepared> prepared) {
  auto* rec = dynamic_cast<BufferRec*>(prepared.get());
  if (!rec || Lost()) return {};
  prepared.release();
  return {buffers_.Add(std::shared_ptr<BufferRec>(rec))};
}

Slice MetalDevice::Bound(Buffer b, BufferKind kind, uint32_t* stride) const {
  auto rec = buffers_.Get(b.id);
  if (!rec || (rec->dynamic && rec->frame != number_) ||
      (rec->kind != kind && (kind != BufferKind::Shader || rec->dynamic))) return {};
  if (stride) *stride = rec->stride;
  Slice result = rec->data;
  if (!rec->dynamic && kind == BufferKind::Shader) result.size = Align(result.size, 4);
  return result;
}

void* MetalDevice::WriteBuffer(Buffer buffer, uint32_t size) {
  auto b = buffers_.Get(buffer.id);
  if (!cmd_ || !b || !b->dynamic) return nullptr;
  b->data = Allocate(size);
  b->frame = number_;
  return b->data.CPU();
}

void MetalDevice::UpdateBuffer(Buffer buffer, const void* data, uint32_t size) {
  auto b = buffers_.Get(buffer.id);
  if (!b || !data || !size) return;
  if (!b->dynamic) return UpdateBufferRange(buffer, 0, data, size);
  if (void* dest = WriteBuffer(buffer, size)) std::memcpy(dest, data, size);
}

void MetalDevice::UpdateBufferRange(Buffer buffer, uint32_t offset, const void* data, uint32_t size) {
  BufferRange range{offset, size, data};
  UpdateBufferRanges(buffer, &range, 1);
}

bool MetalDevice::UpdateBufferRanges(Buffer buffer, const BufferRange* ranges, size_t count) {
  @autoreleasepool {
    if (!count) return true;
    auto b = buffers_.Get(buffer.id);
    if (!cmd_ || !b || !b->data.buffer || !ranges || (b->dynamic && b->frame != number_)) return false;
    NSUInteger total = 0;
    for (size_t i = 0; i < count; ++i) {
      const auto& r = ranges[i];
      if ((r.size && !r.data) || NSUInteger(r.offset) + r.size > b->data.size) return false;
      total += Align(r.size, 4);
      if (total > device_.maxBufferLength) return false;
    }
    if (!total) return true;
    Slice s = Allocate(total);
    if (!s.buffer) return false;
    Pause();
    id<MTLBlitCommandEncoder> blit = [cmd_ blitCommandEncoder];
    if (!blit) return false;
    if (profiling_) { profileHasWork_ = true; ++profileEncoders_; }
    for (size_t i = 0; i < count; ++i) {
      const auto& r = ranges[i];
      if (!r.size) continue;
      std::memcpy(s.CPU(), r.data, r.size);
      [blit copyFromBuffer:s.buffer sourceOffset:s.offset toBuffer:b->data.buffer
            destinationOffset:b->data.offset + r.offset size:r.size];
      s.offset += Align(r.size, 4);
    }
    [blit endEncoding];
    return true;
  }
}

bool Dimensions(int w, int h, int depth, int layers, int mips) {
  const int limit = depth > 1 ? 2048 : 16384;
  return w > 0 && h > 0 && w <= limit && h <= limit && depth > 0 && depth <= 2048 && layers > 0 && layers <= 2048 &&
         mips >= 1 && mips <= std::bit_width(unsigned(std::max({w, h, depth})));
}

Texture MetalDevice::FinishTexture(std::unique_ptr<Prepared> prepared) {
  auto* rec = dynamic_cast<TextureRec*>(prepared.get());
  if (!rec || Lost()) return {};
  prepared.release();
  return {textures_.Add(std::shared_ptr<TextureRec>(rec))};
}

std::unique_ptr<Device::Prepared> MetalDevice::PrepareTexture(const TextureDesc& d) {
  @autoreleasepool {
    if (Lost() || !d.data || !Dimensions(d.width, d.height, 1, d.layers, d.mips) || d.format == Format::D32 ||
        Pixel(d.format) == MTLPixelFormatInvalid || (d.cube && (d.layers != 6 || d.width != d.height))) return {};
    const int block = IsBlockCompressed(d.format) ? 4 : 1;
    if (block == 4 && !device_.supportsBCTextureCompression) return {};
    const bool swizzle = d.format == Format::A8 || d.format == Format::BC5;
    MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:Pixel(d.format)
                                      width:d.width height:d.height mipmapped:NO];
    desc.storageMode = MTLStorageModeShared;
    desc.textureType = d.cube ? MTLTextureTypeCube : d.layers > 1 ? MTLTextureType2DArray : MTLTextureType2D;
    desc.arrayLength = d.cube ? 1 : d.layers;
    desc.mipmapLevelCount = d.mips;
    desc.usage = MTLTextureUsageShaderRead | (swizzle ? MTLTextureUsagePixelFormatView : 0);
    Image t = [device_ newTextureWithDescriptor:desc];
    if (!t) return {};
    size_t at = 0;
    for (int layer = 0; layer < d.layers; ++layer) {
      for (int mip = 0; mip < d.mips; ++mip) {
        const int w = std::max(1, d.width >> mip), h = std::max(1, d.height >> mip);
        const size_t row = ((w + block - 1) / block) * BytesPerPixelOrBlock(d.format);
        const size_t bytes = row * ((h + block - 1) / block);
        if (bytes > d.dataSize - at) return {};
        [t replaceRegion:MTLRegionMake2D(0, 0, w, h) mipmapLevel:mip slice:layer
               withBytes:static_cast<const uint8_t*>(d.data) + at bytesPerRow:row bytesPerImage:0];
        at += bytes;
      }
    }
    auto rec = std::make_unique<TextureRec>();
    rec->texture = rec->view = t;
    rec->format = d.format;
    if (swizzle) {
      auto channels = MTLTextureSwizzleChannelsMake(d.format == Format::A8 ? MTLTextureSwizzleZero : MTLTextureSwizzleRed,
          d.format == Format::A8 ? MTLTextureSwizzleZero : MTLTextureSwizzleGreen, MTLTextureSwizzleZero, MTLTextureSwizzleRed);
      rec->view = [t newTextureViewWithPixelFormat:t.pixelFormat textureType:t.textureType levels:NSMakeRange(0, d.mips)
                                           slices:NSMakeRange(0, d.layers) swizzle:channels];
      if (!rec->view) return {};
    }
    return rec;
  }
}

void MetalDevice::UpdateTexture(Texture texture, int x, int y, int w, int h, const void* data, uint32_t pitch) {
  @autoreleasepool {
    auto rec = textures_.Get(texture.id);
    if (!cmd_ || !rec || rec->target || !data || x < 0 || y < 0 || w < 1 || h < 1) return;
    Image image = rec->texture;
    if (image.textureType != MTLTextureType2D || NSUInteger(x) + w > image.width || NSUInteger(y) + h > image.height) return;
    int block = IsBlockCompressed(rec->format) ? 4 : 1;
    if ((x | y | w | h) & (block - 1)) return;
    NSUInteger row = (w / block) * BytesPerPixelOrBlock(rec->format), stride = Align(row);
    if (pitch < row) return;
    Slice s = Allocate(stride * (h / block));
    if (!s.buffer) return;
    for (NSUInteger i = 0; i < NSUInteger(h / block); ++i)
      std::memcpy(static_cast<uint8_t*>(s.CPU()) + i * stride, static_cast<const uint8_t*>(data) + i * pitch, row);
    Pause();
    id<MTLBlitCommandEncoder> blit = [cmd_ blitCommandEncoder];
    if (blit && profiling_) { profileHasWork_ = true; ++profileEncoders_; }
    [blit copyFromBuffer:s.buffer sourceOffset:s.offset sourceBytesPerRow:stride sourceBytesPerImage:0
              sourceSize:MTLSizeMake(w, h, 1) toTexture:image destinationSlice:0 destinationLevel:0
       destinationOrigin:MTLOriginMake(x, y, 0)];
    [blit endEncoding];
  }
}

Image MetalDevice::Target(const TargetDesc& d) {
  if (Lost() || !Dimensions(d.width, d.height, d.depth, d.layers, d.mips) || IsBlockCompressed(d.format) ||
      Pixel(d.format) == MTLPixelFormatInvalid || (d.storage && (d.layers != 1 || d.samples > 1 || d.format == Format::D32)) ||
      (!d.storage && (d.depth != 1 || d.mips != 1))) return nil;
  MTLTextureDescriptor* desc = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:Pixel(d.format)
                                    width:d.width height:d.height mipmapped:NO];
  desc.storageMode = MTLStorageModePrivate;
  desc.usage = MTLTextureUsageShaderRead | (d.storage ? MTLTextureUsageShaderWrite : MTLTextureUsageRenderTarget);
  if (d.storage && d.format == Format::R32UI) desc.usage |= MTLTextureUsageShaderAtomic;
  desc.depth = d.depth;
  desc.arrayLength = d.layers;
  desc.mipmapLevelCount = d.mips;
  desc.sampleCount = Samples(d.samples);
  if (desc.sampleCount > 1) desc.textureType = d.layers > 1 ? MTLTextureType2DMultisampleArray : MTLTextureType2DMultisample;
  else if (d.layers > 1) desc.textureType = MTLTextureType2DArray;
  else if (d.depth > 1) desc.textureType = MTLTextureType3D;
  return [device_ newTextureWithDescriptor:desc];
}

std::unique_ptr<Device::Prepared> MetalDevice::PrepareTarget(const TargetDesc& d) {
  @autoreleasepool {
    Image t = Target(d);
    if (!t) return {};
    auto rec = std::make_unique<TextureRec>();
    rec->texture = rec->view = t;
    rec->format = d.format;
    rec->storage = d.storage;
    rec->target = true;
    if (d.storage) rec->levels.resize(d.mips);
    return rec;
  }
}

void MetalDevice::SetStorage(int slot, Texture texture, int mip) {
  if (slot < 0 || slot >= 16) return;
  storage_[slot] = nil;
  auto rec = textures_.Get(texture.id);
  if (!rec || !rec->storage || mip < 0 || size_t(mip) >= rec->levels.size()) return;
  Image t = rec->texture;
  Image __strong& view = rec->levels[mip];
  if (!view) view = t.mipmapLevelCount == 1 ? t :
      [t newTextureViewWithPixelFormat:t.pixelFormat textureType:t.textureType levels:NSMakeRange(mip, 1) slices:NSMakeRange(0, 1)];
  storage_[slot] = view;
}

Image MetalDevice::Sampled(Texture texture, const Shader& shader, const SpirvImage& image) const {
  const auto rec = textures_.Get(texture.id);
  const uint64_t bit = uint64_t{1} << (image.binding - kTexture);
  Image t = rec ? rec->view : nil;
  if (t && t.textureType != dummy_[image.kind].textureType) t = nil;
  if ((shader.depthSlots & bit) && image.kind == SpirvImage::Array)
    return t.pixelFormat == MTLPixelFormatDepth32Float ? t : dummyDepthArray_;
  if ((shader.uintSlots & bit) && image.kind == SpirvImage::Plain)
    return t.pixelFormat == MTLPixelFormatR32Uint ? t : dummyUint_;
  return t ?: dummy_[image.kind];
}

bool MetalDevice::MakeDefaults() {
  for (int i = 0; i < 6; ++i) {
    MTLSamplerDescriptor* s = [MTLSamplerDescriptor new];
    const bool linear = i != 2 && i != 4;
    s.minFilter = s.magFilter = linear ? MTLSamplerMinMagFilterLinear : MTLSamplerMinMagFilterNearest;
    s.mipFilter = linear && i != 5 ? MTLSamplerMipFilterLinear : MTLSamplerMipFilterNearest;
    s.maxAnisotropy = i == 0 ? 16 : 1;
    s.sAddressMode = s.tAddressMode = s.rAddressMode = i == 1 || i == 2 ? MTLSamplerAddressModeClampToEdge :
        i == 5 ? MTLSamplerAddressModeClampToBorderColor : MTLSamplerAddressModeRepeat;
    if (i == 5) {
      s.borderColor = MTLSamplerBorderColorTransparentBlack;
      s.compareFunction = MTLCompareFunctionGreaterEqual;
    }
    samplers_[i] = [device_ newSamplerStateWithDescriptor:s];
    if (!samplers_[i]) return false;
  }
  zero_ = [device_ newBufferWithLength:65536 options:MTLResourceStorageModeShared];
  if (!zero_) return false;
  std::memset(zero_.contents, 0, zero_.length);
  for (auto type : {MTLTextureType2D, MTLTextureType2DArray, MTLTextureTypeCube, MTLTextureType3D}) {
    MTLTextureDescriptor* d = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatRGBA8Unorm
                                   width:1 height:1 mipmapped:NO];
    d.textureType = type;
    d.storageMode = MTLStorageModeShared;
    d.usage = MTLTextureUsageShaderRead;
    Image image = [device_ newTextureWithDescriptor:d];
    if (!image) return false;
    for (int i = 0; i < (type == MTLTextureTypeCube ? 6 : 1); ++i)
      [image replaceRegion:MTLRegionMake3D(0, 0, 0, 1, 1, 1) mipmapLevel:0 slice:i withBytes:zero_.contents
               bytesPerRow:4 bytesPerImage:type == MTLTextureType3D ? 4 : 0];
    dummy_[type == MTLTextureType2D ? SpirvImage::Plain : type == MTLTextureTypeCube ? SpirvImage::Cube :
           type == MTLTextureType3D ? SpirvImage::Volume : SpirvImage::Array] = image;
  }
  TargetDesc ms;
  ms.width = ms.height = 1;
  ms.samples = 4;
  ms.format = Format::R32F;
  Image image = dummy_[SpirvImage::MultiSample] = Target(ms);
  if (!image || image.sampleCount <= 1) return false;
  Command cmd = [queue_ commandBuffer];
  MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
  pass.colorAttachments[0].texture = image;
  pass.colorAttachments[0].loadAction = MTLLoadActionClear;
  pass.colorAttachments[0].storeAction = MTLStoreActionStore;
  [[cmd renderCommandEncoderWithDescriptor:pass] endEncoding];
  TargetDesc typed;
  typed.width = typed.height = 1;
  typed.format = Format::R32UI;
  dummyUint_ = Target(typed);
  typed.format = Format::D32;
  typed.layers = 2;
  dummyDepthArray_ = Target(typed);
  if (!dummyDepthArray_ || !dummyUint_) return false;
  pass.colorAttachments[0].texture = dummyUint_;
  pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 0, 0, 0);
  pass.depthAttachment.texture = dummyDepthArray_;
  pass.depthAttachment.clearDepth = 0;
  pass.depthAttachment.loadAction = MTLLoadActionClear;
  pass.depthAttachment.storeAction = MTLStoreActionStore;
  [[cmd renderCommandEncoderWithDescriptor:pass] endEncoding];
  pass.depthAttachment.slice = 1;
  [[cmd renderCommandEncoderWithDescriptor:pass] endEncoding];
  [cmd commit];
  [cmd waitUntilCompleted];
  return cmd.status == MTLCommandBufferStatusCompleted;
}

// Pausing preserves the logical pass. Uploads, marks, geometry builds and parallel draws can
// interrupt it. Only the first encoder gets the original clear actions.
void MetalDevice::Pause() {
  [main_.encoder endEncoding];
  main_.encoder = nil;
}

void MetalDevice::EndPass() {
  if (parallel_) EndParallel();
  Pause();
  pass_ = nil;
}

bool MetalDevice::Resume(bool depth) {
  @autoreleasepool {
    if (!pass_ || !cmd_ || parallel_) return false;
    if (main_.encoder && encoderDepth_ == depth) return true;
    if (main_.encoder && profiling_) ++profileSplits_;
    Pause();
    // Full-screen pipelines without a depth attachment may also draw in a window pass.
    MTLRenderPassDescriptor* p = pass_;
    if (!depth && pass_.depthAttachment.texture) {
      p = [pass_ copy];
      p.depthAttachment.texture = nil;
    }
    encoderDepth_ = depth;
    Render encoder = [cmd_ renderCommandEncoderWithDescriptor:p];
    if (!encoder) return false;
    if (profiling_) { profileHasWork_ = true; ++profileEncoders_; }
    if (lastMark_) encoder.label = @(lastMark_);
    main_.Start(encoder);
    if (pass_.colorAttachments[0].texture) pass_.colorAttachments[0].loadAction = MTLLoadActionLoad;
    if (pass_.depthAttachment.texture) pass_.depthAttachment.loadAction = MTLLoadActionLoad;
    return true;
  }
}

void MetalDevice::BeginPass(const PassDesc& requested) {
  @autoreleasepool {
    EndPass();
    if (!cmd_) return;
    PassDesc p = requested.window && ViewWindowOn() ? ViewWindowPass(requested) : requested;
    Image color = nil, depth = nil;
    if (p.window) {
      color = photo_ ? photoBack_ : back_;
      depth = photo_ ? photoDepth_ : depth_;
      p.depthLayer = 0;
    } else {
      auto c = textures_.Get(p.color.id), d = textures_.Get(p.depth.id);
      if (p.color && (!c || !c->target || c->storage || c->format == Format::D32)) return;
      if (p.depth && (!d || d->format != Format::D32)) return;
      if (c) color = c->texture;
      if (d) depth = d->texture;
      for (auto& t : main_.state.textures) if (t == p.color || t == p.depth) t = {};
    }
    if (!color && !depth) return;
    if (depth && (p.depthLayer < 0 || NSUInteger(p.depthLayer) >= depth.arrayLength)) return;
    if (color && depth && (color.width != depth.width || color.height != depth.height || color.sampleCount != depth.sampleCount)) return;
    pass_ = [MTLRenderPassDescriptor renderPassDescriptor];
    if (color) {
      auto* a = pass_.colorAttachments[0];
      a.texture = color;
      a.loadAction = p.clearColor ? MTLLoadActionClear : MTLLoadActionLoad;
      a.clearColor = MTLClearColorMake(p.clearValue[0], p.clearValue[1], p.clearValue[2], p.clearValue[3]);
      a.storeAction = MTLStoreActionStore;
    }
    if (depth) {
      auto* a = pass_.depthAttachment;
      a.texture = depth;
      a.slice = p.depthLayer;
      a.loadAction = p.clearDepth ? MTLLoadActionClear : MTLLoadActionLoad;
      a.clearDepth = 0;
      a.storeAction = MTLStoreActionStore;
    }
    Resume(depth != nil);  // A pass with no draws still clears its attachments.
  }
}

void MetalDevice::Resolve(Texture from, Texture to) {
  @autoreleasepool {
    if (profiling_) FlushProfile(lastMark_);
    EndPass();
    auto a = textures_.Get(from.id), b = textures_.Get(to.id);
    if (!cmd_ || !a || !b || !a->target || !b->target || a->storage || b->storage || a->format == Format::D32 ||
        a->format != b->format) return;
    Image src = a->texture, dst = b->texture;
    if (src.sampleCount <= 1 || dst.sampleCount != 1 || src.width != dst.width || src.height != dst.height) return;
    MTLRenderPassDescriptor* p = [MTLRenderPassDescriptor renderPassDescriptor];
    auto* color = p.colorAttachments[0];
    color.texture = src;
    color.resolveTexture = dst;
    color.loadAction = MTLLoadActionLoad;
    // Preserve multisample source so intermediate resolves (e.g. Post::CopyBehind) stay valid on TBDR.
    color.storeAction = MTLStoreActionStoreAndMultisampleResolve;
    [[cmd_ renderCommandEncoderWithDescriptor:p] endEncoding];
    if (profiling_) { profileHasWork_ = true; ++profileEncoders_; FlushProfile("resolve"); }
  }
}

bool MetalDevice::CopyTexture(Texture from, Texture to) {
  @autoreleasepool {
    auto a = textures_.Get(from.id), b = textures_.Get(to.id);
    if (!cmd_ || !a || !b || !a->texture || !b->texture) return false;
    Image src = a->texture, dst = b->texture;
    if (src.pixelFormat != dst.pixelFormat || src.sampleCount != dst.sampleCount ||
        src.width != dst.width || src.height != dst.height) return false;
    EndPass();
    id<MTLBlitCommandEncoder> blit = [cmd_ blitCommandEncoder];
    if (!blit) return false;
    if (profiling_) { profileHasWork_ = true; ++profileEncoders_; }
    if (lastMark_) blit.label = @(lastMark_);
    [blit copyFromTexture:src sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
               sourceSize:MTLSizeMake(src.width, src.height, 1) toTexture:dst
         destinationSlice:0 destinationLevel:0 destinationOrigin:MTLOriginMake(0, 0, 0)];
    [blit endEncoding];
    return true;
  }
}

void MetalDevice::SetPipeline(Pipeline pipeline) {
  auto p = pipelines_.Get(pipeline.id);
  if (p && p->source->compute) compute_ = Choose(p);
  else main_.SetPipeline(pipeline);
}

void MetalDevice::BindBuffers(const Bindings& state, Render render, Compute compute, bool lengths) {
  __unsafe_unretained id<MTLBuffer> data[6];
  NSUInteger offsets[6]{};
  uint32_t sizes[32]{};
  for (int i = 0; i < 6; ++i) {
    const Slice& s = state.buffers[i];
    data[i] = s.buffer ?: zero_;
    offsets[i] = s.offset;
    sizes[i] = uint32_t(s.buffer ? s.size : zero_.length);
  }
  sizes[kLengths] = sizeof sizes;
  if (compute) {
    [compute setBuffers:data offsets:offsets withRange:NSMakeRange(0, 6)];
    if (lengths) [compute setBytes:sizes length:sizeof sizes atIndex:kLengths];
  } else {
    [render setVertexBuffers:data offsets:offsets withRange:NSMakeRange(0, 6)];
    [render setFragmentBuffers:data offsets:offsets withRange:NSMakeRange(0, 6)];
    [render setVertexBuffer:state.vertex.buffer offset:state.vertex.offset atIndex:kVertices];
    if (lengths) {
      sizes[kVertices] = uint32_t(state.vertex.size);
      [render setVertexBytes:sizes length:sizeof sizes atIndex:kLengths];
      [render setFragmentBytes:sizes length:sizeof sizes atIndex:kLengths];
    }
  }
}

bool MetalDevice::BindImages(const Shader& shader, const Bindings& state, Render render, Compute compute, bool vertex,
                             __unsafe_unretained id<MTLAccelerationStructure>* boundScene) {
  if (profiling_) ++profileBindImg_;
  for (const auto& image : shader.images) {
    if (image.kind == SpirvImage::Scene) {
      auto scene = structures_.Get(state.scenes[image.binding - kTexture].id);
      if (!scene || !scene->scene) scene = structures_.Get(emptyScene_.id);
      if (!scene || !scene->structure) return false;
      const auto& refs = scene->resources;
      if (compute) {
        [compute setAccelerationStructure:scene->structure atBufferIndex:kScene];
        if (!refs.empty()) {
          if (profiling_) profileUseRes_ += int(refs.size());
          [compute useResources:refs.data() count:refs.size() usage:MTLResourceUsageRead];
        }
      } else if (!boundScene || *boundScene != scene->structure) {
        if (boundScene) *boundScene = scene->structure;
        if (vertex) [render setVertexAccelerationStructure:scene->structure atBufferIndex:kScene];
        else [render setFragmentAccelerationStructure:scene->structure atBufferIndex:kScene];
        if (!refs.empty()) {
          if (profiling_) profileUseRes_ += int(refs.size());
          [render useResources:refs.data() count:refs.size() usage:MTLResourceUsageRead
                        stages:vertex ? MTLRenderStageVertex : MTLRenderStageFragment];
        }
      }
      continue;
    }
    for (unsigned i = 0; i < image.count; ++i) {
      if (image.kind >= SpirvImage::Storage) {
        const unsigned slot = image.binding - kStorage + i;
        Image t = storage_[slot];
        if (!t || !compute || (t.textureType == MTLTextureType3D) != (image.kind == SpirvImage::StorageVolume)) return false;
        [compute setTexture:t atIndex:kWritable + slot];
      } else {
        const unsigned slot = image.binding - kTexture + i;
        Image t = Sampled(state.textures[slot], shader, image);
        if (compute) [compute setTexture:t atIndex:slot];
        else if (vertex) [render setVertexTexture:t atIndex:slot];
        else [render setFragmentTexture:t atIndex:slot];
      }
    }
  }
  return true;
}

void MetalDevice::Dispatch(uint32_t x, uint32_t y, uint32_t z) {
  @autoreleasepool {
    EndPass();
    if (!cmd_ || !compute_ || !x || !y || !z) return;
    const auto& shader = compute_->kernel;
    Compute enc = nil;
    if (pendingComputeMark_ && frame_->counters && frame_->computeMarks.size() < 8) {
      const NSUInteger base = 64 + frame_->computeMarks.size() * 2;
      auto* d = [MTLComputePassDescriptor computePassDescriptor];
      auto* a = d.sampleBufferAttachments[0];
      a.sampleBuffer = frame_->counters;
      a.startOfEncoderSampleIndex = base;
      a.endOfEncoderSampleIndex = base + 1;
      frame_->computeMarks.emplace_back(pendingComputeMark_, base);
      pendingComputeMark_ = nullptr;
      enc = [cmd_ computeCommandEncoderWithDescriptor:d];
    } else {
      pendingComputeMark_ = nullptr;
      enc = [cmd_ computeCommandEncoder];
    }
    if (enc && lastMark_) enc.label = @(lastMark_);
    if (enc && profiling_) { profileHasWork_ = true; ++profileEncoders_; ++profileDraws_; }
    [enc setComputePipelineState:compute_->compute];
    for (int i = 0; i < 6; ++i) [enc setSamplerState:samplers_[i] atIndex:i];
    BindBuffers(main_.state, nil, enc, shader.lengths);
    if (BindImages(shader, main_.state, nil, enc, false))
      [enc dispatchThreadgroups:MTLSizeMake(x, y, z) threadsPerThreadgroup:shader.group];
    [enc endEncoding];  // tracked writes visible to every following dispatch and render encoder
  }
}

void DrawRecorder::Start(Render enc) {
  encoder = enc;
  pipelineDirty = texturesDirty = buffersDirty = true;
  boundVertexScene = boundFragmentScene = nil;
  Image t = device_.pass_.colorAttachments[0].texture ?: device_.pass_.depthAttachment.texture;
  MTLViewport viewport{0, 0, double(t.width), double(t.height), 0, 1};
  [enc setViewport:viewport];
  for (int i = 0; i < 6; ++i) {
    [enc setVertexSamplerState:device_.samplers_[i] atIndex:i];
    [enc setFragmentSamplerState:device_.samplers_[i] atIndex:i];
  }
}

void DrawRecorder::SetPipeline(Pipeline pipeline) {
  auto p = device_.pipelines_.Get(pipeline.id);
  if (p && p->source->compute) return;
  p = device_.Choose(p);
  if (state.pipe == p) return;
  state.pipe = std::move(p);
  pipelineDirty = buffersDirty = texturesDirty = true;
}

void DrawRecorder::SetConstants(int slot, const void* data, uint32_t size) {
  if (slot < 0 || slot >= 4 || !data || !size) return;
  Slice s = device_.Allocate(size);
  if (s.buffer) std::memcpy(s.CPU(), data, size);
  state.buffers[slot] = s;
  buffersDirty = true;
}

void DrawRecorder::SetTexture(int slot, Texture texture) {
  if (slot < 0 || slot >= kTextureSlots || state.textures[slot] == texture) return;
  state.textures[slot] = texture;
  texturesDirty = true;
}

void DrawRecorder::SetVertexBuffer(Buffer b) {
  state.vertex = device_.Bound(b, BufferKind::Vertex);
  buffersDirty = true;
}

void DrawRecorder::SetIndexBuffer(Buffer b) {
  state.index = device_.Bound(b, BufferKind::Index, &state.indexStride);
}

void DrawRecorder::SetShaderBuffer(Buffer b, int slot) {
  if (slot < 0 || slot > 1) return;
  state.buffers[4 + slot] = device_.Bound(b, BufferKind::Shader);
  buffersDirty = true;
}

bool DrawRecorder::Bind() {
  if (!device_.pass_ || !state.pipe || !state.pipe->render || (state.pipe->needsVertex && !state.vertex.buffer)) return false;
  const auto& p = *state.pipe;
  const auto& d = p.source->desc;
  if (pipelineDirty || !encoder) {
    Image color = device_.pass_.colorAttachments[0].texture;
    Image depth = device_.pass_.depthAttachment.texture;
    if ((d.depthTarget && !depth) || (d.depthOnly ? color != nil : !color || color.pixelFormat != Pixel(d.colorFormat))) return false;
    if ((color ?: depth).sampleCount != p.samples) return false;
    if (this == &device_.main_) {
      if (!device_.Resume(d.depthTarget)) return false;
    } else if (!encoder || d.depthTarget != (depth != nil)) return false;
    [encoder setRenderPipelineState:p.render];
    [encoder setDepthStencilState:p.depth];
    [encoder setFrontFacingWinding:d.frontCounterClockwise ? MTLWindingCounterClockwise : MTLWindingClockwise];
    [encoder setCullMode:d.cull == Cull::None ? MTLCullModeNone : d.cull == Cull::Back ? MTLCullModeBack : MTLCullModeFront];
    [encoder setDepthBias:d.depthBias slopeScale:0 clamp:0];
    pipelineDirty = false;
  }
  if (buffersDirty) {
    device_.BindBuffers(state, encoder, nil, p.vertex.lengths || p.pixel.lengths);
    buffersDirty = false;
  }
  if (texturesDirty) {
    if (!device_.BindImages(p.vertex, state, encoder, nil, true, &boundVertexScene) ||
        !device_.BindImages(p.pixel, state, encoder, nil, false, &boundFragmentScene)) return false;
    texturesDirty = false;
  }
  return true;
}

void DrawRecorder::Draw(uint32_t count, uint32_t first, uint32_t instances) {
  if (!count || !instances || !Bind()) return;
  [encoder drawPrimitives:state.pipe->primitive vertexStart:first vertexCount:count instanceCount:instances];
  ++draws;
  if (device_.profiling_) {
    ++device_.profileDraws_;
    if (state.pipe && state.pipe->source) {
      static const bool eachDraw = std::getenv("MOHO64_METAL_PROFILE_DRAWS") != nullptr;
      if (eachDraw) {
        std::string lbl = std::string(device_.lastMark_ ? device_.lastMark_ : "?") + " | " + state.pipe->source->name +
                          (state.pipe->isVariant ? " [VAR]" : " [BASE]") + " len=" + std::to_string(state.pipe->pixel.mslBytes / 1024) + "K";
        device_.FlushProfile(lbl.c_str());
      }
    }
  }
}

void DrawRecorder::DrawIndexed(uint32_t count, uint32_t first, int32_t base, uint32_t instances) {
  const auto& ix = state.index;
  if (!count || !instances || !ix.buffer || (NSUInteger(first) + count) * state.indexStride > ix.size || !Bind()) return;
  [encoder drawIndexedPrimitives:state.pipe->primitive indexCount:count
         indexType:state.indexStride == 2 ? MTLIndexTypeUInt16 : MTLIndexTypeUInt32
         indexBuffer:ix.buffer indexBufferOffset:ix.offset + NSUInteger(first) * state.indexStride
         instanceCount:instances baseVertex:base baseInstance:0];
  ++draws;
  if (device_.profiling_) {
    ++device_.profileDraws_;
    if (state.pipe && state.pipe->source) {
      static const bool eachDraw = std::getenv("MOHO64_METAL_PROFILE_DRAWS") != nullptr;
      if (eachDraw) {
        std::string lbl = std::string(device_.lastMark_ ? device_.lastMark_ : "?") + " | " + state.pipe->source->name +
                          (state.pipe->isVariant ? " [VAR]" : " [BASE]") + " len=" + std::to_string(state.pipe->pixel.mslBytes / 1024) + "K";
        device_.FlushProfile(lbl.c_str());
      }
    }
  }
}

void DrawRecorder::DrawIndexedIndirect(Buffer arguments, uint32_t offset) {
  const Slice args = device_.Bound(arguments, BufferKind::Card);
  const auto& ix = state.index;
  if (!args.buffer || !ix.buffer || offset % 4 || offset + sizeof(MTLDrawIndexedPrimitivesIndirectArguments) > args.size || !Bind()) return;
  [encoder drawIndexedPrimitives:state.pipe->primitive indexType:state.indexStride == 2 ? MTLIndexTypeUInt16 : MTLIndexTypeUInt32
         indexBuffer:ix.buffer indexBufferOffset:ix.offset indirectBuffer:args.buffer indirectBufferOffset:args.offset + offset];
  ++draws;
  if (device_.profiling_) {
    ++device_.profileDraws_;
    if (state.pipe && state.pipe->source) {
      static const bool eachDraw = std::getenv("MOHO64_METAL_PROFILE_DRAWS") != nullptr;
      if (eachDraw) {
        std::string lbl = std::string(device_.lastMark_ ? device_.lastMark_ : "?") + " | " + state.pipe->source->name +
                          (state.pipe->isVariant ? " [VAR]" : " [BASE]") + " len=" + std::to_string(state.pipe->pixel.mslBytes / 1024) + "K";
        device_.FlushProfile(lbl.c_str());
      }
    }
  }
}

bool MetalDevice::BeginParallel(int count) {
  @autoreleasepool {
    if (!cmd_ || parallel_ || !pass_ || count < 1 || count > ParallelRecorders()) return false;
    Pause();
    parallel_ = [cmd_ parallelRenderCommandEncoderWithDescriptor:pass_];
    if (!parallel_) return false;
    if (lastMark_) parallel_.label = [NSString stringWithFormat:@"parallel:%s", lastMark_];
    // Metal executes child encoders in creation order, independent of which worker finishes first.
    for (int i = 0; i < count; ++i) {
      Render enc = [parallel_ renderCommandEncoder];
      if (!enc) { EndParallel(); return false; }
      auto r = std::make_unique<DrawRecorder>(*this);
      r->state = main_.state;
      r->Start(enc);
      recorders_.push_back(std::move(r));
    }
    return true;
  }
}

void MetalDevice::EndParallel() {
  if (!parallel_) return;
  for (auto& r : recorders_) {
    [r->encoder endEncoding];
    main_.draws += r->draws;
  }
  if (!recorders_.empty()) main_.state = std::move(recorders_.back()->state);
  recorders_.clear();
  [parallel_ endEncoding];
  parallel_ = nil;
}

// Triangle descriptors need the position at a stride-aligned vertex offset. A position embedded
// later in the record can still use the original stride after copying its contiguous byte range.
Structure MetalDevice::CreateGeometry(const GeometryPart* parts, int count) {
  @autoreleasepool {
    if (!rayTracing_ || Lost() || !parts || count <= 0) return {};
    auto* desc = [MTLPrimitiveAccelerationStructureDescriptor descriptor];
    auto* geometries = [NSMutableArray<MTLAccelerationStructureGeometryDescriptor*> arrayWithCapacity:count];
    struct Copy { Bytes src, dst; NSUInteger offset, length; };
    std::vector<Copy> copies;
    auto aligned = [&](Bytes src, NSUInteger& offset, NSUInteger length, NSUInteger stride) -> Bytes {
      if (!(offset % stride) && !(offset % 4)) return src;
      Bytes dst = [device_ newBufferWithLength:Align(length) options:MTLResourceStorageModePrivate];
      if (dst) copies.push_back({src, dst, offset, length});
      offset = 0;
      return dst;
    };
    for (int i = 0; i < count; ++i) {
      const auto& p = parts[i];
      auto v = buffers_.Get(p.vertices.id);
      if (!v || v->kind != BufferKind::Vertex || v->dynamic || !p.vertexCount || v->stride < 12 ||
          v->stride % 4 || p.positionOffset > v->stride - 12) return {};
      NSUInteger offset = NSUInteger(p.firstVertex) * v->stride + p.positionOffset;
      NSUInteger length = NSUInteger(p.vertexCount - 1) * v->stride + 12;
      if (offset > v->data.size || length > v->data.size - offset) return {};
      auto* g = [MTLAccelerationStructureTriangleGeometryDescriptor descriptor];
      g.vertexBuffer = aligned(v->data.buffer, offset, length, v->stride);
      if (!g.vertexBuffer) return {};
      g.vertexBufferOffset = offset;
      g.vertexFormat = MTLAttributeFormatFloat3;
      g.vertexStride = v->stride;
      g.opaque = p.opaque;
      g.triangleCount = p.vertexCount / 3;
      if (p.indices) {
        auto ix = buffers_.Get(p.indices.id);
        if (!ix || ix->kind != BufferKind::Index || ix->dynamic || (ix->stride != 2 && ix->stride != 4)) return {};
        offset = NSUInteger(p.firstIndex) * ix->stride;
        length = NSUInteger(p.indexCount) * ix->stride;
        if (offset + length > ix->data.size) return {};
        g.indexBuffer = aligned(ix->data.buffer, offset, length, ix->stride);
        if (!g.indexBuffer) return {};
        g.indexBufferOffset = offset;
        g.indexType = ix->stride == 2 ? MTLIndexTypeUInt16 : MTLIndexTypeUInt32;
        g.triangleCount = p.indexCount / 3;
      }
      if (!g.triangleCount) return {};
      [geometries addObject:g];
    }
    desc.geometryDescriptors = geometries;
    Pause();
    // Models may be prepared between frames. Submit those builds on the same queue as the frames.
    const bool standalone = !cmd_;
    if (standalone) cmd_ = [queue_ commandBuffer];
    if (!cmd_) return {};
    if (!copies.empty()) {
      auto blit = [cmd_ blitCommandEncoder];
      for (const Copy& c : copies)
        [blit copyFromBuffer:c.src sourceOffset:c.offset toBuffer:c.dst destinationOffset:0 size:c.length];
      [blit endEncoding];
    }
    auto rec = std::make_shared<StructureRec>();
    const bool made = BuildAS(*rec, desc, false);
    if (standalone) {
      dispatch_group_enter(submitted_);
      [cmd_ addCompletedHandler:^(Command done) {
        @autoreleasepool {
          if (done.status == MTLCommandBufferStatusError) Lose(Message(done.error));
          dispatch_group_leave(submitted_);
        }
      }];
      [cmd_ commit];
      cmd_ = nil;
    }
    return made ? Structure{structures_.Add(rec)} : Structure{};
  }
}

bool MetalDevice::BuildAS(StructureRec& rec, MTLAccelerationStructureDescriptor* desc, bool refit) {
  const MTLAccelerationStructureSizes sizes = [device_ accelerationStructureSizesWithDescriptor:desc];
  const NSUInteger need = std::max<NSUInteger>(256, sizes.accelerationStructureSize);
  if (!rec.structure || rec.structure.size < need) {
    rec.structure = [device_ newAccelerationStructureWithSize:Align(need)];
    refit = false;
  }
  if (!rec.structure) return false;
  const NSUInteger scratch = std::max<NSUInteger>(256, refit ? sizes.refitScratchBufferSize : sizes.buildScratchBufferSize);
  if (scratch_.length < scratch) scratch_ = [device_ newBufferWithLength:Align(scratch) options:MTLResourceStorageModePrivate];
  if (!scratch_) return false;
    id<MTLAccelerationStructureCommandEncoder> enc = [cmd_ accelerationStructureCommandEncoder];
    if (!enc) return false;
    if (profiling_) { profileHasWork_ = true; ++profileEncoders_; }
    enc.label = refit ? @"AS refit" : @"AS build";
  if (!rec.resources.empty()) [enc useResources:rec.resources.data() count:rec.resources.size() usage:MTLResourceUsageRead];
  if (refit)
    [enc refitAccelerationStructure:rec.structure descriptor:desc destination:nil scratchBuffer:scratch_ scratchBufferOffset:0];
  else
    [enc buildAccelerationStructure:rec.structure descriptor:desc scratchBuffer:scratch_ scratchBufferOffset:0];
  [enc endEncoding];
  return true;
}

bool MetalDevice::MakeScene(Structure* handle, const SceneInstance* instances, uint32_t count, bool allowRefit, bool rebuild) {
  @autoreleasepool {
    if (!rayTracing_ || !cmd_ || !handle || (count && !instances)) return false;
    EndPass();
    auto old = structures_.Get(handle->id);
    if (old && !old->scene) return false;
    using Instance = MTLAccelerationStructureUserIDInstanceDescriptor;
    Slice data = Allocate(sizeof(Instance) * std::max(1u, count));
    if (!data.buffer) return false;
    auto* refs = [NSMutableArray<id<MTLAccelerationStructure>> array];
    auto rec = std::make_shared<StructureRec>();
    std::unordered_map<uint32_t, uint32_t> indices;
    uint32_t n = 0;
    for (uint32_t i = 0; i < count; ++i) {
      const auto& src = instances[i];
      auto g = structures_.Get(src.geometry.id);
      if (!g || g->scene || !g->structure) continue;
      auto [it, added] = indices.try_emplace(src.geometry.id, uint32_t(refs.count));
      if (added) {
        [refs addObject:g->structure];
        rec->resources.push_back(g->structure);
      }
      Instance instance{};
      for (int col = 0; col < 4; ++col)
        for (int row = 0; row < 3; ++row)
          instance.transformationMatrix.columns[col].elements[row] = src.transform[4 * row + col];
      // Match D3D12/Vulkan (instance flags = 0): let each geometry's opacity and each ray's cull flags control hits.
      instance.options = MTLAccelerationStructureInstanceOptionNone;
      instance.userID = src.id & 0xffffffu;
      instance.mask = src.mask;
      instance.accelerationStructureIndex = it->second;
      std::memcpy(static_cast<uint8_t*>(data.CPU()) + n++ * sizeof instance, &instance, sizeof instance);
    }
    auto* desc = [MTLInstanceAccelerationStructureDescriptor descriptor];
    desc.instanceDescriptorType = MTLAccelerationStructureInstanceDescriptorTypeUserID;
    desc.instanceDescriptorBuffer = data.buffer;
    desc.instanceDescriptorBufferOffset = data.offset;
    desc.instanceDescriptorStride = sizeof(Instance);
    desc.instanceCount = n;
    desc.instancedAccelerationStructures = refs;
    desc.usage = MTLAccelerationStructureUsageNone;
    if (allowRefit) desc.usage |= MTLAccelerationStructureUsageRefit;
    rec->scene = desc;
    const bool refit = allowRefit && !rebuild && old && old->scene.instanceCount == n &&
                       (old->scene.usage & MTLAccelerationStructureUsageRefit);
    if (old && refit) rec->structure = old->structure;
    if (!BuildAS(*rec, desc, refit)) return false;
    if (old) {
      std::lock_guard lock(mutex_);
      retired_.push_back(std::move(old));
      structures_.items[handle->id] = rec;
    } else {
      handle->id = structures_.Add(rec);
    }
    main_.texturesDirty = true;
    return true;
  }
}

void MetalDevice::BuildScene(Structure* scene, const SceneInstance* instances, uint32_t count) {
  if (!MakeScene(scene, instances, count, false, true) && scene && *scene && rayTracing_ && cmd_) {
    Destroy(*scene);
    *scene = {};
  }
}

bool MetalDevice::RefitScene(Structure* scene, const SceneInstance* instances, uint32_t count, bool rebuild) {
  return MakeScene(scene, instances, count, true, rebuild);
}

void MetalDevice::SetScene(int slot, Structure scene) {
  if (slot < 0 || slot >= kTextureSlots) return;
  main_.state.scenes[slot] = scene;
  main_.texturesDirty = true;
}

bool MetalDevice::MakePresenter(std::string* error) {
  NSString* source = [NSString stringWithUTF8String:R"metal(
    #include <metal_stdlib>
    using namespace metal;
    struct Vertex { float4 position [[position]]; float2 uv; };
    vertex Vertex fullscreen(uint i [[vertex_id]]) {
      float2 uv = float2((i << 1) & 2u, i & 2u);
      return {float4(uv * float2(2, -2) + float2(-1, 1), 0, 1), uv};
    }
    fragment float4 presentColor(Vertex in [[stage_in]], texture2d<float> picture [[texture(0)]]) {
      constexpr sampler nearest(coord::normalized, address::clamp_to_edge, filter::nearest);
      return picture.sample(nearest, in.uv);
    }
  )metal"];
  NSError* why = nil;
  id<MTLLibrary> lib = Library(device_, source, &why);
  if (!lib) return Fail(error, "presentation shader: " + Message(why));
  auto* p = [MTLRenderPipelineDescriptor new];
  p.vertexFunction = [lib newFunctionWithName:@"fullscreen"];
  p.fragmentFunction = [lib newFunctionWithName:@"presentColor"];
  p.colorAttachments[0].pixelFormat = MTLPixelFormatBGRA8Unorm;
  presenter_ = [device_ newRenderPipelineStateWithDescriptor:p error:&why];
  return presenter_ || Fail(error, "presentation pipeline: " + Message(why));
}

void MetalDevice::Configure(CAMetalLayer* layer, int w, int h, bool sync) {
  layer.device = device_;
  layer.pixelFormat = MTLPixelFormatBGRA8Unorm;
  layer.framebufferOnly = YES;
  layer.displaySyncEnabled = sync;
  layer.allowsNextDrawableTimeout = YES;
  if (w > 0 && h > 0) layer.drawableSize = CGSizeMake(w, h);
}

bool MetalDevice::WindowImages(int width, int height, Image __strong& color, Image __strong& depth) {
  @autoreleasepool {
    TargetDesc d;
    d.width = std::max(1, width);
    d.height = std::max(1, height);
    Image c = Target(d);
    d.format = Format::D32;
    Image z = Target(d);
    if (!c || !z) return false;
    color = c;
    depth = z;
    return true;
  }
}

void MetalDevice::Resize(int width, int height) {
  width = std::max(0, width);
  height = std::max(0, height);
  if (cmd_) {
    resizeW_ = width;
    resizeH_ = height;
    return;
  }
  resizeW_ = resizeH_ = -1;
  if (width == width_ && height == height_ && back_) return;
  if (!WindowImages(width, height, back_, depth_)) return;
  width_ = width;
  height_ = height;
  if (width && height) layer_.drawableSize = CGSizeMake(width, height);
}

bool MetalDevice::SetPhotoWindow(int w, int h) {
  if (cmd_) return false;
  photo_ = false;
  if (w < 0 || h < 0) photoBack_ = photoDepth_ = nil;
  if (w <= 0 || h <= 0) return true;
  if (w > 16384 || h > 16384) return false;
  if ((!photoBack_ || NSUInteger(w) != photoBack_.width || NSUInteger(h) != photoBack_.height) && !WindowImages(w, h, photoBack_, photoDepth_)) return false;
  photo_ = true;
  return true;
}

int MetalDevice::AddWindow(const WindowDesc& desc, std::string* error) {
  if (cmd_ || !desc.window || desc.width <= 0 || desc.height <= 0 || Lost()) {
    Fail(error, "an extra window needs a layer and positive dimensions between frames");
    return -1;
  }
  auto w = std::make_shared<ExtraWindow>();
  w->layer = (__bridge CAMetalLayer*)desc.window;
  w->width = desc.width;
  w->height = desc.height;
  Configure(w->layer, w->width, w->height, false);
  Acquire(w);
  return int(windows_.Add(w));
}

void MetalDevice::ResizeWindow(int window, int width, int height) {
  auto w = windows_.Get(window);
  if (!w || cmd_) return;
  w->width = std::max(0, width);
  w->height = std::max(0, height);
  if (width > 0 && height > 0) w->layer.drawableSize = CGSizeMake(width, height);
  {
    std::lock_guard lock(w->mutex);
    w->available = nil;
  }
  Acquire(w);
}

bool MetalDevice::ShowInWindow(int window, Texture picture) {
  auto w = windows_.Get(window);
  auto t = textures_.Get(picture.id);
  if (!cmd_ || photo_ || !w || !t || !t->target || t->format != Format::RGBA8 || t->texture.textureType != MTLTextureType2D ||
      t->texture.width != NSUInteger(w->width) || t->texture.height != NSUInteger(w->height)) return false;
  if (!w->held) {
    std::lock_guard lock(w->mutex);
    Image drawable = w->available.texture;
    if (drawable && drawable.width == NSUInteger(w->width) && drawable.height == NSUInteger(w->height)) w->held = w->available;
    w->available = nil;
  }
  Acquire(w);
  if (!w->held) return false;
  w->picture = t->texture;
  return true;
}

void MetalDevice::CaptureInWindow(int window, std::vector<uint8_t>* out) {
  if (auto w = windows_.Get(window)) {
    w->capture = out;
    if (out) out->clear();
  }
}

void MetalDevice::Show(Image picture, id<CAMetalDrawable> drawable) {
  if (!picture || !drawable || !drawable.texture) return;
  auto* pass = [MTLRenderPassDescriptor renderPassDescriptor];
  pass.colorAttachments[0].texture = drawable.texture;
  pass.colorAttachments[0].loadAction = MTLLoadActionDontCare;
  pass.colorAttachments[0].storeAction = MTLStoreActionStore;
  Render enc = [cmd_ renderCommandEncoderWithDescriptor:pass];
  if (!enc) return;
  [enc setRenderPipelineState:presenter_];
  [enc setFragmentTexture:picture atIndex:0];
  [enc drawPrimitives:MTLPrimitiveTypeTriangle vertexStart:0 vertexCount:3];
  [enc endEncoding];
  [cmd_ presentDrawable:drawable];
}

Readback MetalDevice::Capture(Image picture) {
  Readback result;
  result.width = picture.width;
  result.height = picture.height;
  result.pitch = Align(result.width * 4);
  const NSUInteger size = result.pitch * result.height;
  if (!size || size > device_.maxBufferLength) return {};
  result.bytes = [device_ newBufferWithLength:size options:MTLResourceStorageModeShared];
  if (!result.bytes) return {};
  id<MTLBlitCommandEncoder> blit = [cmd_ blitCommandEncoder];
  if (!blit) return {};
  [blit copyFromTexture:picture sourceSlice:0 sourceLevel:0 sourceOrigin:MTLOriginMake(0, 0, 0)
             sourceSize:MTLSizeMake(result.width, result.height, 1) toBuffer:result.bytes
      destinationOffset:0 destinationBytesPerRow:result.pitch destinationBytesPerImage:0];
  [blit endEncoding];
  result.submitted = cmd_;
  return result;
}

int MetalDevice::TakeCapture(std::vector<uint8_t>* out) {
  int result = pending_.Take(out, false);
  if (result != 0) pending_ = {};
  return result;
}

void MetalDevice::ApplyLimit() {
  if (limited_ == wantLimited_ || cmd_) return;
  if (wantLimited_) dispatch_semaphore_wait(slots_, DISPATCH_TIME_FOREVER);
  else dispatch_semaphore_signal(slots_);
  limited_ = wantLimited_;
}

bool MetalDevice::SetLatencyLimiter(bool on) {
  wantLimited_ = on;
  ApplyLimit();
  return true;
}

void MetalDevice::WaitForNextFrame() {
  if (cmd_ || Lost()) return;
  ApplyLimit();
  if (limited_ && !reserved_) {
    dispatch_semaphore_wait(slots_, DISPATCH_TIME_FOREVER);
    reserved_ = true;
  }
}

void MetalDevice::BeginFrame(const float clear[4]) {
  @autoreleasepool {
    if (cmd_ || Lost()) return;
    if (resizeW_ >= 0) Resize(resizeW_, resizeH_);
    ApplyLimit();
    if (!reserved_) dispatch_semaphore_wait(slots_, DISPATCH_TIME_FOREVER);
    reserved_ = false;
    Frame& f = frames_[number_++ % kFrames];
    [f.submitted waitUntilCompleted];
    f.submitted = nil;
    if (std::getenv("MOHO64_METAL_TRACE_ERRORS")) {
      auto* cbd = [MTLCommandBufferDescriptor new];
      cbd.errorOptions = MTLCommandBufferErrorOptionEncoderExecutionStatus;
      cmd_ = [queue_ commandBufferWithDescriptor:cbd];
    } else {
      cmd_ = [queue_ commandBuffer];
    }
    if (!cmd_) {
      dispatch_semaphore_signal(slots_);
      Lose("could not allocate a command buffer");
      return;
    }
    frame_ = &f;
    f.page = f.cursor = 0;
    f.marks.clear();
    f.computeMarks.clear();
    pendingComputeMark_ = nullptr;
    main_.state = {};
    main_.draws = 0;
    compute_.reset();
    for (auto& t : storage_) t = nil;
    if (drawsLast_ >= 20) ++worldFrames_;
    profiling_ = (profileTarget_ > 0 && worldFrames_ == profileTarget_);
    if (profiling_) {
      profileEntries_.clear();
      profileHasWork_ = false;
      profileDraws_ = profileEncoders_ = profileSplits_ = profileUseRes_ = profileBindImg_ = 0;
      lastMark_ = "begin";
    }
    if (rayTracing_ && !emptyScene_) BuildScene(&emptyScene_, nullptr, 0);
    PassDesc window;
    window.window = true;
    if (clear) std::memcpy(window.clearValue, clear, sizeof window.clearValue);
    BeginPass(window);
  }
}

// Timestamp marks can occur in the middle of any render pass. A short tracked blit gives
// each one a sampleable stage boundary, including the final mark after the last encoder.
void MetalDevice::Timestamp() {
  @autoreleasepool {
    if (!frame_->counters) return;
    Pause();
    auto* d = [MTLBlitPassDescriptor blitPassDescriptor];
    auto* a = d.sampleBufferAttachments[0];
    a.sampleBuffer = frame_->counters;
    a.startOfEncoderSampleIndex = MTLCounterDontSample;
    a.endOfEncoderSampleIndex = frame_->marks.size();
    auto enc = [cmd_ blitCommandEncoderWithDescriptor:d];
    [enc fillBuffer:marker_ range:NSMakeRange(0, 4) value:0];
    [enc endEncoding];
  }
}

void MetalDevice::FlushProfile(const char* label) {
  if (!profiling_ || !cmd_ || !profileHasWork_) return;
  Pause();
  Command done = cmd_;
  [done commit];
  [done waitUntilCompleted];
  const double ms = (done.GPUEndTime >= done.GPUStartTime) ? (done.GPUEndTime - done.GPUStartTime) * 1000.0 : 0.0;
  profileEntries_.push_back({label ? label : "?", ms, profileDraws_, profileEncoders_});
  profileHasWork_ = false;
  profileDraws_ = 0;
  profileEncoders_ = 0;
  cmd_ = [queue_ commandBuffer];
}

void MetalDevice::Mark(const char* name) {
  if (!cmd_ || !name) return;
  if (profiling_) {
    FlushProfile(lastMark_);
    lastMark_ = name;
    return;
  }
  if (frame_->marks.size() >= 62) return;
  lastMark_ = name;
  // Splitting an active render pass on TBDR (Apple Silicon) flushes and reloads the full MSAA tile buffer.
  // Keep marks at encoder boundaries unless MOHO64_METAL_MARKS=1 requests per-mark pass splits.
  const bool isSpeedTest = std::strncmp(name, "speed test: ", 12) == 0;
  if (isSpeedTest) {
    pendingComputeMark_ = (std::strcmp(name, "speed test: over") != 0) ? name : nullptr;
    return;
  }
  static const bool splitPasses = std::getenv("MOHO64_METAL_MARKS") != nullptr;
  if (!splitPasses && (main_.encoder || parallel_)) return;
  if (frame_->marks.empty() && frame_->counters)
    [device_ sampleTimestamps:&frame_->cpu gpuTimestamp:&frame_->gpu];
  Timestamp();
  frame_->marks.push_back(name);
}

void MetalDevice::Finished(Command cmd, const Frame& frame) {
  if (cmd.status == MTLCommandBufferStatusError) {
    Lose(Message(cmd.error));
    return;
  }
  Times result;
  const auto count = frame.marks.size();
  if (count > 0 && frame.counters) {
    MTLTimestamp cpu = 0, gpu = 0;
    [device_ sampleTimestamps:&cpu gpuTimestamp:&gpu];
    NSData* samples = [frame.counters resolveCounterRange:NSMakeRange(0, count + 1)];
    if (gpu > frame.gpu && cpu > frame.cpu && samples.length >= (count + 1) * sizeof(MTLCounterResultTimestamp)) {
      // On Apple Silicon, MTLTimestamp from sampleTimestamps:gpuTimestamp: is already in nanoseconds.
      const double scale = (gpu - frame.gpu > 1000000ULL)
                               ? (double(cpu - frame.cpu) / double(gpu - frame.gpu) * 1e-6)
                               : 1e-6;
      auto* stamps = static_cast<const MTLCounterResultTimestamp*>(samples.bytes);
      for (size_t i = 0; i < count; ++i) {
        const auto start = stamps[i].timestamp, end = stamps[i + 1].timestamp;
        if (start == MTLCounterErrorValue || end == MTLCounterErrorValue || end < start) {
          result.clear();
          break;
        }
        auto it = std::find_if(result.begin(), result.end(), [&](const auto& t) { return !std::strcmp(t.first, frame.marks[i]); });
        if (it == result.end()) result.emplace_back(frame.marks[i], (end - start) * scale);
        else it->second += (end - start) * scale;
      }
    }
  }
  const double cmdMs = (cmd.GPUEndTime >= cmd.GPUStartTime) ? (cmd.GPUEndTime - cmd.GPUStartTime) * 1000.0 : -1.0;
  if (!result.empty() && cmdMs > 0.0) {
    double sum = 0.0;
    for (const auto& t : result) sum += t.second;
    if (sum > cmdMs * 1.5 + 1.0) result.clear();
  }
  if (result.empty() && cmdMs >= 0.0)
    result.emplace_back("GPU", cmdMs);
  if (frame.counters && !frame.computeMarks.empty()) {
    const NSUInteger n = frame.computeMarks.size() * 2;
    NSData* samples = [frame.counters resolveCounterRange:NSMakeRange(64, n)];
    if (samples.length >= n * sizeof(MTLCounterResultTimestamp)) {
      auto* stamps = static_cast<const MTLCounterResultTimestamp*>(samples.bytes);
      for (size_t i = 0; i < frame.computeMarks.size(); ++i) {
        const auto start = stamps[i * 2].timestamp, end = stamps[i * 2 + 1].timestamp;
        if (start != MTLCounterErrorValue && end != MTLCounterErrorValue && end > start)
          result.emplace_back(frame.computeMarks[i].first, (end - start) * 1e-6);
      }
    }
  }
  if (result.empty()) return;
  std::lock_guard lock(mutex_);
  times_ = std::move(result);
}

void MetalDevice::EndFrame(std::vector<uint8_t>* capture, bool present) {
  @autoreleasepool {
    if (capture) capture->clear();
    if (!cmd_) return;
    if (profiling_) FlushProfile(lastMark_);
    EndPass();
    drawsLast_ = main_.draws;
    if (!frame_->marks.empty() && !profiling_) Timestamp();
    std::vector<std::pair<Readback, std::vector<uint8_t>*>> reads;
    if (capture) {
      pending_ = {};
      Readback read = Capture(photo_ ? photoBack_ : back_);
      if (later_) pending_ = read;
      else reads.emplace_back(read, capture);
    }
    later_ = false;
    for (auto& [key, w] : windows_.items) {
      if (!w->held) continue;
      if (!photo_ && !Lost()) {
        if (!capture && w->capture) {
          reads.emplace_back(Capture(w->picture), w->capture);
          w->capture = nullptr;
        }
        Show(w->picture, w->held);
      }
      w->held = nil;
      w->picture = nil;
    }
    if (!photo_ && present && width_ && height_ && layer_ && !Lost()) Show(back_, [layer_ nextDrawable]);
    if (profiling_) {
      profiling_ = false;
      double total = 0;
      std::unordered_map<std::string, double> byName;
      int totEnc = 0;
      for (const auto& e : profileEntries_) {
        total += e.ms;
        byName[e.label] += e.ms;
        totEnc += e.encs;
      }
      std::vector<std::pair<std::string, double>> sorted(byName.begin(), byName.end());
      std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.second > b.second; });
      std::fprintf(stderr, "=== METAL PROFILE worldFrame=%d %dx%d draws=%d encs=%d depthSplits=%d bindImg=%d useRes=%d feats=0x%x sum=%.2f ms ===\n",
                   worldFrames_, width_, height_, drawsLast_, totEnc, profileSplits_, profileBindImg_, profileUseRes_, features_.load(), total);
      for (const auto& [k, v] : sorted)
        if (v >= 0.05) std::fprintf(stderr, "  %6.2f ms (%5.1f%%)  %s\n", v, total > 0 ? v * 100.0 / total : 0.0, k.c_str());
      std::fprintf(stderr, "  --- chronological (>=0.15 ms) ---\n");
      for (const auto& e : profileEntries_)
        if (e.ms >= 0.15) std::fprintf(stderr, "  %6.2f ms  d=%4d e=%2d  %s\n", e.ms, e.draws, e.encs, e.label.c_str());
      std::fprintf(stderr, "=== END METAL PROFILE ===\n");
      std::fflush(stderr);
    }

    auto garbage = std::make_shared<Garbage>();
    {
      std::lock_guard lock(mutex_);
      garbage->swap(retired_);
    }
    Frame* frame = frame_;
    frame->submitted = cmd_;
    dispatch_group_enter(submitted_);
    [cmd_ addCompletedHandler:^(Command done) {
      @autoreleasepool {
        Finished(done, *frame);
        garbage->clear();
        dispatch_semaphore_signal(slots_);
        dispatch_group_leave(submitted_);
      }
    }];
    [cmd_ commit];
    cmd_ = nil;
    frame_ = nullptr;
    main_.state = {};
    compute_.reset();
    for (auto& t : storage_) t = nil;
    for (auto& [read, out] : reads) read.Take(out, true);
  }
}

bool MetalDevice::Init(const DeviceDesc& desc, std::string* error) {
  device_ = MTLCreateSystemDefaultDevice();
  if (!device_) return Fail(error, "no default GPU");
  queue_ = [device_ newCommandQueue];
  if (!queue_) return Fail(error, "could not create the command queue");
  if (desc.shaderCache != "-") {
    std::string folder = desc.shaderCache;
    if (folder.empty()) {
      if (const char* home = std::getenv("HOME"); home && *home)
        folder = std::string(home) + "/Library/Caches/FA Remastered/shaders";
    }
    if (!folder.empty()) {
      std::error_code ec;
      std::filesystem::create_directories(folder, ec);
      if (!ec) shaderCache_ = folder;
    }
    TidyShaderCache(shaderCache_, desc.shaderCache.empty());
  }
  specializeShaders_ = !std::getenv("MOHO64_NO_SPECIALIZE");
  if (const char* pf = std::getenv("MOHO64_METAL_PROFILE"); pf && *pf) profileTarget_ = std::atoi(pf);
  rayTracing_ = !desc.noRayTracing && device_.supportsRaytracing;
  if (!rayTracing_) rayReason_ = desc.noRayTracing ? "switched off by request" : "the GPU does not support Metal ray tracing";
  if (desc.cardMemoryMB > 0) memory_ = uint64_t(desc.cardMemoryMB) << 20;
  if (!MakeDefaults()) return Fail(error, "could not make fixed samplers and placeholder resources");
  if (!MakePresenter(error)) return false;
  layer_ = (__bridge CAMetalLayer*)desc.window;
  vsync_ = desc.vsync;
  Configure(layer_, desc.width, desc.height, vsync_);
  Resize(desc.width, desc.height);
  if (!back_ || !depth_) return Fail(error, "could not make the window's color and depth textures");
  if ([device_ supportsCounterSampling:MTLCounterSamplingPointAtStageBoundary]) {
    for (id<MTLCounterSet> set in device_.counterSets) {
      if (![set.name isEqualToString:MTLCommonCounterSetTimestamp]) continue;
      marker_ = [device_ newBufferWithLength:4 options:MTLResourceStorageModePrivate];
      if (!marker_) break;
      auto* d = [MTLCounterSampleBufferDescriptor new];
      d.counterSet = set;
      d.storageMode = MTLStorageModeShared;
      d.sampleCount = 80;
      for (Frame& f : frames_) f.counters = [device_ newCounterSampleBufferWithDescriptor:d error:nil];
      break;
    }
  }
  return true;
}

MetalDevice::~MetalDevice() {
  @autoreleasepool {
    shuttingDown_.store(true, std::memory_order_release);
    dispatch_group_wait(compiling_, DISPATCH_TIME_FOREVER);
    if (cmd_) {
      windows_.items.clear();
      EndFrame(nullptr, false);
    }
    dispatch_group_wait(submitted_, DISPATCH_TIME_FOREVER);
    if (reserved_) {
      dispatch_semaphore_signal(slots_);
      reserved_ = false;
    }
    if (limited_) {
      dispatch_semaphore_signal(slots_);
      limited_ = false;
    }
  }
}

void MetalDevice::Lose(std::string reason) {
  std::lock_guard lock(mutex_);
  if (lost_) return;
  loss_ = "Metal device lost: " + reason;
  lost_ = true;
  std::fprintf(stderr, "render: %s\n", loss_.c_str());
}

bool MetalDevice::MemoryBudget(uint64_t* budget, uint64_t* used) {
  if (!budget || !used || !CardMemory()) return false;
  *used = MemoryInUse();
  *budget = CardMemory();
  return true;
}

std::vector<std::string> MetalDevice::Report() {
  @autoreleasepool {
    std::vector<std::string> lines;
    lines.emplace_back("backend: Metal, MSL 3.1 via DXC and SPIRV-Cross");
    lines.emplace_back("adapter: " + AdapterName() + ", registry ID " + std::to_string(device_.registryID) +
                       (device_.hasUnifiedMemory ? ", unified memory" : ", discrete memory"));
    lines.emplace_back("memory: " + std::to_string(device_.recommendedMaxWorkingSetSize >> 20) + " MB recommended working set, " +
                       std::to_string(MemoryInUse() >> 20) + " MB allocated" +
                       (memory_ ? ", imitating " + std::to_string(memory_ >> 20) + " MB" : ""));
    lines.emplace_back("driver: system Metal driver, independent version unavailable");
    lines.emplace_back(rayTracing_ ? "ray tracing: yes, inline Metal intersection queries" : "ray tracing: no, " + rayReason_);
    bool loaded = false;
    const std::string compiler = DxcPlace(&loaded);
    const ShaderCounts counts = ShaderCountsNow();
    lines.emplace_back("shader compiler: " + compiler + (loaded ? ", loaded" : ", not loaded") + ", " +
                       std::to_string(counts.compiled) + " compiled, " + std::to_string(counts.failed) + " failed, " +
                       std::to_string(counts.fromCache) + " cache reads");
    if (shaderCache_.empty()) lines.emplace_back("shader cache: disabled");
    else {
      std::error_code ec;
      size_t spirv = 0, msl = 0;
      uint64_t bytes = 0;
      for (std::filesystem::directory_iterator it(shaderCache_, ec), end; !ec && it != end; it.increment(ec)) {
        const auto ext = it->path().extension();
        if (ext == ".msl") ++msl;
        else if (ext == ".spv") ++spirv;
        else continue;
        const auto size = it->file_size(ec);
        if (!ec) bytes += size;
      }
      lines.emplace_back("shader cache: " + shaderCache_ + (ec ? ", could not list contents" :
          ", " + std::to_string(spirv) + " SPIR-V, " + std::to_string(msl) + " MSL, " + std::to_string(bytes >> 20) + " MB"));
    }
    lines.emplace_back("output: " + std::to_string(width_) + "x" + std::to_string(height_) +
                       (layer_ ? ", BGRA8 layer" : ", offscreen RGBA8") + ", vsync " + (vsync_ ? "on" : "off") +
                       (refresh_ ? ", " + std::to_string(refresh_) + " Hz" : ", refresh unknown") +
                       (limited_ ? ", two frames in flight" : ", three frames in flight"));
    NSProcessInfo* info = NSProcessInfo.processInfo;
    lines.emplace_back(std::string("system: macOS ") + info.operatingSystemVersionString.UTF8String + ", " +
                       std::to_string(info.processorCount) + " logical processors, " +
                       std::to_string(info.physicalMemory >> 20) + " MB physical memory");
    return lines;
  }
}

}  // namespace

std::unique_ptr<Device> CreateMetalDevice(const DeviceDesc& desc, std::string* error) {
  @autoreleasepool {
    if (@available(macOS 14.0, *)) {
      auto device = std::make_unique<MetalDevice>();
      if (device->Init(desc, error)) return device;
    } else {
      Fail(error, "MSL 3.1 requires macOS 14 or newer");
    }
    return {};
  }
}

uint64_t MetalAdapterMemory() {
  @autoreleasepool {
    id<MTLDevice> device = MTLCreateSystemDefaultDevice();
    return device.recommendedMaxWorkingSetSize;
  }
}

}  // namespace render::gfx
