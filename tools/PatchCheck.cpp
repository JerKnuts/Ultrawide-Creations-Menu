// Offline compatibility check. Maps Starfield.exe as a read-only image and
// runs the plugin's installers against it, reporting every site whose stock
// bytes differ. Use it after a game update before launching the game.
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

void CheckMode(const wchar_t* path, bool ultrawide)
{
    const auto image = LoadLibraryExW(path, nullptr, LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!image) {
        std::fprintf(stderr, "Could not map the game executable (%lu).\n", GetLastError());
        ++failures;
        return;
    }
    // Resource mappings set the low bits of the handle.
    const auto base = reinterpret_cast<std::uintptr_t>(image) & ~std::uintptr_t{3};
    std::printf("== %s ==\n", ultrawide ? "Ultrawide" : "Standard");
    if (!RelocateImage(base)) {
        ++failures;
        FreeLibrary(image);
        return;
    }

    // Entry hook and viewport branches are checked without being written.
    const auto* site = reinterpret_cast<const std::byte*>(base + 0x13C4EC0);
    if (ReadMarketplaceField<unsigned char>(site, 0) != 0xE8 ||
        0x13C4EC0 + 5 + ReadMarketplaceField<std::int32_t>(site, 1) != static_cast<std::intptr_t>(marketplaceConstructRva)) {
        REX::WARN("Creation Menu Overhaul: unexpected storefront constructor call");
    }
    if (ultrawide &&
        (std::memcmp(reinterpret_cast<const void*>(base + 0x13C59D3), "\x77\x15", 2) != 0 ||
            std::memcmp(reinterpret_cast<const void*>(base + 0x2C14995), "\x76\x49", 2) != 0)) {
        REX::WARN("Creation Menu Overhaul: unexpected storefront viewport branch");
    }

    // Match the plugin's trampoline so every hook group is checked. Code
    // writes into the non-executable mapping fail and are not counted.
    // Reserve it just below the mapping so branches stay within rel32 reach.
    constexpr std::size_t trampolineSize = 128;
    void* trampoline = nullptr;
    for (auto address = base - 0x10000; !trampoline && address > base - 0x7FFF0000; address -= 0x10000) {
        trampoline = VirtualAlloc(reinterpret_cast<void*>(address), trampolineSize,
            MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
    }
    if (!trampoline) {
        std::fprintf(stderr, "Could not reserve a trampoline near the image.\n");
        ++failures;
        FreeLibrary(image);
        return;
    }
    REL::GetTrampoline().set_trampoline(trampoline, trampolineSize);

    const float aspect = ultrawide ? 3440.0f / 1440.0f : standardAspect;
    InstallMarketplaceDetailBounds(base, aspect, ultrawide);
    InstallMarketplaceResultsHeading(base);
    InstallCompactMarketplaceResultsGrid(base);
    InstallCompactMarketplaceBanner(base);
    InstallCompactMarketplaceHomeRows(base, ultrawide);
    InstallCompactMarketplaceLoadOrder(base, aspect);
    InstallMarketplaceArtworkDrawGuard(base);
    InstallCompactMarketplaceDialogs(base, ultrawide);

    FreeLibrary(image);
    // The trampoline is left reserved: the singleton still refers to it.
}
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

    CheckMode(argv[1], false);
    CheckMode(argv[1], true);
    std::printf("%s: %d incompatible site(s)\n", failures ? "FAIL" : "OK", failures);
    return failures ? 1 : 0;
}
