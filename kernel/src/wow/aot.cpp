// Persistent per-module ARM32 -> ARM64 AOT translation cache ("PNTAOT02": mmap + O(log N) lookup)
// and offline pre-compiler (--aot).
#include "aot.hpp"

#include <asm/hwcap.h>
#include <dirent.h>
#include <fcntl.h>
#if defined(__ANDROID__)
#include <malloc.h>
#endif
#include <sys/auxv.h>
#include <sys/file.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <chrono>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <deque>
#include <memory>
#include <mutex>
#include <thread>
#include <unordered_map>
#include <unordered_set>

#include <dynarmic/interface/A32/a32.h>
#include <dynarmic/interface/A32/config.h>
#include <dynarmic/interface/A32/coprocessor.h>

#include "../boot.hpp"
#include "../fs.hpp"
#include "../log.hpp"
#include "../vm.hpp"
#include "wow.hpp"

namespace pn::wow {

namespace {

constexpr char kAotMagic[8] = {'P', 'N', 'T', 'A', 'O', 'T', '0', '2'};
constexpr u32 kAotVersion = 3;  // 3: no block holds values that were read out of .text
constexpr u32 kAotFlagPrecompileComplete = 1u << 0;  // written by offline --aot (distinguishes full precompile from partial runtime cache)
constexpr size_t kMaxAotFileBytes = 1024u << 20;      // 1 GiB sanity cap per module file (fits large ARM32 DLLs such as venetium_engine.dll, < 4 GiB u32 offset)
constexpr size_t kMaxModuleCodeBytes = 512u << 20;    // max raw ARM64 code bytes per module
constexpr size_t kMaxModuleBlocks = 2500000;          // max blocks per module
constexpr size_t kMaxRewrittenBytes = 4u << 20;        // a larger file is not written again for what a program adds at run time
constexpr size_t kMaxTrackedModules = 512;

static_assert(sizeof(Dynarmic::A32::AotReloc) == 8);
static_assert(sizeof(Dynarmic::A32::AotBlockLink) == 16);
static_assert(sizeof(Dynarmic::A32::AotLeaving) == 16);

struct AotFileHeader {
    char magic[8];
    u32 version;
    u32 flags;
    u64 abi_hash;
    u64 device;
    u64 inode;
    u64 file_size;
    i64 ctime_sec;
    i64 ctime_nsec;
    u32 image_base;
    u32 image_size;
    u32 block_count;
    u32 reserved;
    u64 payload_hash;
};
static_assert(sizeof(AotFileHeader) == 88);

struct AotIndexEntry {
    u64 location;
    u32 record_offset;
    u32 record_size;
};
static_assert(sizeof(AotIndexEntry) == 16);

struct AotRecordHeader {
    u64 location;
    u32 guest_size;
    u32 code_size;
    u16 reloc_count;
    u16 link_count;
    u16 leaving_count;
    u16 reserved;
};
static_assert(sizeof(AotRecordHeader) == 24);

struct FileOrigin {
    u64 device = 0;
    u64 inode = 0;
    u64 file_size = 0;
    i64 ctime_sec = 0;
    i64 ctime_nsec = 0;
    u32 image_base = 0;
    u32 image_size = 0;
};

struct ExecRange {
    u32 start = 0;
    u32 end = 0;
};

struct AotModule {
    std::string host_path;
    std::string aot_path;
    std::string lock_path;
    FileOrigin origin{};
    std::vector<ExecRange> exec_ranges;
    // Immutable once published into g_module_slots (unmapped only on process exit so lock-free readers are safe).
    const u8* map_base = nullptr;
    size_t map_size = 0;
    const AotIndexEntry* index = nullptr;
    u32 block_count = 0;
    std::atomic<u64> map_abi_hash{0};
    // Page-granular dirty bitmap (1 bit per 4 KB page of image_size) so patching one page does not discard
    // AOT hits for the rest of the module. Fast-path `any_dirty` avoids bitmap reads on unmodified DLLs.
    std::atomic<bool> any_dirty{false};
    std::unique_ptr<std::atomic<u64>[]> dirty_pages;
    u32 dirty_words = 0;

    void init_dirty_bitmap() {
        const u32 pages = (origin.image_size + 4095u) >> 12;
        dirty_words = (pages + 63u) >> 6;
        if (dirty_words > 0) {
            dirty_pages = std::make_unique<std::atomic<u64>[]>(dirty_words);
            for (u32 i = 0; i < dirty_words; ++i) dirty_pages[i].store(0, std::memory_order_relaxed);
        }
    }

    bool is_range_dirty(u32 pc, u32 guest_size) const {
        if (!any_dirty.load(std::memory_order_relaxed)) return false;
        if (!dirty_pages || pc < origin.image_base) return true;
        const u32 rel_start = pc - origin.image_base;
        const u32 rel_end = rel_start + std::max<u32>(guest_size, 1) - 1;
        const u32 p0 = rel_start >> 12;
        const u32 p1 = rel_end >> 12;
        for (u32 pg = p0; pg <= p1; ++pg) {
            const u32 w = pg >> 6;
            if (w >= dirty_words) return true;
            if (dirty_pages[w].load(std::memory_order_relaxed) & (1ull << (pg & 63u))) return true;
        }
        return false;
    }

    void mark_dirty(u64 start, u64 end) {
        if (!dirty_pages || end <= origin.image_base) return;
        const u64 img_end = u64{origin.image_base} + origin.image_size;
        const u64 clamped_start = std::max<u64>(start, origin.image_base);
        const u64 clamped_end = std::min<u64>(end, img_end);
        if (clamped_start >= clamped_end) return;
        const u32 p0 = static_cast<u32>(clamped_start - origin.image_base) >> 12;
        const u32 p1 = static_cast<u32>(clamped_end - 1 - origin.image_base) >> 12;
        for (u32 pg = p0; pg <= p1; ++pg) {
            const u32 w = pg >> 6;
            if (w < dirty_words) dirty_pages[w].fetch_or(1ull << (pg & 63u), std::memory_order_relaxed);
        }
        any_dirty.store(true, std::memory_order_relaxed);
    }

