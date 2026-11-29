// zipread.cpp - the zip reader of zipread.h (PKWARE APPNOTE 6.3: end of central directory, its ZIP64 record and
// locator, central directory headers with the ZIP64 extra field, local headers).
#include "zipread.h"

#include <zlib.h>

#include <algorithm>
#include <cstring>

namespace fas {

namespace {

constexpr size_t kChunk = 1u << 20;  // one buffer of input and one of output: no entry is ever held whole

uint16_t R16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
uint32_t R32(const uint8_t* p) { return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24); }
uint64_t R64(const uint8_t* p) { return (uint64_t)R32(p) | ((uint64_t)R32(p + 4) << 32); }

}  // namespace

ZipReader::~ZipReader() { Close(); }

void ZipReader::Close() {
    for (auto& s : segs_)
        if (s.h != INVALID_HANDLE_VALUE) CloseHandle(s.h);
    segs_.clear();
    total_ = 0;
    entries_.clear();
}

bool ZipReader::ReadAt(uint64_t off, void* buf, size_t n) {
    // Positioned reads (an OVERLAPPED offset on a plain handle), so the reader keeps no file pointer state. The zip
    // may span several files (a pack's parts, in order): a read crosses from one into the next.
    if (off > total_ || n > total_ - off) return false;  // (by subtraction: no sum can wrap past 2^64)
    uint8_t* d = (uint8_t*)buf;
    size_t i = 0;
    while (i + 1 < segs_.size() && segs_[i + 1].start <= off) ++i;
    while (n > 0) {
        if (i >= segs_.size()) return false;
        const Seg& s = segs_[i];
        if (off >= s.start + s.size) { ++i; continue; }
        uint64_t pos = s.file_off + (off - s.start);
        DWORD want = (DWORD)std::min<uint64_t>({(uint64_t)n, 64ull << 20, s.start + s.size - off}), got = 0;
        OVERLAPPED ov{};
        ov.Offset = (DWORD)pos;
        ov.OffsetHigh = (DWORD)(pos >> 32);
        if (!ReadFile(s.h, d, want, &got, &ov) || got == 0) return false;
        d += got;
        off += got;
        n -= got;
    }
    return true;
}

bool ZipReader::Open(const std::wstring& path, uint64_t base, uint64_t end, std::string& err) {
    Close();
    HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING,
                           FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
    if (h == INVALID_HANDLE_VALUE) { err = "cannot be opened (error " + std::to_string(GetLastError()) + ")"; return false; }
    LARGE_INTEGER sz{};
    GetFileSizeEx(h, &sz);
    if (end == 0) end = (uint64_t)sz.QuadPart;
    segs_.push_back({h, base, 0, end > base ? end - base : 0});
    if (end > (uint64_t)sz.QuadPart || end < base + 22) { err = "is too short to be a zip"; Close(); return false; }
    total_ = end - base;
    return Parse(err);
}

