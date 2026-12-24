// [projicons] How the shots seen from far up are shown (icons.h, StrategicIcons::AddShot; WorldPicture::SetProjectileIcons):
// the original's console switches, at its values.
#pragma once

namespace render {

struct ShotIconSettings {
  bool on = true;             // (ours: false: none at all)
  float fromZoom = 128;       // UI_StrategicProjectileLOD: from this zoom on (the interface's: the width of the ground in view)
  bool symbols = true;        // UI_RenProjectileIcons: the named symbols (off: those shots show nothing, as the original's)
  float size = 1;             // ui_ProjectileIconScale: symbols and squares this many times as large
  bool yellow = true;         // UI_forceWeaponsToYellow: the squares yellow; off: in the army's icon colour
  bool glow = true;           // UI_RenProjectileGlow: a symbol glows, swelling and sinking between
  float glowMin = 0.01f, glowMax = 0.15f, glowSeconds = 2;  // UI_RenProjectileGlowMin / Max / Period
};

}  // namespace render