    bool contains_ro_exec(u32 pc, u32 guest_size) const {
        if (is_range_dirty(pc, guest_size)) return false;
        const u64 end = u64{pc} + std::max<u32>(guest_size, 1);
        for (const auto& r : exec_ranges)
            if (pc >= r.start && end <= r.end) return true;
        return false;
    }
};

u64 fnv1a_64(const void* data, size_t len, u64 h = 14695981039346656037ull) {
    const auto* p = static_cast<const u8*>(data);
    for (size_t i = 0; i < len; ++i) {
        h ^= p[i];
        h *= 1099511628211ull;
    }
    return h;
}

constexpr size_t align8(size_t v) { return (v + 7u) & ~size_t{7u}; }

std::string aot_dir_path;
std::atomic<u64> g_abi_hash{0};
std::mutex g_aot_mu;
AotModule* g_module_slots[kMaxTrackedModules] = {};
std::atomic<size_t> g_module_count{0};
// Direct 64 KB-page-indexed O(1) lookup table for 32-bit addresses (65536 * 8B = 512 KB in .bss).
std::atomic<AotModule*> g_page_mod[65536];

std::mutex g_save_mu;
std::condition_variable g_save_cv;
std::vector<Dynarmic::A32::AotBlock> g_pending;
bool g_saver_started = false;
bool g_flush_now = false;
bool g_flushing = false;

std::string module_stem(const std::string& host_path) {
    const u64 h = fnv1a_64(host_path.data(), host_path.size());
    char buf[32];
    std::snprintf(buf, sizeof buf, "/%016llx", static_cast<unsigned long long>(h));
    return aot_dir_path + buf;
}

bool write_all(int fd, const void* data, size_t len) {
    const auto* p = static_cast<const u8*>(data);
    size_t off = 0;
    while (off < len) {
        ssize_t n = write(fd, p + off, len - off);
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) return false;
        off += static_cast<size_t>(n);
    }
    return true;
}

bool validate_header(const AotFileHeader& hdr, size_t file_bytes, const FileOrigin& expect, u64 expect_abi,
                     bool allow_empty = false) {
    if (std::memcmp(hdr.magic, kAotMagic, sizeof kAotMagic) != 0 || hdr.version != kAotVersion) return false;
    if (expect_abi && hdr.abi_hash != expect_abi) return false;
    if (hdr.device != expect.device || hdr.inode != expect.inode || hdr.file_size != expect.file_size ||
        hdr.ctime_sec != expect.ctime_sec || hdr.ctime_nsec != expect.ctime_nsec ||
        hdr.image_base != expect.image_base || hdr.image_size != expect.image_size)
        return false;
    if (!allow_empty && hdr.block_count == 0) return false;
    if (hdr.block_count > kMaxModuleBlocks) return false;
    const size_t index_end = sizeof(AotFileHeader) + size_t{hdr.block_count} * sizeof(AotIndexEntry);
    return index_end <= file_bytes;
}

bool write_empty_aot_sentinel(const AotModule& mod, u64 abi_hash) {
    if (aot_dir_path.empty() || !abi_hash) return false;
    AotFileHeader hdr{};
    std::memcpy(hdr.magic, kAotMagic, sizeof kAotMagic);
    hdr.version = kAotVersion;
    hdr.flags = kAotFlagPrecompileComplete;
    hdr.abi_hash = abi_hash;
    hdr.device = mod.origin.device;
    hdr.inode = mod.origin.inode;
    hdr.file_size = mod.origin.file_size;
    hdr.ctime_sec = mod.origin.ctime_sec;
    hdr.ctime_nsec = mod.origin.ctime_nsec;
    hdr.image_base = mod.origin.image_base;
    hdr.image_size = mod.origin.image_size;
    hdr.block_count = 0;
    hdr.payload_hash = fnv1a_64("", 0);
    std::string tmp = aot_dir_path + "/new.XXXXXX";
    int fd = mkostemp(tmp.data(), O_CLOEXEC);
    if (fd < 0) return false;
    const bool ok = write_all(fd, &hdr, sizeof hdr) && fdatasync(fd) == 0 && rename(tmp.c_str(), mod.aot_path.c_str()) == 0;
    ::close(fd);
    if (!ok) unlink(tmp.c_str());
    return ok;
}

bool make_origin(int fd, u64 base, u32 image_size, FileOrigin& out);

bool read_aot_header(const std::string& path, AotFileHeader& hdr, size_t& file_bytes) {
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat sb;
    const bool ok = fstat(fd, &sb) == 0 && sb.st_size >= static_cast<off_t>(sizeof hdr) &&
                    static_cast<size_t>(sb.st_size) <= kMaxAotFileBytes &&
                    pread(fd, &hdr, sizeof hdr, 0) == static_cast<ssize_t>(sizeof hdr);
    ::close(fd);
    if (!ok) return false;
    file_bytes = static_cast<size_t>(sb.st_size);
    return true;
}

bool is_aot_fresh_fast(const std::string& host_path, int src_fd, u32 image_size, u64 abi_hash) {
    if (aot_dir_path.empty() || !abi_hash || src_fd < 0) return false;
    u64 base = 0;
    if (!peek_shared_base_32(host_path, src_fd, base)) return false;
    FileOrigin origin{};
    if (!make_origin(src_fd, base, image_size, origin)) return false;
    AotFileHeader hdr{};
    size_t file_bytes = 0;
    return read_aot_header(module_stem(host_path) + ".aot", hdr, file_bytes) &&
           (hdr.flags & kAotFlagPrecompileComplete) != 0 &&
           validate_header(hdr, file_bytes, origin, abi_hash, true);
}

bool has_valid_other_base_aot(const std::string& path, const std::string& host_path, const FileOrigin& origin, u64 abi_hash) {
    AotFileHeader hdr{};
    size_t file_bytes = 0;
    if (!read_aot_header(path, hdr, file_bytes)) return false;
    if (std::memcmp(hdr.magic, kAotMagic, sizeof kAotMagic) != 0 || hdr.version != kAotVersion) return false;
    if (hdr.abi_hash != abi_hash || hdr.block_count == 0 || hdr.image_base == origin.image_base) return false;
    if (hdr.device != origin.device || hdr.inode != origin.inode || hdr.file_size != origin.file_size ||
        hdr.ctime_sec != origin.ctime_sec || hdr.ctime_nsec != origin.ctime_nsec ||
        hdr.image_size != origin.image_size)
        return false;
    // If the canonical shared-image base changed (e.g. a refreshed c.images/ entry), the on-disk .aot at an older
    // base is stale and should be overwritten rather than preserved.
    int src_fd = ::open(host_path.c_str(), O_RDONLY | O_CLOEXEC);
    if (src_fd >= 0) {
        u64 shared_base = 0;
        const bool has_shared = peek_shared_base_32(host_path, src_fd, shared_base);
        ::close(src_fd);
        if (has_shared && hdr.image_base != shared_base) return false;
    }
    return true;
}

bool decode_record_view(const u8* map_base, size_t map_size, u32 offset, u32 size, Dynarmic::A32::AotBlockView& out) {
    if ((offset & 7u) != 0 || size < sizeof(AotRecordHeader) || u64{offset} + size > map_size) return false;
    const u8* rec = map_base + offset;
    AotRecordHeader rh{};
    std::memcpy(&rh, rec, sizeof rh);
    if (rh.code_size < 4 || (rh.code_size & 3u) != 0 || rh.code_size > (256u << 10)) return false;
    const size_t code_padded = align8(rh.code_size);
    const size_t reloc_bytes = size_t{rh.reloc_count} * sizeof(Dynarmic::A32::AotReloc);
    const size_t link_bytes = size_t{rh.link_count} * sizeof(Dynarmic::A32::AotBlockLink);
    const size_t leave_bytes = size_t{rh.leaving_count} * sizeof(Dynarmic::A32::AotLeaving);
    const size_t need = sizeof(AotRecordHeader) + code_padded + reloc_bytes + link_bytes + leave_bytes;
    if (need > size) return false;

    const u8* p = rec + sizeof(AotRecordHeader);
    out.location = rh.location;
    out.guest_size = rh.guest_size;
    out.code = p;
    out.code_size = rh.code_size;
    p += code_padded;
    out.relocs = reinterpret_cast<const Dynarmic::A32::AotReloc*>(p);
    out.reloc_count = rh.reloc_count;
    p += reloc_bytes;
    out.links = reinterpret_cast<const Dynarmic::A32::AotBlockLink*>(p);
    out.link_count = rh.link_count;
    p += link_bytes;
    out.leaving = reinterpret_cast<const Dynarmic::A32::AotLeaving*>(p);
    out.leaving_count = rh.leaving_count;
    return true;
}

bool mmap_aot_file(const std::string& path, const FileOrigin& expect, u64 expect_abi, AotModule& mod) {
    if (!expect_abi) return false;
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat sb;
    if (fstat(fd, &sb) != 0 || sb.st_size < static_cast<off_t>(sizeof(AotFileHeader)) ||
        static_cast<size_t>(sb.st_size) > kMaxAotFileBytes) {
        ::close(fd);
        return false;
    }
    const size_t sz = static_cast<size_t>(sb.st_size);
    AotFileHeader hdr{};
    if (pread(fd, &hdr, sizeof hdr, 0) != sizeof hdr || !validate_header(hdr, sz, expect, expect_abi)) {
        ::close(fd);
        return false;
    }
    void* p = mmap(nullptr, sz, PROT_READ, MAP_PRIVATE, fd, 0);
    ::close(fd);
    if (p == MAP_FAILED) return false;

    mod.map_base = static_cast<const u8*>(p);
    mod.map_size = sz;
    mod.index = reinterpret_cast<const AotIndexEntry*>(mod.map_base + sizeof(AotFileHeader));
    mod.block_count = hdr.block_count;
    mod.map_abi_hash.store(hdr.abi_hash, std::memory_order_release);
    return true;
}

bool load_aot_blocks_for_merge(const std::string& path, const FileOrigin& expect, u64 expect_abi,
                               std::vector<Dynarmic::A32::AotBlock>& out, u32* out_flags = nullptr,
                               size_t* out_file_bytes = nullptr) {
    int fd = ::open(path.c_str(), O_RDONLY | O_CLOEXEC);
    if (fd < 0) return false;
    struct stat sb;
    if (fstat(fd, &sb) != 0 || sb.st_size < static_cast<off_t>(sizeof(AotFileHeader)) ||
        static_cast<size_t>(sb.st_size) > kMaxAotFileBytes) {
        ::close(fd);
        return false;
    }
    const size_t sz = static_cast<size_t>(sb.st_size);
    std::vector<u8> buf(sz);
    size_t off = 0;
    while (off < sz) {
        ssize_t n = pread(fd, buf.data() + off, sz - off, static_cast<off_t>(off));
        if (n < 0 && errno == EINTR) continue;
        if (n <= 0) {
            ::close(fd);
            return false;
        }
        off += static_cast<size_t>(n);
    }
    ::close(fd);

    AotFileHeader hdr{};
    std::memcpy(&hdr, buf.data(), sizeof hdr);
    if (!validate_header(hdr, sz, expect, expect_abi)) return false;
    if (fnv1a_64(buf.data() + sizeof(AotFileHeader), sz - sizeof(AotFileHeader)) != hdr.payload_hash) return false;

    const auto* idx = reinterpret_cast<const AotIndexEntry*>(buf.data() + sizeof(AotFileHeader));
    out.clear();
    out.reserve(hdr.block_count);
    for (u32 i = 0; i < hdr.block_count; ++i) {
        Dynarmic::A32::AotBlockView v{};
        if (!decode_record_view(buf.data(), sz, idx[i].record_offset, idx[i].record_size, v)) return false;
        Dynarmic::A32::AotBlock b;
        b.location = v.location;
        b.guest_size = v.guest_size;
        b.code.assign(v.code, v.code + v.code_size);
        b.relocs.assign(v.relocs, v.relocs + v.reloc_count);
        b.links.assign(v.links, v.links + v.link_count);
        b.leaving.assign(v.leaving, v.leaving + v.leaving_count);
        out.push_back(std::move(b));
    }
    if (out_flags) *out_flags = hdr.flags;
    if (out_file_bytes) *out_file_bytes = sz;
    return true;
}

// In pieces: the blocks of a large module are in memory already, a buffer for its whole file would hold them twice.
bool write_aot_file(int fd, const FileOrigin& origin, u64 abi_hash, u32 flags,
                    std::vector<Dynarmic::A32::AotBlock>& blocks, size_t& file_bytes) {
    // Sort blocks ascending by location so mmap readers can O(log N) binary-search directly.
    std::sort(blocks.begin(), blocks.end(),
              [](const Dynarmic::A32::AotBlock& a, const Dynarmic::A32::AotBlock& b) { return a.location < b.location; });

    auto record_bytes = [](const Dynarmic::A32::AotBlock& b) {
        return align8(sizeof(AotRecordHeader) + align8(b.code.size()) +
                      b.relocs.size() * sizeof(Dynarmic::A32::AotReloc) +
                      b.links.size() * sizeof(Dynarmic::A32::AotBlockLink) +
                      b.leaving.size() * sizeof(Dynarmic::A32::AotLeaving));
    };
    std::vector<size_t> keep;
    keep.reserve(blocks.size());
    size_t code_bytes = 0, records_bytes = 0;
    for (size_t i = 0; i < blocks.size(); ++i) {
        const auto& b = blocks[i];
        if (keep.size() >= kMaxModuleBlocks || code_bytes + b.code.size() > kMaxModuleCodeBytes) break;
        if (b.code.size() < 4 || (b.code.size() & 3u) != 0 || b.code.size() > (256u << 10)) continue;
        if (b.relocs.size() > 65535 || b.links.size() > 65535 || b.leaving.size() > 65535) continue;
        if (!keep.empty() && blocks[keep.back()].location == b.location) continue;
        const size_t rec_sz = record_bytes(b);
        const size_t next_file_bytes = sizeof(AotFileHeader) + (keep.size() + 1) * sizeof(AotIndexEntry) + records_bytes + rec_sz;
        if (next_file_bytes > kMaxAotFileBytes) break;
        code_bytes += b.code.size();
        records_bytes += rec_sz;
        keep.push_back(i);
    }
    if (keep.empty()) return false;

    const u32 count = static_cast<u32>(keep.size());
    const size_t index_bytes = size_t{count} * sizeof(AotIndexEntry);
    const size_t records_start = sizeof(AotFileHeader) + index_bytes;
    file_bytes = records_start + records_bytes;

    constexpr size_t kPiece = 1u << 20;
    std::vector<u8> out;
    u64 hash = fnv1a_64(nullptr, 0);
    auto put = [&](const void* data, size_t len) {
        const auto* p = static_cast<const u8*>(data);
        out.insert(out.end(), p, p + len);
    };
    auto write_out = [&](size_t from) {
        if (out.size() < from) return true;
        hash = fnv1a_64(out.data(), out.size(), hash);
        const bool ok = write_all(fd, out.data(), out.size());
        out.clear();
        return ok;
    };
    if (lseek(fd, sizeof(AotFileHeader), SEEK_SET) < 0) return false;
    size_t cursor = records_start;
    for (size_t k : keep) {
        const AotIndexEntry entry{blocks[k].location, static_cast<u32>(cursor), static_cast<u32>(record_bytes(blocks[k]))};
        put(&entry, sizeof entry);
        cursor += entry.record_size;
        if (!write_out(kPiece)) return false;
    }
    for (size_t k : keep) {
        const auto& b = blocks[k];
        const size_t end = out.size() + record_bytes(b);
        AotRecordHeader rh{};
        rh.location = b.location;
        rh.guest_size = b.guest_size;
        rh.code_size = static_cast<u32>(b.code.size());
        rh.reloc_count = static_cast<u16>(b.relocs.size());
        rh.link_count = static_cast<u16>(b.links.size());
        rh.leaving_count = static_cast<u16>(b.leaving.size());
        put(&rh, sizeof rh);
        put(b.code.data(), b.code.size());
        out.resize(out.size() + align8(b.code.size()) - b.code.size());
        put(b.relocs.data(), b.relocs.size() * sizeof(Dynarmic::A32::AotReloc));
        put(b.links.data(), b.links.size() * sizeof(Dynarmic::A32::AotBlockLink));
        put(b.leaving.data(), b.leaving.size() * sizeof(Dynarmic::A32::AotLeaving));
        out.resize(end);
        if (!write_out(kPiece)) return false;
    }
    if (!write_out(0)) return false;

    AotFileHeader hdr{};
    std::memcpy(hdr.magic, kAotMagic, sizeof kAotMagic);
    hdr.version = kAotVersion;
    hdr.flags = flags;
    hdr.abi_hash = abi_hash;
    hdr.device = origin.device;
    hdr.inode = origin.inode;
    hdr.file_size = origin.file_size;
    hdr.ctime_sec = origin.ctime_sec;
    hdr.ctime_nsec = origin.ctime_nsec;
    hdr.image_base = origin.image_base;
    hdr.image_size = origin.image_size;
    hdr.block_count = count;
    hdr.payload_hash = hash;
    return pwrite(fd, &hdr, sizeof hdr, 0) == static_cast<ssize_t>(sizeof hdr);
}

bool merge_and_save_aot_file(const AotModule& mod, u64 abi_hash, std::vector<Dynarmic::A32::AotBlock>&& fresh,
                             size_t* saved_blocks = nullptr, size_t* saved_bytes = nullptr,
                             bool precompile_complete = false, bool replace = false) {
    if (aot_dir_path.empty() || !abi_hash || fresh.empty()) return false;

    int lfd = ::open(mod.lock_path.c_str(), O_RDWR | O_CREAT | O_CLOEXEC, 0600);
    if (lfd < 0) return false;
    flock(lfd, LOCK_EX);

    // A large complete file can have come since this program mapped the module: persist_batch() looks at the size it had
    // then. For a few blocks more, all of it would be read and written again, up to kMaxAotFileBytes each time.
    AotFileHeader there{};
    size_t there_bytes = 0;
    if (!precompile_complete && read_aot_header(mod.aot_path, there, there_bytes) && there_bytes > kMaxRewrittenBytes &&
        (there.flags & kAotFlagPrecompileComplete) != 0 && validate_header(there, there_bytes, mod.origin, abi_hash)) {
        ::close(lfd);
        return false;
    }

    std::vector<Dynarmic::A32::AotBlock> existing;
    u32 existing_flags = 0;
    size_t existing_file_bytes = 0;
    if (!replace) {
        load_aot_blocks_for_merge(mod.aot_path, mod.origin, abi_hash, existing, &existing_flags, &existing_file_bytes);
    }

    std::unordered_set<u64> seen;
    seen.reserve(existing.size() + fresh.size());
    size_t code_bytes = 0;
    for (const auto& b : existing) {
        seen.insert(b.location);
        code_bytes += b.code.size();
    }
    size_t added = 0;
    for (auto& b : fresh) {
        if (existing.size() >= kMaxModuleBlocks || code_bytes + b.code.size() > kMaxModuleCodeBytes) break;
        if (!seen.insert(b.location).second) continue;
        code_bytes += b.code.size();
        existing.push_back(std::move(b));
        ++added;
    }

    const u32 merged_flags = (replace ? 0u : existing_flags) | (precompile_complete ? kAotFlagPrecompileComplete : 0u);
    const bool need_write = replace || added > 0 || (precompile_complete && !(existing_flags & kAotFlagPrecompileComplete));
    bool ok = false;
    if (need_write) {
        size_t file_bytes = 0;
        std::string tmp = aot_dir_path + "/new.XXXXXX";
        int tfd = mkostemp(tmp.data(), O_CLOEXEC);
        if (tfd >= 0) {
            ok = write_aot_file(tfd, mod.origin, abi_hash, merged_flags, existing, file_bytes) && fdatasync(tfd) == 0 &&
                 rename(tmp.c_str(), mod.aot_path.c_str()) == 0;
            ::close(tfd);
            if (!ok) unlink(tmp.c_str());
        }
        if (ok && saved_blocks) *saved_blocks = existing.size();
        if (ok && saved_bytes) *saved_bytes = file_bytes;
    } else {
        ok = true;
        if (saved_blocks) *saved_blocks = existing.size();
        if (saved_bytes) *saved_bytes = existing_file_bytes ? existing_file_bytes : code_bytes;
    }

    ::close(lfd);
    return ok;
}

void persist_batch(std::vector<Dynarmic::A32::AotBlock>&& batch) {
    const u64 abi = g_abi_hash.load(std::memory_order_acquire);
    if (!abi || batch.empty()) return;

    const size_t n = std::min(g_module_count.load(std::memory_order_acquire), kMaxTrackedModules);
    if (!n) return;

    std::unordered_map<size_t, std::vector<Dynarmic::A32::AotBlock>> by_mod;
    for (auto& b : batch) {
        const u32 pc = static_cast<u32>(b.location);
        for (size_t i = 0; i < n; ++i) {
            AotModule* m = g_module_slots[i];
            if (m && m->contains_ro_exec(pc, b.guest_size)) {
                by_mod[i].push_back(std::move(b));
                break;
            }
        }
    }
    for (auto& [idx, list] : by_mod) {
        AotModule* m = g_module_slots[idx];
        // Skip runtime rewrites for large pre-compiled .aot files (> 4 MiB) or relocated modules whose canonical
        // fixed-base .aot file already exists on disk (prevents clobbering fixed-base caches).
        if (m->map_size > kMaxRewrittenBytes) continue;
        if (!m->map_base && has_valid_other_base_aot(m->aot_path, m->host_path, m->origin, abi)) continue;
        size_t total_blks = 0, total_bytes = 0;
        if (merge_and_save_aot_file(*m, abi, std::move(list), &total_blks, &total_bytes)) {
            const auto slash = m->host_path.find_last_of('/');
            const char* name = slash == std::string::npos ? m->host_path.c_str() : m->host_path.c_str() + slash + 1;
            PN_INFO("[aot] saved %s: %zu blocks (%zu KB)", name, total_blks, total_bytes >> 10);
        }
    }
}

void saver_thread_main() {
    for (;;) {
        std::vector<Dynarmic::A32::AotBlock> batch;
        {
            std::unique_lock lk(g_save_mu);
            g_save_cv.wait(lk, [] { return !g_pending.empty() || g_flush_now; });
            if (!g_flush_now) {
                g_save_cv.wait_for(lk, std::chrono::milliseconds(1500), [] { return g_flush_now; });
            }
            batch.swap(g_pending);
            g_flushing = true;
        }
        if (!batch.empty()) {
            persist_batch(std::move(batch));
            batch.clear();
            batch.shrink_to_fit();
#if defined(__ANDROID__) && defined(M_PURGE_ALL)
            if (!mallopt(M_PURGE_ALL, 0)) {
#ifdef M_PURGE
                mallopt(M_PURGE, 0);
#endif
            }
#elif defined(__ANDROID__) && defined(M_PURGE)
            mallopt(M_PURGE, 0);
#endif
        }
        {
            std::lock_guard lk(g_save_mu);
            g_flushing = false;
            g_flush_now = false;
        }
        g_save_cv.notify_all();
    }
}

bool make_origin(int fd, u64 base, u32 image_size, FileOrigin& out) {
    struct stat sb;
    if (fd < 0 || fstat(fd, &sb) != 0) return false;
    out.device = static_cast<u64>(sb.st_dev);
    out.inode = static_cast<u64>(sb.st_ino);
    out.file_size = static_cast<u64>(sb.st_size);
    out.ctime_sec = sb.st_ctim.tv_sec;
    out.ctime_nsec = sb.st_ctim.tv_nsec;
    out.image_base = static_cast<u32>(base);
    out.image_size = image_size;
    return true;
}

std::vector<ExecRange> ro_exec_ranges_of(const ImageInfo& img, u64 base) {
    std::vector<ExecRange> ranges;
    for (const auto& s : img.sections) {
        if (!(s.chars & 0x20000000) || (s.chars & 0x80000000)) continue;
        const u32 sz = std::max(s.vsize, s.raw_size);
        if (!sz) continue;
        const u64 st = base + s.va;
        const u64 en = std::min<u64>(st + sz, base + img.size_of_image);
        if (st < en && en <= (1ull << 32)) ranges.push_back({static_cast<u32>(st), static_cast<u32>(en)});
    }
    return ranges;
}

}  // namespace

