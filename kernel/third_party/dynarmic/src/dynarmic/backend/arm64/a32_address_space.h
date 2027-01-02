/* This file is part of the dynarmic project.
 * Copyright (c) 2022 MerryMage
 * SPDX-License-Identifier: 0BSD
 */

#pragma once

#include <array>
#include <memory>

#include <boost/icl/interval_set.hpp>
#include <tsl/robin_map.h>

#include "dynarmic/backend/arm64/address_space.h"
#include "dynarmic/interface/A32/aot.h"
#include "dynarmic/interface/A32/config.h"

namespace Dynarmic::Backend::Arm64 {

struct EmittedBlockInfo;
struct A32JitState;

class A32AddressSpace final : public AddressSpace {
public:
    explicit A32AddressSpace(const A32::UserConfig& conf);

    IR::Block GenerateIR(IR::LocationDescriptor) const override;

    void ClearCache() override;

    void InvalidateCacheRanges(const boost::icl::interval_set<u32>& ranges);

    static std::uint64_t ComputeAotAbiHash(const A32::UserConfig& conf);
    std::uint64_t AotAbiHash() const;
    void SetAotRecording(bool enable) { aot_recording = enable; }
    std::vector<A32::AotBlock> DrainRecordedAotBlocks();
    std::size_t LoadAotBlocks(const std::vector<A32::AotBlock>& blocks, std::size_t max_bytes);
    std::vector<std::uint64_t> PrecompileBlock(std::uint64_t location);
    A32::AotStats GetAotStats() const { return aot_stats; }

    A32JitState* state = nullptr;  // PocketNT: of the one that runs this code

protected:
    friend class A32Core;

    struct alignas(16) FastDispatchEntry {
        u64 location_descriptor = ~u64{0};
        CodePtr code_ptr = nullptr;
    };
    static constexpr size_t FastDispatchTableSize = 0x4000;  // PocketNT: 16384 entries = 256 KiB (halves vtable/indirect collisions)
    static constexpr size_t FastDispatchSlot(u64 val) {
        return static_cast<size_t>(((val ^ (val >> 13)) >> 1) & (FastDispatchTableSize - 1));
    }

    void EmitPrelude();
    void ClearFastDispatchTable();
    void OnInvalidate(const std::vector<u32>& gone) override;
    EmitConfig GetEmitConfig() override;
    void RegisterNewBasicBlock(const IR::Block& block, const EmittedBlockInfo& block_info) override;
    void RecordAotBlock(const IR::Block& block, const EmittedBlockInfo& block_info) override;
    CodePtr TryLoadAotBlock(IR::LocationDescriptor descriptor) override;
    CodePtr InsertAotBlockUnlocked(const A32::AotBlockView& b);
    void LeaveAt(IR::LocationDescriptor location) override;

    const A32::UserConfig conf;
    std::unique_ptr<std::array<FastDispatchEntry, FastDispatchTableSize>> fast_dispatch_table;
    bool aot_recording = false;
    std::vector<A32::AotBlock> recorded_aot_blocks;
    A32::AotStats aot_stats{};
    // PocketNT: the blocks by the page their code begins in, each page's as a list. (Before, an interval tree with a set of
    // blocks in every node.) One may reach into the next pages, so the longest is what to look back.
    static constexpr unsigned page_bits = 12;
    tsl::robin_map<u32, u32> pages;  // the first of the list
    u32 longest = 1;
};

}  // namespace Dynarmic::Backend::Arm64
