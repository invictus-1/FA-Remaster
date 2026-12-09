// Takumi's icons: the drawing's own line drawings (20 x 20, 1.6 wide, round ends), as SVG path text.
#pragma once
#include "imgui.h"

namespace takumi {

// Strokes `path` (SVG: M L H V C S A Z, both cases) with its 0, 0 at `at`, `scale` pixels to a unit.
void DrawPath(ImDrawList* list, const char* path, ImVec2 at, float scale, ImU32 colour, float width = 1.6f);

namespace icon {
inline constexpr const char* kLook = "M2 10s3-5.5 8-5.5S18 10 18 10s-3 5.5-8 5.5S2 10 2 10z M7.6 10a2.4 2.4 0 1 0 4.8 0a2.4 2.4 0 1 0-4.8 0";
inline constexpr const char* kSculpt = "M1.5 16.5 7.5 6l3.5 6 2-3 5.5 7.5z M14.5 5.5V1.8 M12.6 3.6l1.9-1.9 1.9 1.9";
inline constexpr const char* kPaint = "M17.5 2.5 9 11 M8.5 10.5c-2-.6-4 .6-4.2 3-.1 1.6-1 2.6-2.3 3 3.5 1.2 8 .3 8.3-3 .1-1.5-.6-2.6-1.8-3z";
inline constexpr const char* kMaterials = "M10 2.5 18 6.5 10 10.500 2 6.500z M2 10.300l8 4 8-4 M2 14l8 4 8-4";
inline constexpr const char* kWater = "M2 7c2-1.800 3.300-1.800 5.300 0s3.400 1.800 5.400 0S16 5.200 18 7 M2 12.500c2-1.800 3.300-1.800 5.300 0s3.400 1.800 5.400 0 3.300-1.800 5.300 0";
inline constexpr const char* kPlace = "M10 2 5.500 8h2L4 13h12l-3.500-5h2z M10 13v5";
inline constexpr const char* kUnits = "M2.500 12h15l-1.500 4H4z M6 12V8.500h6V12 M12 10h6";
inline constexpr const char* kParts = "M3 3h6.500v6.500H3z M10.500 10.500H17V17h-6.500z M13.700 3v4.500 M11.500 5.200H16 M6.200 12.500V17";
inline constexpr const char* kLights = "M2.500 7.500h4.500v5H2.500z M7 8.500 17.500 3 M7 11.500 17.500 17 M10.500 10h7";
inline constexpr const char* kDeath = "M10 1.800l1.900 4.700 4.600-2-2 4.600 4.700 1.900-4.700 1.900 2 4.600-4.600-2L10 20l-1.900-4.500-4.600 2 2-4.600L.800 11l4.700-1.900-2-4.600 4.600 2z";
inline constexpr const char* kWeapons = "M4.500 10a5.500 5.500 0 1 0 11 0a5.500 5.500 0 1 0-11 0 M10 1.800v5 M10 13.200v5 M1.800 10h5 M13.200 10h5";
inline constexpr const char* kUndo = "M4 8h8.500a4 4 0 0 1 0 8H8 M7 4.500 3.500 8 7 11.500";
inline constexpr const char* kRedo = "M16 8H7.500a4 4 0 0 0 0 8H12 M13 4.500 16.500 8 13 11.500";
inline constexpr const char* kPlay = "M6 3.500v13l10.500-6.500z";
inline constexpr const char* kPause = "M7 4v12 M13 4v12";
inline constexpr const char* kStepOn = "M4.500 4.500v11l8-5.500z M15.500 4.500v11";
inline constexpr const char* kStepBack = "M15.500 4.500v11l-8-5.500z M4.500 4.500v11";
inline constexpr const char* kLoop = "M15.500 7a6.200 6.200 0 0 0-11.200 .8 M4 3.800V8h4.200 M4.500 13a6.200 6.200 0 0 0 11.200-.8 M16 16.200V12h-4.200";
inline constexpr const char* kTones = "M3 12v5 M6.500 8v9 M10 3v14 M13.500 9.500v7.500 M17 13v4";
inline constexpr const char* kCompare = "M10 2v16 M3 4.500h4 M3 15.500h4 M3 4.500v11 M17 4.500h-4 M17 15.500h-4 M17 4.500v11";
inline constexpr const char* kSun =
    "M6.500 10a3.500 3.500 0 1 0 7 0a3.500 3.500 0 1 0-7 0 M10 2v1.500 M10 16.500V18 M2 10h1.500 M16.500 10H18 M4.300 4.300l1.100 1.100 M14.600 14.600l1.100 1.100 M4.300 15.700l1.100-1.100 M14.600 5.400l1.100-1.100";
inline constexpr const char* kCloud = "M6 15.500a3.500 3.500 0 0 1-.3-7A4.800 4.800 0 0 1 15 8.700a3.400 3.400 0 0 1-.5 6.800z";
inline constexpr const char* kRain = "M6 12.500a3.400 3.400 0 0 1-.3-6.700A4.800 4.800 0 0 1 15 6a3.300 3.300 0 0 1-.5 6.500z M7 15l-.8 2.200 M10.500 15l-.8 2.200 M14 15l-.8 2.200";
inline constexpr const char* kStorm = "M6 12a3.400 3.400 0 0 1-.3-6.700A4.800 4.800 0 0 1 15 5.500a3.300 3.300 0 0 1-.5 6.500z M10.800 10.500 8.500 14h3l-2.300 4";
inline constexpr const char* kFog = "M6 10.500a3.400 3.400 0 0 1-.3-6.700A4.800 4.800 0 0 1 15 4a3.300 3.300 0 0 1-.5 6.500z M3.500 13.500h13 M5.500 16.500h9";
inline constexpr const char* kSnow = "M10 2.500v15 M3.500 6.200l13 7.600 M16.500 6.200l-13 7.600";
inline constexpr const char* kDown = "M6 8l4 4 4-4";
inline constexpr const char* kUp = "M6 12l4-4 4 4";
inline constexpr const char* kHidden = "M2 10s3-5.500 8-5.500S18 10 18 10s-3 5.500-8 5.500S2 10 2 10z M4 16.500 16 3.500";
inline constexpr const char* kPlus = "M10 4v12 M4 10h12";
inline constexpr const char* kClose = "M5 5l10 10 M15 5 5 15";
inline constexpr const char* kCheck = "M4 10.500l4 4 8-9";
inline constexpr const char* kSearch = "M3.500 9a5.500 5.500 0 1 0 11 0a5.500 5.500 0 1 0-11 0 M13 13l4 4";
// (three sliders: the settings)
inline constexpr const char* kSettings = "M3 5.500h7 M14 5.500h3 M10 5.500a2 2 0 1 0 4 0a2 2 0 1 0-4 0 M3 14.500h3 M10 14.500h7 M6 14.500a2 2 0 1 0 4 0a2 2 0 1 0-4 0";
// the height brush's shapes, 40 x 20
inline constexpr const char* kHill = "M2 17c9 0 10-13 18-13s9 13 18 13";
inline constexpr const char* kMountain = "M2 17 11 8 15 12 22 3 28 11 31 8 38 17";
inline constexpr const char* kValley = "M2 4h10c5 0 4 12 8 12s3-12 8-12h10";
inline constexpr const char* kCliff = "M2 17h10L15 5h23";
inline constexpr const char* kFlatten = "M2 12h36";
inline constexpr const char* kSmooth = "M2 13c6-5 12-5 18 0s12 5 18 0";
inline constexpr const char* kRough = "M2 13l4-4 4 5 5-7 4 6 5-5 4 6 4-5 6 4";
inline constexpr const char* kRestore = "M13 7.500h10a4.500 4.500 0 0 1 0 9H15 M16.500 4 13 7.500 16.500 11";
// what is drawn on a unit, 40 x 20
inline constexpr const char* kChoose = "M14 2.500l11 7-5.500 1.500-2.500 5.500z";
inline constexpr const char* kPanelLine = "M9 5h9l5 6v6 M23 11h8";
inline constexpr const char* kBolts = "M13.500 10a6.500 6.500 0 1 0 13 0a6.500 6.500 0 1 0-13 0 M17 10h6";
inline constexpr const char* kVent = "M12 2.500h16v15H12z M15.500 6.500h9 M15.500 10h9 M15.500 13.500h9";
inline constexpr const char* kDrop = "M20 2c3 4 5.500 6.700 5.500 10a5.500 5.500 0 0 1-11 0C14.500 8.700 17 6 20 2z";
inline constexpr const char* kMark = "M13 4.500l6 5.500-6 5.500 M20 4.500l6 5.500-6 5.500";
inline constexpr const char* kContour = "M10 16h7l5-5h8 M10 12h5.500l5-5h9.500";
inline constexpr const char* kPlating = "M11 3h8v6h-8z M21 3h8v6h-8z M11 11h11v6H11z M24 11h5v6h-5z";
inline constexpr const char* kFinish = "M13 10a7 7 0 1 0 14 0a7 7 0 1 0-14 0 M16.500 9a4 4 0 0 1 3-3";
}  // namespace icon
}  // namespace takumi