bool aot_enabled() {
    static const bool on = [] {
        const char* e = std::getenv("POCKETNT_AOT");
        return !e || *e != '0';
    }();
    return on && !aot_dir_path.empty();
}

void aot_init(const std::string& root) {
    const char* e = std::getenv("POCKETNT_AOT");
    if (e && *e == '0') return;
    aot_dir_path = root + ".aot";
    if (mkdir(aot_dir_path.c_str(), 0700) != 0 && errno != EEXIST) aot_dir_path.clear();
}

void aot_set_abi_hash(u64 hash) {
    if (!hash) return;
    const u64 prev = g_abi_hash.exchange(hash, std::memory_order_acq_rel);
    if (prev == hash || !aot_enabled()) return;
    // Map .aot files for early modules (the main .exe and ntdll.dll) that were loaded before Jit init.
    std::lock_guard lk(g_aot_mu);
    const size_t n = std::min(g_module_count.load(std::memory_order_acquire), kMaxTrackedModules);
    for (size_t i = 0; i < n; ++i) {
        AotModule* m = g_module_slots[i];
        if (!m || m->map_abi_hash.load(std::memory_order_acquire) == hash || m->map_base) continue;
        if (mmap_aot_file(m->aot_path, m->origin, hash, *m)) {
            const auto slash = m->host_path.find_last_of('/');
            const char* name = slash == std::string::npos ? m->host_path.c_str() : m->host_path.c_str() + slash + 1;
            PN_INFO("[aot] mapped (late) %s: %u blocks (%zu KB)", name, m->block_count, m->map_size >> 10);
        }
    }
}

