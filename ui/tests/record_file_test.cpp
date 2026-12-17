// The record written on its own thread (ui/app/record_file.h): the same bytes in the same order, a slow drive that
// does not hold the writer, Flush before a reader, and all of it in the file at the end.
#include <chrono>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <string>
#include <thread>

#include "app/record_file.h"

using moho::ui::RecordFile;
using Clock = std::chrono::steady_clock;

static int good = 0, bad = 0;
static void Check(const char* what, bool ok) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
  ++(ok ? good : bad);
}
static std::string Read(const std::string& file) {
  std::ifstream in(file, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), {});
}
static double Ms(Clock::time_point from) { return std::chrono::duration<double, std::milli>(Clock::now() - from).count(); }

int main(int argc, char** argv) {
  const std::string file = std::string(argc > 1 ? argv[1] : ".") + "/record_file_test.bin";
  const auto open = [&] { return std::fopen(file.c_str(), "wb"); };
  {  // many small writes, every byte value, in order
    std::string all;
    {
      RecordFile r(open(), file);
      for (int i = 0; i < 200000; ++i) {
        const std::string b(1 + i % 7, static_cast<char>(i * 31));
        all += b;
        r.Write(b);
      }
      r.Write("");
    }
    Check("200,000 writes: the same bytes in the same order", all.size() > 700000 && Read(file) == all);
  }
  {  // a drive that takes 300 ms a write
    const auto slow = [] { std::this_thread::sleep_for(std::chrono::milliseconds(300)); };
    auto r = std::make_unique<RecordFile>(open(), file, slow);
    double longest = 0;
    std::string all;
    for (int i = 0; i < 50; ++i) {
      const std::string b = "beat " + std::to_string(i) + "\n";
      all += b;
      const auto t = Clock::now();
      r->Write(b);
      longest = std::max(longest, Ms(t));
      std::this_thread::sleep_for(std::chrono::milliseconds(10));
    }
    std::printf("     the longest Write %.3f ms\n", longest);
    Check("a slow drive does not hold the writer", longest < 100);
    Check("(and the file is behind at that moment)", Read(file).size() < all.size());
    r->Flush();
    Check("after Flush the file has all of it, still open", Read(file) == all);
    const auto t = Clock::now();
    r->Flush();
    Check("a second Flush has nothing to wait for", Ms(t) < 100);
    r->Write("last"), all += "last";
    r.reset();
    Check("closed with a write waiting: it is in the file", Read(file) == all);
  }
  {  // nothing written
    { RecordFile r(open(), file); r.Flush(); }
    Check("nothing written: an empty file, no wait", Read(file).empty());
  }
  std::printf("record_file_test: %d failed (%d ok)\n", bad, good);
  return bad ? 1 : 0;
}
