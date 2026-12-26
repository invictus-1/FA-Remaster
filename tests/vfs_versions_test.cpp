// The files a search path hides, and the files of which only a part is stored (core/vfs.h: HasVersion, ReadVersion, SetFiller):
//   vfs_versions_test <an archive mounted first> <an archive mounted after it, with files of the same paths> <an empty folder>
// Prints "ok ..." / "FAIL ..." lines and ends with "vfs_versions_test: <n> failed".
#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <optional>
#include <string>
#include <thread>
#include <vector>

#include "core/vfs.h"

using namespace moho;

int main(int argc, char** argv) {
  if (argc < 4) return 2;
  int failed = 0;
  const auto check = [&](bool ok, const std::string& what) {
    std::printf("%s %s\n", ok ? "ok  " : "FAIL", what.c_str());
    failed += !ok;
  };
  const auto first = ZipArchive::Open(argv[1]), second = ZipArchive::Open(argv[2]);
  if (!first || !second) return std::printf("no such archive\n"), 2;
  const std::filesystem::path folder(argv[3]);
  std::filesystem::create_directories(folder / "parts");
  const auto put = [&](const char* name, const std::string& bytes) { std::ofstream(folder / name, std::ios::binary) << bytes; };
  put("parts/a.bin", "FARPART1abc"), put("parts/b.bin", "FARPART2abc"), put("parts/c.bin", "FARPART"), put("parts/bad.bin", "FARPART1bad"), put("parts/empty.bin", "");

  Vfs vfs;
  vfs.Mount(argv[1], "/"), vfs.Mount(argv[2], "/"), vfs.Mount(folder.string(), "/");
  vfs.MountMemoryFile("/parts/memory.bin", "FARPART1mem");

  // Every file of the second archive is found by its size and number, hidden or not, and so is every one of the first.
  std::map<std::string, const ZipArchive::Entry*> above;
  for (const auto& e : first->Entries())
    if (!e.isDirectory) above.emplace(Vfs::Normalize("/" + e.name), &e);
  size_t files = 0, hidden = 0, differ = 0, missing = 0, read = 0, wrong = 0, seen = 0;
  const auto began = std::chrono::steady_clock::now();
  for (const auto& e : second->Entries())
    if (!e.isDirectory) ++files, missing += !vfs.HasVersion("/" + e.name, e.size, e.crc);
  const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - began).count();
  for (const auto& e : second->Entries()) {
    if (e.isDirectory) continue;
    const auto it = above.find(Vfs::Normalize("/" + e.name));
    if (it == above.end()) continue;
    ++hidden;
    if (it->second->crc == e.crc && it->second->size == e.size) continue;
    ++differ;
    if (e.size > (4u << 20) || ++read > 300) continue;
    const auto below = vfs.ReadVersion("/" + e.name, e.size, e.crc), own = second->Read(e);
    wrong += !below || !own || *below != *own;
    const auto shown = vfs.ReadFile("/" + e.name), top = first->Read(*it->second);
    seen += !shown || !top || *shown != *top;
  }
  std::printf("     %zu files, %zu of them hidden, %zu of these differ; all looked up in %.1f ms\n", files, hidden, differ, ms);
  check(files > 0 && missing == 0, "every file of the archive mounted second is found by size and number");
  check(differ > 0 && wrong == 0, "a hidden file is read as it stands in its archive");
  check(seen == 0, "ReadFile still gives the first archive's");
  const auto& some = *std::find_if(second->Entries().begin(), second->Entries().end(), [](const auto& e) { return !e.isDirectory && e.size > 100; });
  check(!vfs.HasVersion("/" + some.name, some.size, some.crc ^ 1) && !vfs.ReadVersion("/" + some.name, some.size, some.crc ^ 1), "another number: not found");
  check(!vfs.HasVersion("/" + some.name, some.size + 1, some.crc), "another size: not found");
  check(!vfs.HasVersion("/no/such.file", 1, 1), "no such path: not found");

  // Loose files and one in memory.
  const auto crc = [](const std::string& s) { return ZipArchive::Crc32(s); };
  check(crc("123456789") == 0xCBF43926u, "the number is the zip files' CRC-32");
  check(vfs.HasVersion("/parts/b.bin", 11, crc("FARPART2abc")) && !vfs.HasVersion("/parts/b.bin", 11, crc("FARPART2abd")), "a loose file");
  check(vfs.ReadVersion("/Parts/Memory.bin", 11, crc("FARPART1mem")) == "FARPART1mem", "a file in memory, as stored");

  // The parts.
  check(vfs.ReadFile("/parts/a.bin") == "FARPART1abc", "no filler: as stored");
  std::atomic<int> calls{0};
  vfs.SetFiller([&](const std::string& path, std::string bytes) -> std::optional<std::string> {
    ++calls;
    if (bytes == "FARPART1bad") return std::nullopt;
    return path + "|" + bytes.substr(8) + "|" + *vfs.ReadFile("/parts/b.bin") + "|" + *vfs.ReadVersion("/parts/a.bin", 11, ZipArchive::Crc32("FARPART1abc"));
  });
  check(vfs.ReadFile("/Parts\\A.bin") == "/parts/a.bin|abc|FARPART2abc|FARPART1abc" && calls == 1, "a part is filled, and the filler reads others through the same Vfs");
  check(vfs.ReadFile("/parts/memory.bin") == "/parts/memory.bin|mem|FARPART2abc|FARPART1abc", "a part in memory too");
  check(!vfs.ReadFile("/parts/bad.bin"), "a part that cannot be filled: no file");
  calls = 0;
  check(vfs.ReadFile("/parts/b.bin") == "FARPART2abc" && vfs.ReadFile("/parts/c.bin") == "FARPART" && vfs.ReadFile("/parts/empty.bin") == "" && calls == 0,
        "another mark, a shorter file, an empty one: untouched");
  check(vfs.GetFileInfo("/parts/a.bin")->size == 11, "GetFileInfo: the stored size");
  std::atomic<int> bad{0};
  std::vector<std::thread> threads;
  for (int t = 0; t < 8; ++t)
    threads.emplace_back([&] {
      for (int i = 0; i < 200; ++i) bad += vfs.ReadFile("/parts/a.bin") != "/parts/a.bin|abc|FARPART2abc|FARPART1abc";
    });
  for (auto& t : threads) t.join();
  check(bad == 0, "eight threads at once");

  // Parts read alone: always what the whole file's substr gives.
  std::string big(300000, '\0');
  for (size_t i = 0; i < big.size(); ++i) big[i] = static_cast<char>(i * 2654435761u >> 13);
  put("parts/big.bin", big);
  Vfs again;
  again.Mount(argv[1], "/"), again.Mount(folder.string(), "/"), again.MountMemoryFile("/parts/memory.bin", "FARPART1mem");
  const std::vector<std::pair<uint64_t, uint64_t>> asked = {{0, 148}, {big.size() - 5000, 5000}, {70000, 1}, {5, 0}, {big.size() - 3, 100},
                                                            {big.size(), 9}, {big.size() + 7, 9}, {~0ull, ~0ull}, {4, ~0ull}, {0, 8}, {3, 5}};
  const auto same = [&](const std::string& path) {
    const auto whole = again.ReadFile(path);
    const auto parts = again.ReadParts(path, asked);
    if (!whole || !parts) return !whole && !parts;
    bool good = parts->size() == asked.size();
    for (size_t i = 0; good && i < asked.size(); ++i)
      good = (*parts)[i] == (asked[i].first < whole->size() ? whole->substr(asked[i].first, asked[i].second) : std::string());
    return good;
  };
  const auto all = [&] {
    bool good = true;
    for (const char* name : {"big", "a", "b", "c", "empty", "bad", "memory", "none"}) good = same(std::string("/parts/") + name + ".bin") && good;
    return good;
  };
  check(again.ReadFile("/parts/big.bin") == big && all(), "ReadParts gives the whole file's parts, no filler");
  size_t packed = 0, unlike = 0;
  for (const auto& e : first->Entries())
    if (!e.isDirectory && e.size < (1u << 20) && packed < 100) ++packed, unlike += !same("/" + e.name);
  check(packed > 0 && unlike == 0, "ReadParts of an archive's files");
  again.SetFiller([](const std::string&, std::string bytes) -> std::optional<std::string> {
    if (bytes == "FARPART1bad") return std::nullopt;
    return "filled " + bytes.substr(8);
  });
  check(all() && again.ReadParts("/parts/a.bin", {{0, 6}, {7, 99}}) == std::vector<std::string>{"filled", "abc"}, "ReadParts of a part: the filled file's");
  std::printf("vfs_versions_test: %d failed\n", failed);
  return failed != 0;
}