void aot_module_mapped(const Section& sec, u64 base) {
    if (!aot_enabled() || !sec.img.arm32 || !base || base >= (1ull << 32) || sec.fd < 0 || sec.host_path.empty()) return;
    auto ranges = ro_exec_ranges_of(sec.img, base);
    if (ranges.empty()) return;

    FileOrigin origin{};
    if (!make_origin(sec.fd, base, sec.img.size_of_image, origin)) return;

    auto mod = std::make_unique<AotModule>();
    mod->host_path = sec.host_path;
    const std::string stem = module_stem(sec.host_path);
    mod->aot_path = stem + ".aot";
    mod->lock_path = stem + ".lock";
    mod->origin = origin;
    mod->exec_ranges = std::move(ranges);
    mod->init_dirty_bitmap();

    // Zero-copy mmap of the sorted index + ARM64 blocks (takes ~0.05 ms; Linux shares pages across processes).
    // Early modules mapped before the first Jit initializes g_abi_hash are mapped lazily in aot_set_abi_hash().
    const u64 abi = g_abi_hash.load(std::memory_order_acquire);
    if (abi && mmap_aot_file(mod->aot_path, mod->origin, abi, *mod)) {
        const auto slash = mod->host_path.find_last_of('/');
        const char* name = slash == std::string::npos ? mod->host_path.c_str() : mod->host_path.c_str() + slash + 1;
        PN_INFO("[aot] mapped %s: %u blocks (%zu KB)", name, mod->block_count, mod->map_size >> 10);
    }

    std::lock_guard lk(g_aot_mu);
    const size_t n = g_module_count.load(std::memory_order_relaxed);
    if (n >= kMaxTrackedModules) {
        if (mod->map_base) munmap(const_cast<u8*>(mod->map_base), mod->map_size);
        return;
    }
    for (size_t i = 0; i < n; ++i) {
        AotModule* cur = g_module_slots[i];
        if (cur && cur->origin.image_base == origin.image_base && cur->host_path == mod->host_path && !cur->any_dirty.load(std::memory_order_relaxed)) {
            if (mod->map_base) munmap(const_cast<u8*>(mod->map_base), mod->map_size);
            return;
        }
    }
    AotModule* published = mod.release();  // intentionally lives for process lifetime for lock-free reads
    g_module_slots[n] = published;
    const u64 end_addr = std::min<u64>(u64{published->origin.image_base} + std::max<u32>(published->origin.image_size, 1), 1ull << 32);
    const u32 p0 = published->origin.image_base >> 16;
    const u32 p1 = static_cast<u32>((end_addr - 1) >> 16);
    for (u32 pg = p0; pg <= p1 && pg < 65536u; ++pg) {
        g_page_mod[pg].store(published, std::memory_order_release);
    }
    g_module_count.store(n + 1, std::memory_order_release);
}

