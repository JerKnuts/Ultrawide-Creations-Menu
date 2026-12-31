#pragma once

// Finds the game code and data this plugin touches, so a game update that only
// moves them does not stop the mod.
//
// The rest of the source names everything by its address in the reference build.
// At startup each function involved is found again by its fingerprint: its
// length and every byte except the addresses it refers to. Data and leaf
// functions are then read out of the matched code. Anything that is missing,
// ambiguous, or inconsistent fails the whole lookup.

#include <Windows.h>

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <iterator>
#include <span>
#include <string>
#include <unordered_map>
#include <vector>

namespace gameLookup {
struct Unit
{
    std::uint32_t rva;  // In the reference build
    std::uint32_t size;
    std::uint64_t hash;
    std::uint32_t firstField;
    std::uint32_t fieldCount;
    bool leaf;  // Not in the exception table, so searched for at 16-byte steps
    std::uint8_t firstByte;  // Never part of an address
};

// Four bytes inside a unit that hold an address, ignored by the fingerprint.
struct Field
{
    std::uint32_t offset;
    std::uint32_t raw;     // Reference bytes
    std::uint32_t target;  // Address they refer to
    bool relative;         // Relative to the instruction, else to the image
};

// Data with no reference of its own, at a fixed distance from data that has one.
struct Derived
{
    std::uint32_t rva;
    std::uint32_t from;
};

// Constants whose value the patches rely on.
struct Check
{
    std::uint32_t rva;
    std::uint32_t value;
};
}

#include "GameSignatures.h"

