// Offline compatibility check. Maps Starfield.exe as an image, finds the menu
// code the way the plugin does, and runs the installers against it. It then
// repeats that with the code moved, and confirms that changed code is rejected.
// Use it after a game update before launching the game.
//
//   xmake build PatchCheck
//   build\windows\x64\release\PatchCheck.exe "<path>\Starfield.exe"

#include "../src/CreationsMenu.cpp"

#include <spdlog/spdlog.h>
#include <spdlog/sinks/callback_sink.h>
#include <spdlog/sinks/stdout_sinks.h>

#include <cstdio>

namespace {
int failures = 0;

bool IsCompatibilityFailure(std::string_view message)
{
    // Writes fail on the read-only mapping. Only stock-byte mismatches count.
    for (const auto marker : { "unexpected", "overlapping", "out of range" }) {
        if (message.find(marker) != std::string_view::npos) {
            return true;
        }
    }
    return false;
}

// A resource mapping is not relocated, so absolute pointers such as vtable
// entries still hold preferred-base addresses. Rebase them in this private copy.
bool RelocateImage(std::uintptr_t base)
{
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const auto delta = base - nt->OptionalHeader.ImageBase;
    const auto& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_BASERELOC];
    if (delta == 0 || directory.Size == 0) {
        return true;
    }
    DWORD protection = 0;
    if (!VirtualProtect(reinterpret_cast<void*>(base), nt->OptionalHeader.SizeOfImage, PAGE_READWRITE, &protection)) {
        std::fprintf(stderr, "Could not make the mapped image writable (%lu).\n", GetLastError());
        return false;
    }
    auto offset = directory.VirtualAddress;
    const auto end = directory.VirtualAddress + directory.Size;
    while (offset < end) {
        const auto* block = reinterpret_cast<const IMAGE_BASE_RELOCATION*>(base + offset);
        if (block->SizeOfBlock < sizeof(IMAGE_BASE_RELOCATION)) {
            break;
        }
        const auto* entries = reinterpret_cast<const std::uint16_t*>(block + 1);
        const auto count = (block->SizeOfBlock - sizeof(IMAGE_BASE_RELOCATION)) / sizeof(std::uint16_t);
        for (std::size_t i = 0; i < count; ++i) {
            if ((entries[i] >> 12) == IMAGE_REL_BASED_DIR64) {
                *reinterpret_cast<std::uint64_t*>(base + block->VirtualAddress + (entries[i] & 0xFFF)) += delta;
            }
        }
        offset += block->SizeOfBlock;
    }
    return true;
}