void aot_invalidate_range(u64 start, u64 size) {
    if (!size || start >= (1ull << 32)) return;
    const u64 end = std::min<u64>(start + size, 1ull << 32);
    const size_t n = std::min(g_module_count.load(std::memory_order_acquire), kMaxTrackedModules);
    for (size_t i = 0; i < n; ++i) {
        AotModule* m = g_module_slots[i];
        if (!m) continue;
        // Mark only the touched 4 KB pages inside read-only executable (.text) sections dirty.
        for (const auto& r : m->exec_ranges) {
            const u64 s = std::max<u64>(start, r.start);
            const u64 e = std::min<u64>(end, r.end);
            if (s < e) m->mark_dirty(s, e);
        }
    }
    std::atomic_thread_fence(std::memory_order_seq_cst);  // see aot_code_changed()
}

bool aot_code_changed(u32 pc, u32 size) {
    std::atomic_thread_fence(std::memory_order_seq_cst);
    const AotModule* m = g_page_mod[pc >> 16].load(std::memory_order_acquire);
    return !m || m->is_range_dirty(pc, size);
}

bool aot_lookup_block(u64 location, Dynarmic::A32::AotBlockView& out) {
    const u64 abi = g_abi_hash.load(std::memory_order_acquire);
    if (!abi) return false;
    const u32 pc = static_cast<u32>(location);
    const AotModule* m = g_page_mod[pc >> 16].load(std::memory_order_acquire);
    if (!m || m->map_abi_hash.load(std::memory_order_acquire) != abi || !m->map_base ||
        pc < m->origin.image_base || u64{pc} >= u64{m->origin.image_base} + m->origin.image_size ||
        m->is_range_dirty(pc, 4)) {
        return false;
    }
    const AotIndexEntry* begin = m->index;
    const AotIndexEntry* end = begin + m->block_count;
    const AotIndexEntry* it =
        std::lower_bound(begin, end, location, [](const AotIndexEntry& e, u64 loc) { return e.location < loc; });
    if (it == end || it->location != location) return false;
    if (!decode_record_view(m->map_base, m->map_size, it->record_offset, it->record_size, out)) return false;
    if (m->is_range_dirty(pc, out.guest_size)) return false;
    return true;
}

void aot_submit_blocks(std::vector<Dynarmic::A32::AotBlock>&& blocks) {
    if (!aot_enabled() || blocks.empty()) return;
    std::lock_guard lk(g_save_mu);
    if (!g_saver_started) {
        g_saver_started = true;
        std::thread(saver_thread_main).detach();
    }
    if (g_pending.size() < 65536) {
        g_pending.insert(g_pending.end(), std::make_move_iterator(blocks.begin()), std::make_move_iterator(blocks.end()));
    }
    g_save_cv.notify_one();
}

void aot_flush() {
    if (!aot_enabled()) return;
    std::unique_lock lk(g_save_mu);
    if (!g_saver_started) {
        std::vector<Dynarmic::A32::AotBlock> batch;
        batch.swap(g_pending);
        lk.unlock();
        if (!batch.empty()) persist_batch(std::move(batch));
        return;
    }
    if (g_pending.empty() && !g_flushing) return;
    g_flush_now = true;
    g_save_cv.notify_one();
    g_save_cv.wait_for(lk, std::chrono::seconds(5), [] { return g_pending.empty() && !g_flushing; });
}

// ---- Offline AOT pre-compiler CLI (`--aot`) ----

namespace {

struct OfflineSystem final : Dynarmic::A32::Coprocessor {
    using CR = Dynarmic::A32::CoprocReg;
    u32 dummy = 0;

    static u64 noop(void*, u32, u32) { return 0; }

    std::optional<Callback> CompileInternalOperation(bool, unsigned, CR, CR, CR, unsigned) override { return std::nullopt; }
    CallbackOrAccessOneWord CompileSendOneWord(bool two, unsigned op1, CR n, CR m, unsigned op2) override {
        if (!two && !op1 && n == CR::C7 && ((m == CR::C10 && (op2 == 4 || op2 == 5)) || (m == CR::C5 && op2 == 4)))
            return Callback{noop, std::nullopt};
        if (!two && !op1 && n == CR::C13 && m == CR::C0 && op2 == 2) return &dummy;
        return {};
    }
    CallbackOrAccessTwoWords CompileSendTwoWords(bool, unsigned, CR) override { return {}; }
    CallbackOrAccessOneWord CompileGetOneWord(bool two, unsigned op1, CR n, CR m, unsigned op2) override {
        if (!two && !op1 && n == CR::C13 && m == CR::C0 && op2 == 2) return &dummy;
        if (!two && !op1 && n == CR::C13 && m == CR::C0 && op2 == 3) return &dummy;
        if (!two && !op1 && n == CR::C9 && m == CR::C13 && !op2) return Callback{noop, std::nullopt};
        return {};
    }
    CallbackOrAccessTwoWords CompileGetTwoWords(bool two, unsigned op, CR m) override {
        if (!two && !op && m == CR::C9) return Callback{noop, std::nullopt};
        return {};
    }
    std::optional<Callback> CompileLoadWords(bool, bool, CR, std::optional<u8>) override { return std::nullopt; }
    std::optional<Callback> CompileStoreWords(bool, bool, CR, std::optional<u8>) override { return std::nullopt; }
};

struct OfflineMemory final : Dynarmic::A32::UserCallbacks {
    const std::vector<ExecRange>* ranges = nullptr;
    const u8* img_bytes = nullptr;
    u32 img_base = 0;
    u32 img_size = 0;

