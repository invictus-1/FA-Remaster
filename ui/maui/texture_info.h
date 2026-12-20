// The size of a texture file, read from its header (no pixels are decoded here).
#pragma once
#include <string>
#include <vector>

namespace moho {
class Vfs;
}

namespace moho::ui {

// Width and height in pixels of the image file at the virtual path (.dds, .png, .tga, .bmp, .jpg).
// False when the file is missing or not an image we can read; that is logged once per file as the
// original does ("Unable to load texture from file: ...").
bool TextureSize(const Vfs* vfs, const std::string& vpath, int* width, int* height);
// The sizes of the interface's textures taken ahead (every .dds under /textures/ui), for TextureSize to answer without
// reading their files: on a thread of its own from the program's start (app/main.cpp), as the lobby's making asks for
// some 1900 sizes at once (CMauiBitmap:SetNewTexture in CLobby:HostGame) and the game's screen, made in the frame its
// load ends in, for some 250, each a file read of 0.1 ms or more. Ours, only about time; a file that cannot be read is
// left for TextureSize to find (and log) as before.
void PrefetchTextureSizes(const Vfs* vfs);
// These files' sizes and pictures taken ahead on a thread of its own (the sizes for TextureSize, the pictures for
// LoadTexture, draw.h DecodeTexturesAhead): the lobby asks for the mods' pictures, so that the mods manager's first
// opening does not read and decode them all in its click (Chris's play log, 2026-12-18: 106 ms). Ours, only about time.
void PrefetchTextures(const Vfs* vfs, const std::vector<std::string>& files);
// What is still to be taken ahead is left, and the file in hand waited for: before the file system's list changes, and
// before it goes.
void EndTexturePrefetch();

}  // namespace moho::ui