// Stands in for a game update: move every function the lookup needs to new
// space past the image and repoint everything that referred to it.
void MoveGameCode(std::uintptr_t base)
{
    auto* image = reinterpret_cast<std::byte*>(base);
    const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
    auto* nt = reinterpret_cast<IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
    const auto oldSize = nt->OptionalHeader.SizeOfImage;
    const auto& directory = nt->OptionalHeader.DataDirectory[IMAGE_DIRECTORY_ENTRY_EXCEPTION];
    auto* functions = reinterpret_cast<IMAGE_RUNTIME_FUNCTION_ENTRY*>(base + directory.VirtualAddress);
    const auto functionCount = directory.Size / sizeof(IMAGE_RUNTIME_FUNCTION_ENTRY);

    std::vector<std::uint32_t> moved(std::size(gameLookup::units));
    std::uint32_t cursor = (oldSize + 0xFFF) & ~0xFFFu;
    const auto codeStart = cursor;
    for (std::size_t i = 0; i < moved.size(); ++i) {
        moved[i] = cursor;
        cursor += (gameLookup::units[i].size + 0x2F) & ~0xFu;
    }
    const auto deltaAt = [&](std::uint32_t rva) -> std::uint32_t {
        const auto* unit = gameLookup::UnitAt(rva);
        return unit ? moved[unit - std::begin(gameLookup::units)] - unit->rva : 0;
    };
    std::memset(image + codeStart, 0xCC, cursor - codeStart);
    for (std::size_t i = 0; i < moved.size(); ++i) {
        const auto& unit = gameLookup::units[i];
        std::memcpy(image + moved[i], image + unit.rva, unit.size);
        for (std::uint32_t j = 0; j < unit.fieldCount; ++j) {
            const auto& field = gameLookup::fields[unit.firstField + j];
            auto value = field.raw + deltaAt(field.target);
            if (field.relative) {
                value -= moved[i] - unit.rva;
            }
            std::memcpy(image + moved[i] + field.offset, &value, sizeof(value));
        }
    }
    for (std::size_t i = 0; i < functionCount; ++i) {
        const auto delta = deltaAt(functions[i].BeginAddress);
        functions[i].BeginAddress += delta;
        functions[i].EndAddress += delta;
    }
    // Function pointers in data, such as vtable entries.
    const auto* section = IMAGE_FIRST_SECTION(nt);
    for (unsigned i = 0; i < nt->FileHeader.NumberOfSections; ++i, ++section) {
        if (section->Characteristics & IMAGE_SCN_MEM_EXECUTE) {
            continue;
        }
        for (std::uint32_t at = 0; at + 8 <= section->Misc.VirtualSize; at += 8) {
            auto* slot = reinterpret_cast<std::uint64_t*>(image + section->VirtualAddress + at);
            if (*slot >= base && *slot < base + oldSize) {
                *slot += deltaAt(static_cast<std::uint32_t>(*slot - base));
            }
        }
    }
    for (std::size_t i = 0; i < moved.size(); ++i) {
        std::memset(image + gameLookup::units[i].rva, 0xCC, gameLookup::units[i].size);
    }
    // The appended code takes the last section's place in the header.
    auto* last = IMAGE_FIRST_SECTION(nt) + nt->FileHeader.NumberOfSections - 1;
    last->VirtualAddress = codeStart;
    last->Misc.VirtualSize = cursor - codeStart;
    last->Characteristics = IMAGE_SCN_MEM_EXECUTE | IMAGE_SCN_MEM_READ;
    nt->OptionalHeader.SizeOfImage = cursor;
}