    std::optional<u32> MemoryReadCode(u32 at) override {
        if (!ranges || !img_bytes || at < img_base) return std::nullopt;
        const u32 rva = at - img_base;
        if (u64{rva} + 2 > img_size) return std::nullopt;
        for (const auto& r : *ranges) {
            if (at >= r.start && u64{at} + 2 <= r.end) {
                const size_t avail = static_cast<size_t>(std::min<u64>(4, std::min<u64>(r.end - at, u64{img_size} - rva)));
                u32 v = 0;
                std::memcpy(&v, img_bytes + rva, avail);
                return v;
            }
        }
        return std::nullopt;
    }
    u8 MemoryRead8(u32) override { return 0; }
    u16 MemoryRead16(u32) override { return 0; }
    u32 MemoryRead32(u32) override { return 0; }
    u64 MemoryRead64(u32) override { return 0; }
    void MemoryWrite8(u32, u8) override {}
    void MemoryWrite16(u32, u16) override {}
    void MemoryWrite32(u32, u32) override {}
    void MemoryWrite64(u32, u64) override {}
    void InterpreterFallback(u32, size_t) override {}
    void CallSVC(u32) override {}
    void ExceptionRaised(u32, Dynarmic::A32::Exception) override {}
    void AddTicks(u64) override {}
    u64 GetTicksRemaining() override { return ~0ull >> 1; }
};

void collect_pe_seeds(const u8* mem, u64 base, const ImageInfo& img, const std::vector<ExecRange>& ranges, std::vector<u32>& out) {
    auto in_exec = [&](u32 pc) {
        for (const auto& r : ranges)
            if (pc >= r.start && u64{pc} + 2 <= r.end) return true;
        return false;
    };
    auto add_rva = [&](u32 rva) {
        const u64 pc = base + (rva & ~1u);
        if (pc < (1ull << 32) && in_exec(static_cast<u32>(pc))) out.push_back(static_cast<u32>(pc));
    };

    if (img.entry_rva) add_rva(img.entry_rva);
    if (img.size_of_headers < 0x100 || img.size_of_image < 0x200) return;

    u32 lfanew = 0;
    std::memcpy(&lfanew, mem + 0x3C, 4);
    if (u64{lfanew} + 0x18 + 0x70 > img.size_of_headers) return;
    const u8* oh = mem + lfanew + 24;
    u16 magic = 0;
    std::memcpy(&magic, oh, 2);
    if (magic != 0x10B) return;
    u32 num_dirs = 0;
    std::memcpy(&num_dirs, oh + 92, 4);
    const u8* dirs = oh + 96;

    if (num_dirs > 0) {
        u32 exp_rva = 0, exp_sz = 0;
        std::memcpy(&exp_rva, dirs + 0, 4);
        std::memcpy(&exp_sz, dirs + 4, 4);
        if (exp_rva && exp_sz >= 40 && u64{exp_rva} + 40 <= img.size_of_image) {
            u32 nfuncs = 0, funcs_rva = 0;
            std::memcpy(&nfuncs, mem + exp_rva + 20, 4);
            std::memcpy(&funcs_rva, mem + exp_rva + 28, 4);
            if (funcs_rva && nfuncs <= 65536 && u64{funcs_rva} + u64{nfuncs} * 4 <= img.size_of_image) {
                for (u32 i = 0; i < nfuncs; ++i) {
                    u32 fn_rva = 0;
                    std::memcpy(&fn_rva, mem + funcs_rva + i * 4, 4);
                    if (fn_rva && !(fn_rva >= exp_rva && fn_rva < exp_rva + exp_sz)) add_rva(fn_rva);
                }
            }
        }
    }

    if (num_dirs > 3) {
        u32 pdata_rva = 0, pdata_sz = 0;
        std::memcpy(&pdata_rva, dirs + 3 * 8, 4);
        std::memcpy(&pdata_sz, dirs + 3 * 8 + 4, 4);
        if (pdata_rva && pdata_sz >= 8 && u64{pdata_rva} + pdata_sz <= img.size_of_image) {
            const u32 count = std::min<u32>(pdata_sz / 8, 1000000);
            for (u32 i = 0; i < count; ++i) {
                u32 begin_rva = 0;
                std::memcpy(&begin_rva, mem + pdata_rva + i * 8, 4);
                if (begin_rva) add_rva(begin_rva);
            }
        }
    }

    // Scan PE Base Relocations (.reloc, dir[5]) for Thumb function pointers (vtables, virtual methods,
    // callbacks, .CRT$XCU initializers, and jump-table pointers into read-only .text).
    if (num_dirs > 5) {
        u32 rel_rva = 0, rel_sz = 0;
        std::memcpy(&rel_rva, dirs + 5 * 8, 4);
        std::memcpy(&rel_sz, dirs + 5 * 8 + 4, 4);
        if (rel_rva && rel_sz >= 8 && u64{rel_rva} + rel_sz <= img.size_of_image) {
            u32 off = 0;
            while (off + 8 <= rel_sz) {
                u32 page_rva = 0, blk_sz = 0;
                std::memcpy(&page_rva, mem + rel_rva + off, 4);
                std::memcpy(&blk_sz, mem + rel_rva + off + 4, 4);
                if (blk_sz < 8 || off + blk_sz > rel_sz) break;
                const u32 nent = (blk_sz - 8) / 2;
                for (u32 i = 0; i < nent; ++i) {
                    u16 ent = 0;
                    std::memcpy(&ent, mem + rel_rva + off + 8 + i * 2, 2);
                    if ((ent >> 12) != 3) continue;  // IMAGE_REL_BASED_HIGHLOW
                    const u32 rva = page_rva + (ent & 0x0FFFu);
                    if (u64{rva} + 4 > img.size_of_image) continue;
                    u32 val = 0;
                    std::memcpy(&val, mem + rva, 4);
                    if ((val & 1u) != 1u) continue;  // ARMNT Thumb interworking bit
                    const u32 pc = val & ~1u;
                    if (!in_exec(pc) || pc < base) continue;
                    const u32 pc_rva = static_cast<u32>(pc - base);
                    if (u64{pc_rva} + 2 > img.size_of_image) continue;
                    u16 hw = 0;
                    std::memcpy(&hw, mem + pc_rva, 2);
                    if (hw == 0x0000 || hw == 0xFFFF) continue;  // skip alignment/padding words
                    out.push_back(pc);
                }
                off += blk_sz;
            }
        }
    }
}

std::mutex g_cli_io_mu;
std::mutex g_large_mod_mu;  // serialize >= 8 MiB modules so phones don't swap-thrash

bool precompile_one(const std::u16string& nt_path, OfflineMemory& mem_cb, Dynarmic::A32::Jit& jit,
                    std::atomic<size_t>& done_counter, size_t total, bool force) {
    NTSTATUS s = st::SUCCESS;
    auto sec = open_image_section(nt_path, s);
    if (!sec || !sec->img.arm32) return false;

    const auto slash0 = sec->host_path.find_last_of('/');
    const char* name = slash0 == std::string::npos ? sec->host_path.c_str() : sec->host_path.c_str() + slash0 + 1;

    // Serialize giant ARM32 modules (>= 8 MiB image) before allocating img_bytes / visited / all_fresh
    // so multiple huge DLLs (venetium_engine.dll, xul.dll, msoimm.dll) never exhaust device RAM at once.
    std::unique_lock<std::mutex> large_lk(g_large_mod_mu, std::defer_lock);
    if (sec->img.size_of_image >= (8u << 20)) large_lk.lock();

    u64 base = 0;
    std::vector<u8> img_bytes;
    if (!read_shared_image_32(*sec, base, img_bytes)) {
        done_counter.fetch_add(1);
        return false;
    }

    auto ranges = ro_exec_ranges_of(sec->img, base);
    FileOrigin origin{};
    if (ranges.empty() || !make_origin(sec->fd, base, sec->img.size_of_image, origin)) {
        done_counter.fetch_add(1);
        return false;
    }

    AotModule mod;
    mod.host_path = sec->host_path;
    const std::string stem = module_stem(sec->host_path);
    mod.aot_path = stem + ".aot";
    mod.lock_path = stem + ".lock";
    mod.origin = origin;
    mod.exec_ranges = ranges;

    // Fast-skip if an up-to-date offline-precompiled PNTAOT02 file for this exact DLL + base + ABI already exists (unless forced).
    if (!force) {
        AotFileHeader hdr{};
        size_t file_bytes = 0;
        if (read_aot_header(mod.aot_path, hdr, file_bytes) && (hdr.flags & kAotFlagPrecompileComplete) != 0 &&
            validate_header(hdr, file_bytes, mod.origin, jit.AotAbiHash(), true)) {
            const size_t blks = hdr.block_count;
            const size_t kb = file_bytes >> 10;
            const size_t cur = done_counter.fetch_add(1) + 1;
            std::lock_guard lk(g_cli_io_mu);
            std::fprintf(stderr, "[aot] %-28s %6zu blks %5zu KB | cached\n", name, blks, kb);
            std::fprintf(stdout, "d %zu %zu %s %zu %zu\n", cur, total, name, blks, kb);
            std::fflush(stdout);
            return true;
        }
    }

    {
        std::lock_guard lk(g_cli_io_mu);
        std::fprintf(stdout, "p %zu %zu %s\n", done_counter.load(), total, name);
        std::fflush(stdout);
    }

    const auto t0 = std::chrono::steady_clock::now();
    std::vector<u32> seeds;
    collect_pe_seeds(img_bytes.data(), base, sec->img, ranges, seeds);
    if (seeds.empty()) {
        write_empty_aot_sentinel(mod, jit.AotAbiHash());
        const size_t cur = done_counter.fetch_add(1) + 1;
        std::lock_guard lk(g_cli_io_mu);
        std::fprintf(stderr, "[aot] %-28s %6u blks %5u KB |    0 ms (empty)\n", name, 0u, 0u);
        std::fprintf(stdout, "d %zu %zu %s 0 0\n", cur, total, name);
        std::fflush(stdout);
        return true;
    }

    mem_cb.ranges = &ranges;
    mem_cb.img_bytes = img_bytes.data();
    mem_cb.img_base = static_cast<u32>(base);
    mem_cb.img_size = sec->img.size_of_image;
    jit.ClearCacheNow();
    jit.DrainRecordedAotBlocks();
    jit.SetAotRecording(true);

    std::unordered_set<u64> visited;
    visited.reserve(seeds.size() * 4 + 1024);
    std::deque<u64> q;
    for (u32 pc : seeds) {
        const u64 loc = (1ull << 32) | (pc & ~1u);
        if (visited.insert(loc).second) q.push_back(loc);
    }
    std::vector<u32>().swap(seeds);

    // Flush scratch code cache whenever it nears 18 MiB; stop once module caps are reached so we don't
    // waste CPU/RAM translating blocks that merge_and_save_aot_file will discard.
    std::vector<Dynarmic::A32::AotBlock> all_fresh;
    size_t fresh_code_bytes = 0;
    while (!q.empty()) {
        if (jit.Done().bytes >= (18u << 20)) {
            auto part = jit.DrainRecordedAotBlocks();
            for (const auto& b : part) fresh_code_bytes += b.code.size();
            all_fresh.insert(all_fresh.end(), std::make_move_iterator(part.begin()), std::make_move_iterator(part.end()));
            jit.ClearCacheNow();
            if (all_fresh.size() >= kMaxModuleBlocks || fresh_code_bytes >= kMaxModuleCodeBytes) break;
        }
        const u64 loc = q.front();
        q.pop_front();
        const u32 pc = static_cast<u32>(loc);
        if (!mod.contains_ro_exec(pc, 2)) continue;
        auto nexts = jit.PrecompileBlock(loc);
        for (u64 nxt : nexts) {
            const u32 npc = static_cast<u32>(nxt);
            if (mod.contains_ro_exec(npc, 2) && visited.insert(nxt).second) q.push_back(nxt);
        }
    }

    auto tail = jit.DrainRecordedAotBlocks();
    all_fresh.insert(all_fresh.end(), std::make_move_iterator(tail.begin()), std::make_move_iterator(tail.end()));
    jit.ClearCacheNow();
    jit.SetAotRecording(false);
    mem_cb.ranges = nullptr;
    mem_cb.img_bytes = nullptr;
    // Free graph/image buffers before merge_and_save_aot_file sorts and writes the .aot file.
    std::deque<u64>().swap(q);
    std::unordered_set<u64>().swap(visited);
    std::vector<u8>().swap(img_bytes);

    size_t saved_blks = 0, saved_bytes = 0;
    const bool saved = merge_and_save_aot_file(mod, jit.AotAbiHash(), std::move(all_fresh), &saved_blks, &saved_bytes, true, force);
    if (!saved) write_empty_aot_sentinel(mod, jit.AotAbiHash());
    const auto comp_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
    const size_t cur = done_counter.fetch_add(1) + 1;
    {
        std::lock_guard lk(g_cli_io_mu);
        std::fprintf(stderr, "[aot] %-28s %6zu blks %5zu KB | %4lld ms%s\n", name, saved_blks, saved_bytes >> 10,
                     static_cast<long long>(comp_ms), saved ? "" : " (empty)");
        std::fprintf(stdout, "d %zu %zu %s %zu %zu\n", cur, total, name, saved_blks, saved_bytes >> 10);
        std::fflush(stdout);
    }
    return true;
}

void collect_arm32_recursive(const std::string& host_dir, const std::string& root, int depth, u64 abi_hash,
                             bool force, size_t& skipped_out, std::vector<std::u16string>& out) {
    if (depth > 4) return;
    DIR* d = opendir(host_dir.c_str());
    if (!d) return;
    std::vector<std::string> entries;
    while (dirent* e = readdir(d)) {
        if (e->d_name[0] == '.' && (e->d_name[1] == 0 || (e->d_name[1] == '.' && e->d_name[2] == 0))) continue;
        entries.emplace_back(e->d_name);
    }
    closedir(d);
    std::sort(entries.begin(), entries.end());
    for (const auto& name : entries) {
        const std::string full = host_dir + "/" + name;
        struct stat sb;
        if (lstat(full.c_str(), &sb) != 0) continue;
        if (S_ISDIR(sb.st_mode)) {
            collect_arm32_recursive(full, root, depth + 1, abi_hash, force, skipped_out, out);
        } else if (S_ISREG(sb.st_mode) && name.size() > 4 &&
                   (strcasecmp(name.c_str() + name.size() - 4, ".dll") == 0 ||
                    strcasecmp(name.c_str() + name.size() - 4, ".exe") == 0)) {
            // Quick PE header check: only keep genuine ARM32 (IMAGE_FILE_MACHINE_ARMNT) images with code!
            int fd = ::open(full.c_str(), O_RDONLY | O_CLOEXEC);
            if (fd < 0) continue;
            ImageInfo info{};
            const bool is_arm32 = nt_success(read_image_info(fd, info)) && info.arm32 && !info.il_only;
            bool has_ro_exec = false;
            if (is_arm32) {
                for (const auto& sc : info.sections)
                    if ((sc.chars & 0x20000000) && !(sc.chars & 0x80000000) && std::max(sc.vsize, sc.raw_size) > 0) has_ro_exec = true;
            }
            const bool fresh = is_arm32 && has_ro_exec && !force && is_aot_fresh_fast(full, fd, info.size_of_image, abi_hash);
            ::close(fd);
            if (!is_arm32 || !has_ro_exec) continue;
            if (fresh) {
                ++skipped_out;
                continue;
            }
            std::string rel = full.substr(root.size());
            for (char& ch : rel)
                if (ch == '/') ch = '\\';
            out.push_back(u"\\??\\C:" + widen(rel));
        }
    }
}

Dynarmic::A32::UserConfig make_offline_config(u64 hwcap) {
    Dynarmic::A32::UserConfig c{};
    c.arch_version = Dynarmic::A32::ArchVersion::v8;
    c.define_unpredictable_behaviour = true;
    c.always_little_endian = true;
    c.enable_cycle_counting = false;
    c.code_cache_size = 24u << 20;
    c.fastmem_pointer = 0;
    c.recompile_on_fastmem_failure = false;
    c.leave_on_fastmem_failure = true;
    c.check_halt_on_memory_access = true;
    c.inline_windows_cp15 = true;
    c.host = {!!(hwcap & HWCAP_CRC32), !!(hwcap & HWCAP_AES), !!(hwcap & HWCAP_PMULL), !!(hwcap & HWCAP_SHA1),
              !!(hwcap & HWCAP_SHA2)};
    return c;
}

}  // namespace

