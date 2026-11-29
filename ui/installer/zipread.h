// zipread.h - reads a zip archive that may sit inside a bigger file (the setup's payload after the exe) and may be
// larger than 4 GB (ZIP64). The central directory is read from the end-of-central-directory record, never found
// by scanning the data; each entry is streamed through a fixed buffer, inflated with zlib and checked by CRC-32.
#pragma once
#include "common.h"

#include <functional>

namespace fas {

struct ZipEntry {
    std::string name;     // as stored (UTF-8, forward slashes expected)
    uint16_t flags = 0;   // general purpose bits (bit 0: encrypted)
    uint16_t method = 0;  // 0 stored, 8 deflated
    uint32_t crc = 0;
    uint64_t csize = 0, usize = 0;
    uint64_t local = 0;   // the local header's offset from the zip's start
    bool IsDir() const { return !name.empty() && name.back() == '/'; }
};

// Receives the bytes of an entry, a buffer at a time; returns false to stop (cancel, or a write error).
using ZipSink = std::function<bool(const uint8_t* data, size_t n)>;

class ZipReader {
public:
    ZipReader() = default;
    ZipReader(const ZipReader&) = delete;
    ZipReader& operator=(const ZipReader&) = delete;
    ~ZipReader();

    // Opens the zip that lies in `path` between `base` and `end` (end 0 = the end of the file).
    bool Open(const std::wstring& path, uint64_t base, uint64_t end, std::string& err);
    // Opens a zip cut into parts (a pack published in pieces): the files joined in order are the zip, read across
    // them without a second copy on disk. `sizes` (may be empty): each part's size as the list gives it, checked.
    bool OpenParts(const std::vector<std::wstring>& paths, const std::vector<uint64_t>& sizes, std::string& err);
    // The same from files the caller holds open (opened without write or delete sharing, and checked through these
    // very handles, so that what is read is what was checked): each handle is duplicated, its size checked.
    bool OpenHandles(const std::vector<HANDLE>& handles, const std::vector<uint64_t>& sizes, std::string& err);
    void Close();

    const std::vector<ZipEntry>& Entries() const { return entries_; }
    const ZipEntry* Find(std::string_view name) const;

    // Streams one entry to `sink`. False with `err` set on damage (bad header, cut off, CRC or size mismatch),
    // false with `err` empty when the sink asked to stop.
    bool Extract(const ZipEntry& e, const ZipSink& sink, std::string& err);
    // A whole small entry (a json file) into memory, refused above `limit`.
    bool ReadSmall(const ZipEntry& e, std::string& out, uint64_t limit, std::string& err);

    uint64_t ZipSize() const { return total_; }
    bool zip64() const { return zip64_; }

private:
    bool ReadAt(uint64_t off, void* buf, size_t n);
    bool Parse(std::string& err);
    // The files the zip lies in: a handle, where the zip's bytes begin in that file, where they begin in the zip, how
    // many. One for a whole file (or the setup's payload), several for a pack's parts.
    struct Seg { HANDLE h; uint64_t file_off, start, size; };
    std::vector<Seg> segs_;
    uint64_t total_ = 0, cd_offset_ = 0;
    bool zip64_ = false;
    std::vector<ZipEntry> entries_;
    std::vector<uint8_t> in_, out_;
};

}  // namespace fas