void CheckMode(const wchar_t* path, bool ultrawide, bool move)
{
    const auto image = LoadLibraryExW(path, nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!image) {
        std::fprintf(stderr, "Could not map the game executable (%lu).\n", GetLastError());
        ++failures;
        return;
    }
    // Resource mappings set the low bits of the handle.
    auto base = reinterpret_cast<std::uintptr_t>(image) & ~std::uintptr_t{3};
    std::printf("== %s%s ==\n", ultrawide ? "Ultrawide" : "Standard", move ? ", code moved" : "");
    if (move) {
        // A private copy with room to move code into.
        const auto* dos = reinterpret_cast<const IMAGE_DOS_HEADER*>(base);
        const auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS64*>(base + dos->e_lfanew);
        const std::size_t size = nt->OptionalHeader.SizeOfImage;
        auto* copy = static_cast<std::byte*>(
            VirtualAlloc(nullptr, size + 0x200000, MEM_RESERVE | MEM_COMMIT, PAGE_READWRITE));
        if (!copy) {
            std::fprintf(stderr, "Could not copy the image.\n");
            ++failures;
            return;
        }
        std::memcpy(copy, reinterpret_cast<const void*>(base), size);
        // Rebase while the header still names the preferred base.
        const auto delta = reinterpret_cast<std::uintptr_t>(copy);
        base = delta;
    }
    if (!RelocateImage(base)) {
        ++failures;
        FreeLibrary(image);
        return;
    }

    if (move) {
        MoveGameCode(base);
    }
    std::string error;
    if (!gameLookup::Initialize(base, error)) {
        std::printf("Lookup failed: %s\n", error.c_str());
        ++failures;
        return;
    }
    if (move && gameLookup::Rva(0x2C62616) == 0x2C62616) {
        std::printf("The moved code was not followed.\n");
        ++failures;
        return;
    }

    // Entry hook and viewport branches are checked without being written.
    const auto call = gameLookup::Rva(0x13C4EC0);
    const auto* site = reinterpret_cast<const std::byte*>(base + call);
    if (ReadMarketplaceField<unsigned char>(site, 0) != 0xE8 ||
        static_cast<std::intptr_t>(call) + 5 + ReadMarketplaceField<std::int32_t>(site, 1) !=
            static_cast<std::intptr_t>(gameLookup::Rva(marketplaceConstructRva))) {
        REX::WARN("Creation Menu Overhaul: unexpected storefront constructor call");
    }
    if (ultrawide &&
        (std::memcmp(reinterpret_cast<const void*>(base + gameLookup::Rva(0x13C59D3)), "\x77\x15", 2) != 0 ||
            std::memcmp(reinterpret_cast<const void*>(base + gameLookup::Rva(0x2C14995)), "\x76\x49", 2) != 0)) {
        REX::WARN("Creation Menu Overhaul: unexpected storefront viewport branch");
    }

    // Match the plugin's trampoline so every hook group is checked. Code
    // writes into the non-executable mapping fail and are not counted.
    // Reserve it just below the mapping so branches stay within rel32 reach.
    void* trampoline = nullptr;
    for (auto address = base - 0x10000; !trampoline && address > base - 0x7FFF0000; address -= 0x10000) {
        trampoline = VirtualAlloc(reinterpret_cast<void*>(address), pluginTrampolineSize,
            MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    }
    if (!trampoline) {
        std::fprintf(stderr, "Could not reserve a trampoline near the image.\n");
        ++failures;
        FreeLibrary(image);
        return;
    }
    REL::GetTrampoline().set_trampoline(trampoline, pluginTrampolineSize);

    const float aspect = ultrawide ? 3440.0f / 1440.0f : standardAspect;
    const auto card = MakeCardMetrics(aspect, ultrawide);
    InstallMarketplaceDetailBounds(base, aspect, ultrawide);
    InstallMarketplaceResultsHeading(base);
    InstallCompactMarketplaceResultsGrid(base, card);
    InstallCompactMarketplaceBanner(base, card);
    InstallCompactMarketplaceHomeRows(base, ultrawide, card);
    InstallCompactMarketplaceLoadOrder(base, aspect);
    InstallMarketplaceArtworkDrawGuard(base);
    InstallCompactMarketplaceDialogs(base, ultrawide);
    InstallMarketplaceNoticeSkip(base);
    if (ultrawide) {
        InstallCompactMarketplaceCategoryList(base);
    }

    FreeLibrary(image);
    // The trampoline is left reserved: the singleton still refers to it.
}
}

// A function that changed, not just moved, has to fail the lookup.
void CheckRejectsChange(const wchar_t* path)
{
    const auto image = LoadLibraryExW(path, nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!image) {
        ++failures;
        return;
    }
    const auto base = reinterpret_cast<std::uintptr_t>(image) & ~std::uintptr_t{3};
    std::printf("== Changed code ==\n");
    for (const auto& unit : gameLookup::units) {
        auto* code = reinterpret_cast<std::byte*>(base + unit.rva);
        DWORD protection = 0;
        VirtualProtect(code, 1, PAGE_READWRITE, &protection);
        const auto original = *code;
        *code = std::byte{ 0x90 };
        std::string error;
        if (gameLookup::Initialize(base, error)) {
            std::printf("A change at 0x%X went unnoticed.\n", unit.rva);
            ++failures;
        }
        *code = original;
    }
    FreeLibrary(image);
}

int wmain(int argc, wchar_t** argv)
{
    if (argc != 2) {
        std::fprintf(stderr, "Usage: PatchCheck <path to Starfield.exe>\n");
        return 2;
    }
    auto console = std::make_shared<spdlog::sinks::stdout_sink_mt>();
    auto counter = std::make_shared<spdlog::sinks::callback_sink_mt>([](const spdlog::details::log_msg& message) {
        if (message.level >= spdlog::level::warn &&
            IsCompatibilityFailure({ message.payload.data(), message.payload.size() })) {
            ++failures;
        }
    });
    auto logger = std::make_shared<spdlog::logger>("PatchCheck", spdlog::sinks_init_list{ console, counter });
    logger->set_pattern("[%l] %v");
    spdlog::set_default_logger(logger);

    for (const bool move : { false, true }) {
        CheckMode(argv[1], false, move);
        CheckMode(argv[1], true, move);
    }
    CheckRejectsChange(argv[1]);
    std::printf("%s: %d incompatible site(s)\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