namespace gameLookup {
struct State
{
    std::vector<std::uint32_t> found;  // Current start of each unit
    std::unordered_map<std::uint32_t, std::uint32_t> targets;
    bool reference = false;  // Running the reference build without a lookup
};

inline State& Current()
{
    static State state;
    return state;
}

inline std::uint32_t Read32(const std::byte* address)
{
    std::uint32_t value = 0;
    std::memcpy(&value, address, sizeof(value));
    return value;
}

inline const Unit* UnitAt(std::uint32_t rva)
{
    const auto* next = std::upper_bound(std::begin(units), std::end(units), rva,
        [](std::uint32_t value, const Unit& unit) { return value < unit.rva; });
    if (next == std::begin(units)) {
        return nullptr;
    }
    const auto* unit = next - 1;
    return rva < unit->rva + unit->size ? unit : nullptr;
}

// Current address of a reference-build address, or zero if it is not known.
inline std::uint32_t Find(std::uint32_t rva)
{
    const auto& state = Current();
    if (state.reference) {
        return rva;
    }
    if (const auto* unit = UnitAt(rva)) {
        return state.found[unit - std::begin(units)] + (rva - unit->rva);
    }
    if (const auto it = state.targets.find(rva); it != state.targets.end()) {
        return it->second;
    }
    for (const auto& entry : derived) {
        if (entry.rva == rva) {
            const auto it = state.targets.find(entry.from);
            return it != state.targets.end() ? it->second + (rva - entry.from) : 0;
        }
    }
    return 0;
}

inline std::uint64_t Fingerprint(const std::byte* code, const Unit& unit)
{
    std::vector<std::byte> bytes(code, code + unit.size);
    for (std::uint32_t i = 0; i < unit.fieldCount; ++i) {
        std::memset(bytes.data() + fields[unit.firstField + i].offset, 0, 4);
    }
    std::uint64_t hash = 0xCBF29CE484222325ull;  // FNV-1a
    for (const auto byte : bytes) {
        hash = (hash ^ std::to_integer<std::uint64_t>(byte)) * 0x100000001B3ull;
    }
    return hash;
}

// Reads the running image. On failure, error says what could not be found.
inline bool Initialize(std::uintptr_t base, std::string& error)
{
    auto& state = Current();
    state = {};

    const auto* image = reinterpret_cast<const std::byte*>(base);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const auto imageSize = nt->OptionalHeader.SizeOfImage;
    const auto& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    const std::span functions{
        reinterpret_cast<const IMAGE_RUNTIME_FUNCTION_ENTRY*>(base + directory.VirtualAddress),
        directory.Size / sizeof(IMAGE_RUNTIME_FUNCTION_ENTRY)
    };

    std::unordered_multimap<std::uint32_t, std::size_t> bySize;
    for (std::size_t i = 0; i < std::size(units); ++i) {
        bySize.emplace(units[i].size, i);
    }
    state.found.assign(std::size(units), 0);
    std::vector<std::uint32_t> matches(std::size(units), 0);
    for (const auto& function : functions) {
        const auto begin = function.BeginAddress;
        const auto size = function.EndAddress - begin;
        const auto [first, last] = bySize.equal_range(size);
        for (auto it = first; it != last; ++it) {
            if (begin < imageSize && size <= imageSize - begin &&
                Fingerprint(image + begin, units[it->second]) == units[it->second].hash) {
                state.found[it->second] = begin;
                ++matches[it->second];
            }
        }
    }
    const std::span sections{ IMAGE_FIRST_SECTION(nt), nt->FileHeader.NumberOfSections };
    for (std::size_t i = 0; i < std::size(units); ++i) {
        const auto& unit = units[i];
        if (!unit.leaf) {
            continue;
        }
        matches[i] = 0;
        for (const auto& section : sections) {
            if (!(section.Characteristics & IMAGE_SCN_MEM_EXECUTE)) {
                continue;
            }
            for (auto at = section.VirtualAddress;
                 at + unit.size <= section.VirtualAddress + section.Misc.VirtualSize; at += 16) {
                if (image[at] == std::byte{ unit.firstByte } && Fingerprint(image + at, unit) == unit.hash) {
                    state.found[i] = at;
                    ++matches[i];
                }
            }
        }
    }

    const auto fail = [&](const char* what, std::uint32_t rva) {
        char text[96]{};
        sprintf_s(text, "%s (reference address 0x%X)", what, rva);
        error = text;
        return false;
    };
    for (std::size_t i = 0; i < std::size(units); ++i) {
        if (matches[i] != 1) {
            return fail(matches[i] ? "a game function is ambiguous" : "a game function changed", units[i].rva);
        }
    }

    for (std::size_t i = 0; i < std::size(units); ++i) {
        const auto& unit = units[i];
        for (std::uint32_t j = 0; j < unit.fieldCount; ++j) {
            const auto& field = fields[unit.firstField + j];
            const auto raw = Read32(image + state.found[i] + field.offset);
            auto target = field.target + (raw - field.raw);
            if (field.relative) {
                target += state.found[i] - unit.rva;
            }
            if (target >= imageSize) {
                return fail("a reference leaves the game image", field.target);
            }
            if (const auto* owner = UnitAt(field.target)) {
                if (target != state.found[owner - std::begin(units)] + (field.target - owner->rva)) {
                    return fail("a function reference disagrees", field.target);
                }
            } else if (const auto [it, added] = state.targets.emplace(field.target, target);
                !added && it->second != target) {
                return fail("references to the same data disagree", field.target);
            }
        }
    }

    for (const auto rva : requested) {
        if (!Find(rva)) {
            return fail("an address could not be located", rva);
        }
    }
    for (const auto& check : checks) {
        if (Read32(image + Find(check.rva)) != check.value) {
            return fail("a game constant changed", check.rva);
        }
    }
    return true;
}

// On the reference build the addresses are already right. Each patch group
// still checks its own stock bytes.
inline void UseReferenceAddresses()
{
    Current().reference = true;
}

// Translates an address the plugin asks for. Only listed addresses are
// guaranteed to resolve, which the generator ensures.
inline std::uint32_t Rva(std::uintptr_t reference)
{
    return Find(static_cast<std::uint32_t>(reference));
}
}
