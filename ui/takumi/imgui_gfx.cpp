// (imgui_gfx.h)
#include "imgui_gfx.h"

#include <cstddef>
#include <cstdio>
#include <string>

namespace takumi {

using namespace render;

namespace {
// (the device has no scissor: what lies outside a draw's rectangle is thrown away by the pixel's shader)
constexpr char kShader[] = R"hlsl(
cbuffer Panels : register(b1) {
  float4 place;  // xy: 2 / the window's size, z: 1 without the picture's alpha, w: unused
  float4 clip;   // left, top, right, bottom, pixels
};
Texture2D picture : register(t0);
SamplerState samplerLinearClamp : register(s1);
struct Out {
  float4 at : SV_Position;
  float2 uv : TEXCOORD0;
  float4 colour : COLOR0;
};
Out VS(float2 at : POSITION, float2 uv : TEXCOORD0, float4 colour : COLOR0) {
  Out o;
  o.at = float4(at.x * place.x - 1, 1 - at.y * place.y, 0, 1);
  o.uv = uv;
  o.colour = colour;
  return o;
}
float4 PS(Out i) : SV_Target {
  if (any(i.at.xy < clip.xy) || any(i.at.xy > clip.zw)) discard;
  float4 c = picture.Sample(samplerLinearClamp, i.uv);
  return i.colour * float4(c.rgb, max(c.a, place.z));
}
)hlsl";
}  // namespace

ImguiGfx::ImguiGfx() {
  ImGuiIO& io = ImGui::GetIO();
  io.BackendRendererName = "takumi on render/gfx";
  io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset | ImGuiBackendFlags_RendererHasTextures;
}

bool ImguiGfx::Make(gfx::Device& device) {
  device_ = &device;
  gfx::PipelineDesc pd;
  pd.name = "Takumi's panels";
  pd.vertexSource = pd.pixelSource = kShader;
  pd.attrs = {{"POSITION", 0, gfx::AttrType::Float2, offsetof(ImDrawVert, pos)},
              {"TEXCOORD", 0, gfx::AttrType::Float2, offsetof(ImDrawVert, uv)},
              {"COLOR", 0, gfx::AttrType::UByte4N, offsetof(ImDrawVert, col)}};
  pd.stride = sizeof(ImDrawVert);
  pd.cull = gfx::Cull::None;
  pd.depthTest = pd.depthWrite = false;
  pd.blend = gfx::Blend::Alpha;
  pd.colorFormat = gfx::Format::RGBA8;
  std::string error;
  pipeline_ = device.CreatePipeline(pd, &error);
  gfx::BufferDesc bd;
  bd.dynamic = true;
  bd.stride = sizeof(ImDrawVert);
  vertices_ = device.CreateBuffer(bd);
  bd.kind = gfx::BufferKind::Index;
  bd.stride = sizeof(ImDrawIdx);
  indices_ = device.CreateBuffer(bd);
  failed_ = !pipeline_ || !vertices_ || !indices_;
  if (failed_) std::fprintf(stderr, "takumi: the panels cannot be drawn: %s\n", error.c_str());
  return !failed_;
}

void ImguiGfx::Take(gfx::Device& device, ImTextureData* t) {
  if (t->Status == ImTextureStatus_WantCreate) {
    gfx::TextureDesc td;
    td.width = t->Width;
    td.height = t->Height;
    td.data = t->GetPixels();
    td.dataSize = static_cast<size_t>(t->GetSizeInBytes());
    t->SetTexID(device.CreateTexture(td).id);
    t->SetStatus(ImTextureStatus_OK);
  } else if (t->Status == ImTextureStatus_WantUpdates) {
    for (const ImTextureRect& r : t->Updates)
      device.UpdateTexture(gfx::Texture{static_cast<uint32_t>(t->GetTexID())}, r.x, r.y, r.w, r.h, t->GetPixelsAt(r.x, r.y), static_cast<uint32_t>(t->GetPitch()));
    t->SetStatus(ImTextureStatus_OK);
  } else if (t->Status == ImTextureStatus_WantDestroy) {
    device.Destroy(gfx::Texture{static_cast<uint32_t>(t->GetTexID())});
    t->SetTexID(ImTextureID_Invalid);
    t->SetStatus(ImTextureStatus_Destroyed);
  }
}

void ImguiGfx::LetGo() {
  for (ImTextureData* t : ImGui::GetPlatformIO().Textures)
    if (t->Status == ImTextureStatus_OK || t->Status == ImTextureStatus_WantUpdates) t->SetStatus(ImTextureStatus_WantCreate);
  device_ = nullptr;
  skip_ = true;
}

void ImguiGfx::Draw(gfx::Device& device, ImDrawData* data, int width, int height) {
  if (!data || width <= 0 || height <= 0) return;
  if (skip_) {
    skip_ = false;
    return;
  }
  if (device_ != &device && !Make(device)) return;
  if (failed_) return;
  if (data->Textures)
    for (ImTextureData* t : *data->Textures)
      if (t->Status != ImTextureStatus_OK) Take(device, t);
  if (data->TotalIdxCount <= 0) return;
  allVertices_.resize(0);
  allIndices_.resize(0);
  for (const ImDrawList* list : data->CmdLists) {
    for (const ImDrawVert& v : list->VtxBuffer) allVertices_.push_back(v);
    for (const ImDrawIdx i : list->IdxBuffer) allIndices_.push_back(i);
  }
  device.UpdateBuffer(vertices_, allVertices_.Data, static_cast<uint32_t>(allVertices_.size_in_bytes()));
  device.UpdateBuffer(indices_, allIndices_.Data, static_cast<uint32_t>(allIndices_.size_in_bytes()));
  device.SetPipeline(pipeline_);
  device.SetVertexBuffer(vertices_);
  device.SetIndexBuffer(indices_);
  uint32_t firstIndex = 0;
  int firstVertex = 0;
  for (const ImDrawList* list : data->CmdLists) {
    for (const ImDrawCmd& c : list->CmdBuffer) {
      if (c.UserCallback || c.ElemCount == 0 || c.ClipRect.z <= c.ClipRect.x || c.ClipRect.w <= c.ClipRect.y) continue;
      const float constants[8] = {2 / static_cast<float>(width), 2 / static_cast<float>(height), (c.GetTexID() & kNoAlpha) ? 1.0f : 0.0f, 0, c.ClipRect.x, c.ClipRect.y, c.ClipRect.z, c.ClipRect.w};
      device.SetConstants(1, constants, sizeof constants);
      device.SetTexture(0, gfx::Texture{static_cast<uint32_t>(c.GetTexID())});
      device.DrawIndexed(c.ElemCount, firstIndex + c.IdxOffset, firstVertex + static_cast<int>(c.VtxOffset));
    }
    firstIndex += static_cast<uint32_t>(list->IdxBuffer.Size);
    firstVertex += list->VtxBuffer.Size;
  }
}

}  // namespace takumi