bool ZipReader::OpenParts(const std::vector<std::wstring>& paths, const std::vector<uint64_t>& sizes, std::string& err) {
    Close();
    uint64_t at = 0;
    for (size_t i = 0; i < paths.size(); ++i) {
        const std::wstring& p = paths[i];
        HANDLE h = CreateFileW(p.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
        if (h == INVALID_HANDLE_VALUE) { err = "part " + Narrow(LeafName(p)) + " cannot be opened (error " + std::to_string(GetLastError()) + ")"; Close(); return false; }
        LARGE_INTEGER sz{};
        GetFileSizeEx(h, &sz);
        segs_.push_back({h, 0, at, (uint64_t)sz.QuadPart});
        if (i < sizes.size() && sizes[i] != (uint64_t)sz.QuadPart) {
            err = "part " + Narrow(LeafName(p)) + " holds " + std::to_string(sz.QuadPart) + " bytes, the list " + std::to_string(sizes[i]);
            Close();
            return false;
        }
        if ((uint64_t)sz.QuadPart > UINT64_MAX - at) { err = "is larger than any file"; Close(); return false; }
        at += (uint64_t)sz.QuadPart;
    }
    total_ = at;
    if (total_ < 22) { err = "is too short to be a zip"; Close(); return false; }
    return Parse(err);
}

bool ZipReader::OpenHandles(const std::vector<HANDLE>& handles, const std::vector<uint64_t>& sizes, std::string& err) {
    Close();
    uint64_t at = 0;
    for (size_t i = 0; i < handles.size(); ++i) {
        HANDLE h = INVALID_HANDLE_VALUE;
        if (!DuplicateHandle(GetCurrentProcess(), handles[i], GetCurrentProcess(), &h, 0, FALSE, DUPLICATE_SAME_ACCESS)) {
            err = "part " + std::to_string(i + 1) + " cannot be read (error " + std::to_string(GetLastError()) + ")";
            Close();
            return false;
        }
        LARGE_INTEGER sz{};
        GetFileSizeEx(h, &sz);
        segs_.push_back({h, 0, at, (uint64_t)sz.QuadPart});
        if (i < sizes.size() && sizes[i] != (uint64_t)sz.QuadPart) {
            err = "part " + std::to_string(i + 1) + " holds " + std::to_string(sz.QuadPart) + " bytes, the list " + std::to_string(sizes[i]);
            Close();
            return false;
        }
        if ((uint64_t)sz.QuadPart > UINT64_MAX - at) { err = "is larger than any file"; Close(); return false; }
        at += (uint64_t)sz.QuadPart;
    }
    total_ = at;
    if (total_ < 22) { err = "is too short to be a zip"; Close(); return false; }
    return Parse(err);
}

bool ZipReader::Parse(std::string& err) {
    const uint64_t len = total_;

    // The end-of-central-directory record: 22 bytes plus a comment of up to 65535 bytes, so it lies in the last
    // 65557 bytes. It is the record whose comment ends exactly at the end of the zip.
    size_t tail = (size_t)std::min<uint64_t>(len, 65535 + 22);
    std::vector<uint8_t> t(tail);
    if (!ReadAt(len - tail, t.data(), tail)) { err = "cannot be read"; Close(); return false; }
    int64_t at = -1;
    for (int64_t i = (int64_t)tail - 22; i >= 0; --i) {
        if (R32(&t[i]) == 0x06054b50 && (uint64_t)i + 22 + R16(&t[i + 20]) == tail) { at = i; break; }
    }
    if (at < 0) { err = "has no end-of-central-directory record (cut off, or not a zip)"; Close(); return false; }
    const uint8_t* e = &t[at];
    uint64_t eocd = len - tail + (uint64_t)at;
    uint64_t count = R16(e + 10), cd_size = R32(e + 12), cd_off = R32(e + 16);
    uint16_t disk = R16(e + 4);
    uint64_t cd_limit = eocd;
    // A ZIP64 locator right before the record names the ZIP64 end record, whose 64-bit fields replace these.
    if (eocd >= 20) {
        uint8_t loc[20];
        if (ReadAt(eocd - 20, loc, 20) && R32(loc) == 0x07064b50) {
            uint64_t z = R64(loc + 8);
            uint8_t r[56];
            if (z > eocd - 20 || 56 > eocd - 20 - z || !ReadAt(z, r, 56) || R32(r) != 0x06064b50) { err = "has a damaged ZIP64 end record"; Close(); return false; }
            zip64_ = true;
            disk = (uint16_t)std::min<uint32_t>(R32(r + 16), 0xFFFF);
            count = R64(r + 32);
            cd_size = R64(r + 40);
            cd_off = R64(r + 48);
            cd_limit = z;
        }
    }
    if (disk != 0) { err = "is split over several files, which is not supported"; Close(); return false; }
    if (cd_off > cd_limit || cd_size > cd_limit - cd_off) { err = "has a central directory outside the file (cut off?)"; Close(); return false; }
    // (a central directory of 64 MB holds about 600,000 entries: more than any pack; a larger one is refused before
    // anything is allocated for it)
    if (cd_size > (64ull << 20) || count > cd_size / 46 + 1) { err = "has an impossible central directory"; Close(); return false; }
    cd_offset_ = cd_off;

    std::vector<uint8_t> cd((size_t)cd_size);
    if (cd_size && !ReadAt(cd_off, cd.data(), (size_t)cd_size)) { err = "cannot read its central directory"; Close(); return false; }
    entries_.reserve((size_t)count);
    size_t p = 0;
    for (uint64_t k = 0; k < count; ++k) {
        if (p + 46 > cd.size() || R32(&cd[p]) != 0x02014b50) { err = "has a damaged central directory"; Close(); return false; }
        const uint8_t* h = &cd[p];
        ZipEntry z;
        z.flags = R16(h + 8);
        z.method = R16(h + 10);
        z.crc = R32(h + 16);
        z.csize = R32(h + 20);
        z.usize = R32(h + 24);
        size_t nlen = R16(h + 28), xlen = R16(h + 30), clen = R16(h + 32);
        uint32_t edisk = R16(h + 34);
        z.local = R32(h + 42);
        if (p + 46 + nlen + xlen + clen > cd.size()) { err = "has a damaged central directory"; Close(); return false; }
        z.name.assign((const char*)h + 46, nlen);
        // The ZIP64 extra field (id 1) holds, in this order, each of the fields that are all ones above.
        const uint8_t* x = h + 46 + nlen;
        for (size_t q = 0; q + 4 <= xlen;) {
            uint16_t id = R16(x + q), sz = R16(x + q + 2);
            if (q + 4 + sz > xlen) break;
            if (id == 1) {
                const uint8_t* f = x + q + 4;
                size_t left = sz;
                auto take = [&](uint64_t& v) {
                    if (left < 8) return false;
                    v = R64(f); f += 8; left -= 8;
                    return true;
                };
                bool ok = true;
                if (z.usize == 0xFFFFFFFFu) ok = take(z.usize) && ok;
                if (z.csize == 0xFFFFFFFFu) ok = take(z.csize) && ok;
                if (z.local == 0xFFFFFFFFu) ok = take(z.local) && ok;
                if (!ok) { err = "has a damaged ZIP64 field in " + z.name; Close(); return false; }
                if (edisk == 0xFFFF && left >= 4) edisk = R32(f);
            }
            q += 4 + sz;
        }
        if (edisk != 0) { err = "is split over several files, which is not supported"; Close(); return false; }
        if (z.local > cd_off || 30 > cd_off - z.local || z.csize > cd_off - z.local - 30) { err = "names data outside the file for " + z.name + " (cut off?)"; Close(); return false; }
        entries_.push_back(std::move(z));
        p += 46 + nlen + xlen + clen;
    }
    in_.resize(kChunk);
    out_.resize(kChunk);
    return true;
}

const ZipEntry* ZipReader::Find(std::string_view name) const {
    for (auto& e : entries_)
        if (e.name == name) return &e;
    return nullptr;
}

bool ZipReader::Extract(const ZipEntry& e, const ZipSink& sink, std::string& err) {
    err.clear();
    if (e.flags & 1) { err = e.name + " is encrypted"; return false; }
    if (e.method != 0 && e.method != 8) { err = e.name + " uses compression method " + std::to_string(e.method) + " (only stored and deflated are read)"; return false; }
    uint8_t lh[30];
    if (!ReadAt(e.local, lh, 30) || R32(lh) != 0x04034b50) { err = e.name + ": bad local header"; return false; }
    uint64_t data = e.local + 30 + R16(lh + 26) + R16(lh + 28);
    if (data > cd_offset_ || e.csize > cd_offset_ - data) { err = e.name + ": data runs past the end (cut off?)"; return false; }

    uint32_t crc = (uint32_t)crc32(0L, Z_NULL, 0);
    uint64_t produced = 0, left = e.csize, pos = data;
    if (e.method == 0) {
        if (e.csize != e.usize) { err = e.name + ": stored sizes differ"; return false; }
        while (left > 0) {
            size_t n = (size_t)std::min<uint64_t>(left, kChunk);
            if (!ReadAt(pos, in_.data(), n)) { err = e.name + ": read failed"; return false; }
            crc = (uint32_t)crc32(crc, in_.data(), (uInt)n);
            if (!sink(in_.data(), n)) return false;
            pos += n;
            left -= n;
            produced += n;
        }
    } else {
        z_stream zs{};
        if (inflateInit2(&zs, -MAX_WBITS) != Z_OK) { err = "zlib could not start"; return false; }
        int r = Z_OK;
        bool stopped = false;
        while (r != Z_STREAM_END) {
            if (zs.avail_in == 0 && left > 0) {
                size_t n = (size_t)std::min<uint64_t>(left, kChunk);
                if (!ReadAt(pos, in_.data(), n)) { err = e.name + ": read failed"; break; }
                zs.next_in = in_.data();
                zs.avail_in = (uInt)n;
                pos += n;
                left -= n;
            }
            zs.next_out = out_.data();
            zs.avail_out = (uInt)kChunk;
            r = inflate(&zs, Z_NO_FLUSH);
            size_t got = kChunk - zs.avail_out;
            if (r != Z_OK && r != Z_STREAM_END && !(r == Z_BUF_ERROR && left > 0)) {
                err = e.name + (r == Z_BUF_ERROR ? ": compressed data ends early (cut off?)" : ": compressed data is damaged");
                break;
            }
            if (got) {
                produced += got;
                if (produced > e.usize) { err = e.name + ": more data than its size says"; break; }
                crc = (uint32_t)crc32(crc, out_.data(), (uInt)got);
                if (!sink(out_.data(), got)) { stopped = true; break; }
            }
            if (r != Z_STREAM_END && zs.avail_in == 0 && left == 0 && got == 0) {
                err = e.name + ": compressed data ends early (cut off?)";
                break;
            }
        }
        inflateEnd(&zs);
        if (stopped) return false;
        if (!err.empty()) return false;
    }
    if (produced != e.usize) { err = e.name + ": size differs from the directory's"; return false; }
    if (crc != e.crc) { err = e.name + ": its CRC-32 check failed"; return false; }
    return true;
}

bool ZipReader::ReadSmall(const ZipEntry& e, std::string& out, uint64_t limit, std::string& err) {
    out.clear();
    if (e.usize > limit) { err = e.name + " is too big"; return false; }
    out.reserve((size_t)e.usize);
    return Extract(e, [&](const uint8_t* d, size_t n) { out.append((const char*)d, n); return true; }, err);
}

}  // namespace fas
