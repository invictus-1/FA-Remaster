// The record written on its own thread (ui/app/record_file.h): the same bytes in the same order; a drive that stands
// does not hold the writer; Flush and the end wait for all of it; a crash's wait ends in time; a failed write holds nobody.
// The "drive" is a gate the test opens itself, so no check depends on how fast this PC is.
#include <condition_variable>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <memory>
#include <mutex>
#include <string>
#include <thread>

#include "app/record_file.h"

using moho::ui::RecordFile;

static int good = 0, bad = 0;
static void Check(const char* what, bool ok) {
  std::printf("%s %s\n", ok ? "ok  " : "FAIL", what);
  ++(ok ? good : bad);
}
static std::string Read(const std::string& file) {
  std::ifstream in(file, std::ios::binary);
  return std::string(std::istreambuf_iterator<char>(in), {});
}

// The drive: while it is shut, each write stands before it begins.
struct Drive {
  std::mutex mutex;
  std::condition_variable cv;
  bool open = true;
  int standing = 0;
  void Pass() {
    std::unique_lock<std::mutex> lock(mutex);
    ++standing;
    cv.notify_all();
    cv.wait(lock, [this] { return open; });
    --standing;
  }
  void Set(bool o) {
    std::lock_guard<std::mutex> lock(mutex);
    open = o;
    cv.notify_all();
  }
  void UntilOneStands() {
    std::unique_lock<std::mutex> lock(mutex);
    cv.wait(lock, [this] { return standing > 0; });
  }
};

int main(int argc, char** argv) {
  const std::string file = std::string(argc > 1 ? argv[1] : ".") + "/record_file_test.bin";
  const auto open = [&] { return std::fopen(file.c_str(), "wb"); };
  {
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
    Check("closed: none has bytes left", RecordFile::WaitForAll(0));
  }
  {
    Drive drive;
    auto r = std::make_unique<RecordFile>(open(), file, [&] { drive.Pass(); });
    r->Write("head;");
    r->Flush();
    drive.Set(false);
    std::string all = "head;";
    for (int i = 0; i < 50; ++i) {  // (it would stand here for ever if Write waited for the drive)
      const std::string b = "beat " + std::to_string(i) + "\n";
      all += b;
      r->Write(b);
    }
    drive.UntilOneStands();
    Check("the drive stands: 50 writes given all the same, the file as before", Read(file) == "head;");
    Check("a crash's wait gives up when its time is over", !RecordFile::WaitForAll(30));
    std::thread later([&] { drive.Set(true); });
    r->Flush();
    Check("Flush waits for the drive: all of it in the file, still open", Read(file) == all);
    later.join();
    r->Write("more"), all += "more";
    Check("a crash's wait: none has bytes left, all of it in the file", RecordFile::WaitForAll(60000) && Read(file) == all);
    drive.Set(false);
    r->Write("last"), all += "last";
    std::thread opens([&] { drive.UntilOneStands(), drive.Set(true); });
    r.reset();
    opens.join();
    Check("closed with a write standing: it is in the file", Read(file) == all);
  }
  {  // a file that takes no bytes (open for reading only): as a full drive
    const std::string before = Read(file);
    {
      RecordFile r(std::fopen(file.c_str(), "rb"), file);
      r.Write("lost"), r.Flush(), r.Write("lost too"), r.Flush();
    }
    Check("writes that fail: Flush and the end return, the file as it was", Read(file) == before && RecordFile::WaitForAll(0));
  }
  {
    { RecordFile r(open(), file); r.Flush(); }
    Check("nothing written: an empty file", Read(file).empty());
  }
  std::printf("record_file_test: %d failed (%d ok)\n", bad, good);
  return bad ? 1 : 0;
}
