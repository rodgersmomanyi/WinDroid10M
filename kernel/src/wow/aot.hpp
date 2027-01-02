// Persistent per-module ARM32 -> ARM64 AOT translation cache ("PNTAOT02": mmap + O(log N) lookup)
// and offline pre-compiler (--aot).
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <dynarmic/interface/A32/aot.h>

#include "../image.hpp"
#include "../nt.hpp"

namespace pn::wow {

// Returns false if POCKETNT_AOT=0.
bool aot_enabled();

// Initializes the on-disk AOT cache directory (<root>.aot).
void aot_init(const std::string& root);

// Sets the process-wide ABI fingerprint from the first Dynarmic Jit instance.
void aot_set_abi_hash(u64 hash);

// Registers an ARM32 PE image mapped at `base` and mmaps any valid cached .aot index read-only.
void aot_module_mapped(const Section& sec, u64 base);

// Marks modules overlapping [start, start + size) as modified/unmapped so lookups skip them and they are never persisted.
void aot_invalidate_range(u64 start, u64 size);

// Lock-free O(log N) lookup of a pre-compiled ARM64 block in mmap'd .aot caches.
bool aot_lookup_block(u64 location, Dynarmic::A32::AotBlockView& out);

// Whether the code of a block that aot_lookup_block() found has changed since.
bool aot_code_changed(u32 pc, u32 size);

// Queues newly JIT-compiled blocks for background merge & persistence to <root>.aot/<hash>.aot.
void aot_submit_blocks(std::vector<Dynarmic::A32::AotBlock>&& blocks);

// Synchronously flushes any queued AOT blocks to disk (called on process shutdown).
void aot_flush();

// Standalone offline AOT pre-compiler CLI: `pocketnt --root DIR --aot <system|all|PATH>`.
int aot_precompile_cli(const std::string& root, const std::string& target);

}  // namespace pn::wow
