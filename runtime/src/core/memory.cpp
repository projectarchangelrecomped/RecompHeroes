// Guest memory: one 4 GB host reservation. The guest RAM (kGuestRamSize: the console's 24 MB and the
// heap's extra RAM) is one memory mapped at base + 0x80000000 and at its uncached mirror
// base + 0xC0000000 (plat::ReserveGuest): the generated code adds the address to base, no mask.
#include "runtime.h"

#include "platform.h"

#include <cstring>

namespace sh {

uint8_t* g_base = nullptr;
static uint8_t g_locked_cache[kLockedCacheSize];

// The same RAM seen without the processor's cache, and the cache used as memory.
constexpr uint32_t kUncachedStart = 0xC0000000u, kLockedCacheStart = 0xE0000000u;
constexpr uint32_t kCachedTop = 2u;  // the 2 highest bits of a cached address

bool MemoryInit() {
    g_base = plat::ReserveGuest(kGuestRamSize);
    if (!g_base)
        return false;
    std::memset(g_locked_cache, 0, sizeof(g_locked_cache));
    return true;
}


uint8_t* GuestPtr(uint32_t address, uint32_t size) {
    uint32_t phys;
    if (address < kGuestRamSize)
        phys = address;
    else if ((address & kPhysicalMask) < kGuestRamSize && (address >> 30) == kCachedTop)
        phys = address & kPhysicalMask;
    else if (address >= kUncachedStart && address < kUncachedStart + kGuestRamSize)
        phys = address - kUncachedStart;
    else if (address >= kLockedCacheStart && uint64_t(address) + size <= kLockedCacheStart + kLockedCacheSize)
        return g_locked_cache + (address - kLockedCacheStart);
    else
        return nullptr;
    if (uint64_t(phys) + size > kGuestRamSize)
        return nullptr;
    return g_base + kGuestRamStart + phys;
}

std::string ReadCString(uint32_t ea, size_t max) {
    std::string s;
    for (size_t i = 0; i < max; i++) {
        const uint8_t* p = GuestPtr(ea + (uint32_t)i);
        if (!p || !*p)
            break;
        s += (char)*p;
    }
    return s;
}

// The RAM above 24 MB joins the game heap as one free block behind a fence block, where the console's
// RAM ended: small mallocs keep using the console's 24 MB first, big ones and late stages never run
// out. Notas: docs/notas_codigo.md#memory-extra-ram
constexpr game::HeapBlock kFence{kGuestRamStart + kMem1Size};
constexpr uint32_t kFenceSize = 0x40u;
// RAM left unused at the very end. When the game makes a block bigger (fn_8001247C) it copies the old one with the size of
// its header added, so it reads 0x20 bytes past its end. On the console there is always RAM after the heap.
constexpr uint32_t kEndMargin = 0x40u;
static_assert(kEndMargin >= game::HeapBlock::kHeaderSize);
constexpr uint32_t kExtraHeapSize = kExtraRamSize - kFenceSize - kEndMargin;
constexpr uint32_t kMostBlocks = 1000000u;  // of the heap, in case its list is broken

static bool InConsoleRam(uint32_t block) { return block >= kGuestRamStart && block < kFence.address; }

bool JoinExtraRam() {
    constexpr game::HeapBlock kExtra{kFence.address + kFenceSize};
    // already in this heap: the top of the game's blocks still points at the fence
    if (kFence.size() == kFenceSize) {
        const game::HeapBlock below{kFence.below()};
        if (InConsoleRam(below.address) && below.above() == kFence.address)
            return true;
    }
    game::HeapBlock top{game::first_free_block()};
    if (!InConsoleRam(top.address))
        return false;  // no heap yet
    for (uint32_t i = 0; i < kMostBlocks; ++i) {
        const game::HeapBlock up{top.above()};
        if (!InConsoleRam(up.address))
            break;
        top = up;
    }
    kFence.previous_free() = 0u;  // allocated
    kFence.next_free() = 0u;
    kFence.above() = kExtra.address;
    kFence.below() = top.address;
    kFence.size() = kFenceSize;
    const game::HeapBlock last_free{game::last_free_block()};
    kExtra.previous_free() = last_free.address;
    kExtra.next_free() = 0u;
    kExtra.above() = 0u;
    kExtra.below() = kFence.address;
    kExtra.size() = kExtraHeapSize;
    top.above() = kFence.address;
    if (IsGuestRam(last_free.address))
        last_free.next_free() = kExtra.address;
    else
        game::first_free_block() = kExtra.address;
    game::last_free_block() = kExtra.address;
    Log("heap: +%u KB en %08X (RAM extra)", kExtraHeapSize >> 10, kExtra.address);
    return true;
}

// The console's RAM, and of the RAM above it the blocks in use. A block is free when it is in the free list (it has a
// previous or a next one there, or it is the only one).
void ForEachUsedRamRange(void (*f)(uint32_t ea, uint32_t bytes, void* user), void* user) {
    f(kGuestRamStart, kMem1Size, user);
    if (kFence.size() != kFenceSize)
        return;  // not joined yet: the RAM above 24 MB is unused
    const uint32_t head = game::first_free_block();
    game::HeapBlock block = kFence;
    for (uint32_t i = 0; i < kMostBlocks && IsGuestRam(block.address, block.kHeaderSize) && block.address >= kFence.address;
         ++i) {
        const uint32_t size = block.size(), up = block.above();
        if (size < block.kHeaderSize || size > kGuestRamEnd - block.address)
            break;  // not a block header
        const bool free = block.previous_free() != 0 || block.next_free() != 0 || block.address == head;
        if (!free)
            f(block.address, size, user);
        if (up <= block.address)
            break;  // the top block
        block = {up};
    }
}

}  // namespace sh
