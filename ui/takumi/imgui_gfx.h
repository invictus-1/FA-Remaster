// Dear ImGui's pictures drawn by the renderer's device (render/gfx.h), so the panels lie in the window's own pass: no second
// device, the same for Direct3D 12 and Vulkan.
#pragma once
#include "../../render/gfx.h"
#include "imgui.h"

namespace takumi {

// Added to a texture's id: drawn without its alpha channel (a ground texture keeps another value there).
inline constexpr ImTextureID kNoAlpha = ImTextureID{1} << 32;

class ImguiGfx {
 public:
  ImguiGfx();  // (after ImGui::CreateContext)
  // Within the window's pass.
  void Draw(render::gfx::Device& device, ImDrawData* data, int width, int height);

  void LetGo();  // the device goes, and with it what was made on it: made again on the next one

 private:
  bool Make(render::gfx::Device& device);
  void Take(render::gfx::Device& device, ImTextureData* texture);
  render::gfx::Device* device_ = nullptr;
  render::gfx::Pipeline pipeline_;
  render::gfx::Buffer vertices_, indices_;
  bool failed_ = false, skip_ = false;  // skip_: what is to be drawn still names the old device's pictures
  ImVector<ImDrawVert> allVertices_;
  ImVector<ImDrawIdx> allIndices_;
};

}  // namespace takumi
