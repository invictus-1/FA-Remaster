// [domecover] Which of several shields' domes a pixel shows: as the original has it, the surface nearest the eye alone.
//
// The original gives every shield two meshes (shield.lua: Mesh and MeshZ, the same sphere at the same place and size). The
// second is /effects/entities/Shield01/Shield01z_mesh, drawn by mesh.fx's ShieldFill: into the depth alone, and before all
// domes (its SortOrder is 999, theirs 1000). Each dome then draws only where nothing of that depth lies nearer: what a dome
// has behind its near side, its own far side and the other shields' domes, is not drawn.
//
// Here without writing any depth (the smoke, the upscaler and the fog read the scene's): a dome is a sphere, so a pixel
// finds for itself where the way from the eye through it first meets each of them. (Issue 15, NukemD: domes over each other
// all shown, "even if you turn on the original look", and slow for it.)
#pragma once

namespace render {

inline const char kDomeCoverBlock[] = R"hlsl(
// How far from the eye the way `way` (unit length) goes into the dome (its middle, its radius); 1e30: it does not, or the eye
// is inside it (the original's fill has near sides only, so a dome round the eye hides nothing). `rim`: the share of its
// radius squared that counts (a dome's mesh lies up to half a hundredth inside its sphere: past that nothing is there to hide).
float DomeEntry(float3 eye, float3 way, float4 dome, float rim) {
  float3 to = dome.xyz - eye;
  float along = dot(to, way), most = dome.w * dome.w;
  float3 aside = to - way * along;
  float off = dot(aside, aside);
  if (along <= 0 || dot(to, to) <= most || off >= most * rim) return 1e30;
  return along - sqrt(max(most - off, 0));
}
)hlsl";

}  // namespace render
