// [cardpick] Linux: whether there is an NVIDIA card in the computer, whatever drivers there are (issue 15). A card without a Vulkan
// driver is not among the cards Vulkan names, so the game would play on the graphics in the processor, or on the processor itself,
// without a word. The kernel lists every device on the bus: a folder each, with its class (0x03....: a display's) and its maker.
#pragma once
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>
#include <system_error>

namespace render::gfx {
// `root`: the folder of the devices (another one for tests). Empty: none, or it cannot be told.
inline std::string NvidiaCardOnBus(const std::string& root = "/sys/bus/pci/devices") {
  std::error_code e;
  std::filesystem::directory_iterator at(root, e), end;
  for (; !e && at != end; at.increment(e)) {
    const auto number = [&](const char* name) -> unsigned long {
      std::ifstream in(at->path() / name);
      std::string text;
      return in && std::getline(in, text) ? std::strtoul(text.c_str(), nullptr, 16) : 0;
    };
    if (number("vendor") != 0x10de || (number("class") >> 16) != 0x03) continue;
    // (one given to a virtual machine, by the driver that holds it for that: not this system's to draw with)
    std::error_code none;
    const std::string driver = std::filesystem::read_symlink(at->path() / "driver", none).filename().string();
    if (driver == "vfio-pci" || driver == "pci-stub") continue;
    char buf[64];
    snprintf(buf, sizeof buf, "NVIDIA graphics card (device 0x%04lx)", number("device") & 0xffff);
    return buf;
  }
  return "";
}
}  // namespace render::gfx