int aot_precompile_cli(const std::string& root, const std::string& target) {
    const auto start = std::chrono::steady_clock::now();
    fs_init(root, false);
    images_init(root, false);
    aot_init(root);
    if (aot_dir_path.empty()) {
        std::fprintf(stderr, "pocketnt: cannot create AOT cache directory %s.aot\n", root.c_str());
        return 1;
    }

    const u64 has = getauxval(AT_HWCAP);
    const Dynarmic::A32::UserConfig base_cfg = make_offline_config(has);
    const u64 abi_hash = Dynarmic::A32::Jit::ComputeAotAbiHash(base_cfg);
    aot_set_abi_hash(abi_hash);

    const bool force = (target == "force");
    const bool background = (target == "bg" || target == "apps-bg");
    const bool apps_mode = (target == "apps" || target == "apps-bg");
    // What an --aot that was stopped has left (new.*). Not while Windows runs: its programs save their code in such files too.
    if (DIR* d = background ? nullptr : opendir(aot_dir_path.c_str())) {
        while (dirent* e = readdir(d)) {
            if (std::strncmp(e->d_name, "new.", 4) == 0) {
                unlink((aot_dir_path + "/" + e->d_name).c_str());
            }
        }
        closedir(d);
    }

    auto prune_stale_abi = [&]() {
        if (target != "all" && target != "force" && target != "bg" && target != "system" && !apps_mode) return;
        DIR* d = opendir(aot_dir_path.c_str());
        if (!d) return;
        size_t pruned = 0;
        while (dirent* e = readdir(d)) {
            const std::string fn = e->d_name;
            if (fn.size() <= 4 || fn.compare(fn.size() - 4, 4, ".aot") != 0) continue;
            const std::string full = aot_dir_path + "/" + fn;
            int fd = ::open(full.c_str(), O_RDONLY | O_CLOEXEC);
            if (fd < 0) continue;
            AotFileHeader hdr{};
            const bool stale = pread(fd, &hdr, sizeof hdr, 0) != static_cast<ssize_t>(sizeof hdr) ||
                               std::memcmp(hdr.magic, kAotMagic, sizeof kAotMagic) != 0 ||
                               hdr.version != kAotVersion || hdr.abi_hash != abi_hash;
            ::close(fd);
            if (stale && unlink(full.c_str()) == 0) ++pruned;
        }
        closedir(d);
        if (pruned > 0) std::fprintf(stderr, "[aot] pruned %zu stale-ABI .aot file(s)\n", pruned);
    };

    if (background) {
        if (nice(10) < 0) {}
    }
    size_t skipped = 0;
    std::vector<std::u16string> todo;
    // -1 for Data/PROGRAMS: the packages in its WINDOWSAPPS lie one directory deeper than the others there.
    if (target == "all" || force || background) {
        collect_arm32_recursive(root + "/Windows/SysArm32", root, 0, abi_hash, force, skipped, todo);
        if (access((root + "/Data/PROGRAMS").c_str(), F_OK) == 0) {
            collect_arm32_recursive(root + "/Data/PROGRAMS", root, -1, abi_hash, force, skipped, todo);
        } else {
            collect_arm32_recursive(root + "/Data/Programs", root, -1, abi_hash, force, skipped, todo);
        }
        collect_arm32_recursive(root + "/Programs", root, 0, abi_hash, force, skipped, todo);
        collect_arm32_recursive(root + "/WPSystem", root, 0, abi_hash, force, skipped, todo);
        collect_arm32_recursive(root + "/AppInstall", root, 0, abi_hash, force, skipped, todo);
    } else if (target == "system" || apps_mode) {
        std::vector<std::u16string> raw;
        static constexpr const char* kCoreDlls[] = {
            "ntdll.dll", "kernelbase.dll", "kernel32.dll", "ucrtbase.dll", "msvcrt.dll",
            "combase.dll", "rpcrt4.dll", "sechost.dll", "oleaut32.dll", "user32.dll", "gdi32.dll",
            "shcore.dll", "twinapi.appcore.dll", "WinTypes.dll", "CoreMessaging.dll", "CoreUIComponents.dll",
            "Windows.UI.dll", "Windows.UI.Xaml.dll", "Windows.UI.Xaml.Phone.dll",
            "dcomp.dll", "d2d1.dll", "d3d11.dll", "dxgi.dll", "d3d10warp.dll", "DWrite.dll",
        };
        for (const char* name : kCoreDlls) raw.push_back(u"\\??\\C:\\Windows\\SysArm32\\" + widen(name));
        for (const auto& t : raw) {
            ResolvedPath rp;
            if (!nt_success(resolve_nt_path(t, rp)) || !rp.exists) continue;
            if (apps_mode) {
                int fd = ::open(rp.host.c_str(), O_RDONLY | O_CLOEXEC);
                if (fd >= 0) {
                    ImageInfo info{};
                    const bool ok = nt_success(read_image_info(fd, info)) && info.arm32 && !info.il_only;
                    const bool fresh = ok && is_aot_fresh_fast(rp.host, fd, info.size_of_image, abi_hash);
                    ::close(fd);
                    if (!ok) continue;
                    if (fresh) {
                        ++skipped;
                        continue;
                    }
                }
            }
            todo.push_back(t);
        }
        if (access((root + "/Data/PROGRAMS").c_str(), F_OK) == 0) {
            collect_arm32_recursive(root + "/Data/PROGRAMS", root, -1, abi_hash, false, skipped, todo);
        } else {
            collect_arm32_recursive(root + "/Data/Programs", root, -1, abi_hash, false, skipped, todo);
        }
        collect_arm32_recursive(root + "/Programs", root, 0, abi_hash, false, skipped, todo);
        collect_arm32_recursive(root + "/WPSystem", root, 0, abi_hash, false, skipped, todo);
        if (apps_mode) {
            collect_arm32_recursive(root + "/AppInstall", root, 0, abi_hash, false, skipped, todo);
        }
    } else {
        std::u16string p = widen(target);
        if (p.size() > 2 && p[1] == u':') todo.push_back(u"\\??\\" + p);
        else todo.push_back(u"\\??\\C:\\Windows\\SysArm32\\" + p);
    }

    if (todo.empty()) {
        prune_stale_abi();
        const auto scan_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
        std::fprintf(stderr, "[aot] up to date: %zu modules cached (%lld ms, abi=%016llx)\n",
                     skipped, static_cast<long long>(scan_ms), static_cast<unsigned long long>(abi_hash));
        std::fprintf(stdout, "done 0 %zu %016llx\n", skipped, static_cast<unsigned long long>(abi_hash));
        std::fflush(stdout);
        return skipped > 0 ? 0 : 1;
    }

    const long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
    const size_t max_workers = background ? 1u : 4u;
    const size_t workers =
        std::clamp<size_t>(ncpu > 0 ? static_cast<size_t>(ncpu) : 4, 1, std::min<size_t>(max_workers, todo.size()));

    // Construct worker Jit instances sequentially (safe ExceptionHandler registration), then compile in parallel!
    struct Worker {
        OfflineMemory mem_cb;
        std::shared_ptr<OfflineSystem> sys_cp15 = std::make_shared<OfflineSystem>();
        std::unique_ptr<Dynarmic::A32::Jit> jit;
    };
    std::vector<std::unique_ptr<Worker>> pool(workers);
    for (size_t i = 0; i < workers; ++i) {
        pool[i] = std::make_unique<Worker>();
        Dynarmic::A32::UserConfig c = base_cfg;
        c.callbacks = &pool[i]->mem_cb;
        c.coprocessors[15] = pool[i]->sys_cp15;
        pool[i]->jit = std::make_unique<Dynarmic::A32::Jit>(c);
    }

    std::atomic<size_t> next_idx{0};
    std::atomic<size_t> done_counter{0};
    std::atomic<size_t> ok_count{0};

    std::vector<std::thread> threads;
    threads.reserve(workers);
    for (size_t w = 0; w < workers; ++w) {
        threads.emplace_back([&, w] {
            for (;;) {
                const size_t i = next_idx.fetch_add(1);
                if (i >= todo.size()) break;
                if (precompile_one(todo[i], pool[w]->mem_cb, *pool[w]->jit, done_counter, todo.size(), force)) {
                    ok_count.fetch_add(1);
                }
            }
        });
    }
    for (auto& th : threads) th.join();
    prune_stale_abi();

    const auto total_ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - start).count();
    std::fprintf(stderr, "[aot] done: compiled %zu/%zu modules (%zu already cached, %zu threads) into %s (%lld ms, abi=%016llx)\n",
                 ok_count.load(), todo.size(), skipped, workers, aot_dir_path.c_str(),
                 static_cast<long long>(total_ms), static_cast<unsigned long long>(abi_hash));
    std::fprintf(stdout, "done %zu %zu %016llx\n", ok_count.load(), todo.size() + skipped, static_cast<unsigned long long>(abi_hash));
    std::fflush(stdout);
    return (ok_count.load() + skipped) > 0 ? 0 : 1;
}

}  // namespace pn::wow
