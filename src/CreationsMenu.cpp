#include <SFSE/SFSE.h>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <Windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "GameLookup.h"

namespace {
constexpr REL::Version testedRuntime{ 1, 16, 244, 0 };

// Branch jumps, hook pointers, and the layout constants read by patched code.
constexpr std::size_t pluginTrampolineSize = 768;

using DetailsInputHandler = bool (*)(void*, std::uint8_t*);
DetailsInputHandler originalDetailsInput = nullptr;

using SetWidgetPosition = void (*)(void*, float, float);
float fullscreenArrowCenterY = 0.0f;
float fullscreenArrowLeftX = 0.0f;
float fullscreenArrowRightX = 0.0f;

void SetFullscreenArrowPosition(void* arrow, float x, float y)
{
    const auto* vtable = *reinterpret_cast<std::uintptr_t* const*>(arrow);
    reinterpret_cast<SetWidgetPosition>(vtable[7])(arrow, x, y);
}

void PositionFullscreenLeftArrow(void* arrow, float, float)
{
    SetFullscreenArrowPosition(arrow, fullscreenArrowLeftX, fullscreenArrowCenterY);
}

void PositionFullscreenRightArrow(void* arrow, float, float)
{
    SetFullscreenArrowPosition(arrow, fullscreenArrowRightX, fullscreenArrowCenterY);
}

bool HandleHorizontalDetailsInput(void* page, std::uint8_t* input)
{
    const auto* details = static_cast<const std::byte*>(page);
    std::uint32_t focus = 0;
    std::int32_t selection = 0;
    std::memcpy(&focus, details + 0xA0, sizeof(focus));
    std::memcpy(&selection, details + 0xF8, sizeof(selection));
    if (focus == 0) {
        constexpr auto left = 0x40;
        constexpr auto right = 0x54;
        constexpr auto up = 0x68;
        constexpr auto down = 0x7C;
        // At the first action, Up can still return focus to the gallery.
        // Left at that boundary stays on the action row.
        input[up] = selection > 0 ? input[left] : (input[left] || input[right] ? 0 : input[up]);
        input[down] = input[right];
        input[left] = 0;
        input[right] = 0;
    }
    return originalDetailsInput(page, input);
}

void UpdateMarketplaceBytes(std::uintptr_t base, std::uintptr_t rva, const void* stock,
    const void* value, std::size_t size, bool executable)
{
    auto* address = reinterpret_cast<void*>(base + rva);
    if (std::memcmp(address, stock, size) != 0) {
        REX::WARN("Creation Menu Overhaul: Marketplace polish skipped at RVA {:#x}: unexpected stock value", rva);
        return;
    }
    DWORD oldProtection = 0;
    if (!VirtualProtect(address, size, executable ? PAGE_EXECUTE_READWRITE : PAGE_READWRITE,
            &oldProtection)) {
        REX::WARN("Creation Menu Overhaul: Marketplace polish skipped at RVA {:#x}: protection change failed", rva);
        return;
    }
    std::memcpy(address, value, size);
    if (executable && !FlushInstructionCache(GetCurrentProcess(), address, size)) {
        REX::WARN("Creation Menu Overhaul: Marketplace polish at RVA {:#x}: cache flush failed", rva);
    }
    DWORD unused = 0;
    if (!VirtualProtect(address, size, oldProtection, &unused)) {
        REX::WARN("Creation Menu Overhaul: Marketplace polish at RVA {:#x}: protection restore failed", rva);
    }
}

template <class T>
void UpdateMarketplaceValue(std::uintptr_t base, std::uintptr_t rva, T stock, T value, bool executable)
{
    UpdateMarketplaceBytes(base, rva, &stock, &value, sizeof(T), executable);
}

using MarketplaceRect = std::array<float, 4>;

// RIP-relative displacement between two reference addresses, as they are now.
std::int32_t Displacement(std::uintptr_t next, std::uintptr_t target)
{
    return static_cast<std::int32_t>(gameLookup::Rva(target)) - static_cast<std::int32_t>(gameLookup::Rva(next));
}

// Collects the patches of one layout feature so they apply all or none.
// A partially applied group can leave layout, input, and scrolling out of
// sync, for example when another mod has already changed one of its sites.
class MarketplacePatchSet
{
public:
    MarketplacePatchSet(std::uintptr_t base, std::string_view name) :
        base_(base), name_(name)
    {}

    void Bytes(std::uintptr_t rva, const void* stock, const void* value, std::size_t size, bool executable)
    {
        Patch patch{ rva, std::vector<std::byte>(size), std::vector<std::byte>(size), executable };
        std::memcpy(patch.stock.data(), stock, size);
        std::memcpy(patch.value.data(), value, size);
        TranslateStock(rva, patch);
        patch.rva = gameLookup::Rva(rva);
        patches_.push_back(std::move(patch));
    }

    template <class T>
    void Value(std::uintptr_t rva, T stock, T value, bool executable)
    {
        Bytes(rva, &stock, &value, sizeof(T), executable);
    }

    // Retarget a RIP-relative operand from one constant to another.
    void Redirect(std::int32_t operand, std::int32_t stock, std::int32_t replacement)
    {
        RedirectTo(operand, stock, static_cast<std::int32_t>(gameLookup::Rva(replacement)));
    }

    // As above, to an address in the running game such as the trampoline.
    void RedirectTo(std::int32_t operand, std::int32_t stock, std::int32_t destination)
    {
        const auto next = static_cast<std::int32_t>(gameLookup::Rva(operand)) + 4;
        const auto current = static_cast<std::int32_t>(gameLookup::Rva(stock)) - next;
        Value(operand, current, destination - next, true);
    }

    // Point a RIP-relative operand at a value of our own.
    template <class T>
    void Constant(std::int32_t operand, std::int32_t stock, const T& value)
    {
        auto& trampoline = REL::GetTrampoline();
        if (trampoline.free_size() < sizeof(value)) {
            unavailable_ = true;
            return;
        }
        auto* storage = trampoline.allocate(sizeof(value));
        std::memcpy(storage, &value, sizeof(value));
        const auto distance = reinterpret_cast<std::intptr_t>(storage) - static_cast<std::intptr_t>(base_);
        constexpr std::intptr_t margin = 0x10000000;
        if (distance < INT32_MIN + margin || distance > INT32_MAX - margin) {
            unavailable_ = true;
            return;
        }
        RedirectTo(operand, stock, static_cast<std::int32_t>(distance));
    }

    // Replace an 8-byte "load xmm5 from a field" with a load of our own value.
    void LoadXmm5(std::uintptr_t rva, const std::array<unsigned char, 8>& stock, float value)
    {
        auto& trampoline = REL::GetTrampoline();
        if (trampoline.free_size() < sizeof(value)) {
            unavailable_ = true;
            return;
        }
        auto* storage = trampoline.allocate(sizeof(value));
        std::memcpy(storage, &value, sizeof(value));
        const auto distance = reinterpret_cast<std::intptr_t>(storage) -
            static_cast<std::intptr_t>(base_ + gameLookup::Rva(rva) + stock.size());
        if (distance < INT32_MIN || distance > INT32_MAX) {
            unavailable_ = true;
            return;
        }
        std::array<unsigned char, 8> load{ 0xC5, 0xFA, 0x10, 0x2D };
        const auto displacement = static_cast<std::int32_t>(distance);
        std::memcpy(load.data() + 4, &displacement, sizeof(displacement));
        Value(rva, stock, load, true);
    }

    // Turn a field offset, already behind a new opcode, into a constant load.
    void ReplaceField(std::uintptr_t operand, std::int32_t field, float value)
    {
        auto& trampoline = REL::GetTrampoline();
        if (trampoline.free_size() < sizeof(value)) {
            unavailable_ = true;
            return;
        }
        auto* storage = trampoline.allocate(sizeof(value));
        std::memcpy(storage, &value, sizeof(value));
        const auto distance = reinterpret_cast<std::intptr_t>(storage) -
            static_cast<std::intptr_t>(base_ + gameLookup::Rva(operand) + sizeof(field));
        if (distance < INT32_MIN || distance > INT32_MAX) {
            unavailable_ = true;
            return;
        }
        Value(operand, field, static_cast<std::int32_t>(distance), true);
    }

    bool Apply() const
    {
        if (unavailable_) {
            REX::WARN("Creation Menu Overhaul: {} skipped: layout constants are out of range", name_);
            return false;
        }
        // Overlapping sites would fail their stock check after the first write.
        for (std::size_t i = 0; i < patches_.size(); ++i) {
            for (std::size_t j = i + 1; j < patches_.size(); ++j) {
                const auto& a = patches_[i];
                const auto& b = patches_[j];
                if (a.rva < b.rva + b.stock.size() && b.rva < a.rva + a.stock.size()) {
                    REX::WARN("Creation Menu Overhaul: {} skipped: overlapping patches at RVA {:#x}", name_, b.rva);
                    return false;
                }
            }
        }
        for (const auto& patch : patches_) {
            if (std::memcmp(reinterpret_cast<const void*>(base_ + patch.rva),
                    patch.stock.data(), patch.stock.size()) != 0) {
                REX::WARN("Creation Menu Overhaul: {} skipped: unexpected bytes at RVA {:#x}", name_, patch.rva);
                return false;
            }
        }
        for (const auto& patch : patches_) {
            UpdateMarketplaceBytes(base_, patch.rva, patch.stock.data(), patch.value.data(),
                patch.value.size(), patch.executable);
        }
        return true;
    }

private:
    struct Patch;

    // Stock bytes are written as in the reference build. Take the addresses
    // inside them from the running game, which the lookup has already verified.
    void TranslateStock(std::uintptr_t rva, Patch& patch) const
    {
        const auto* unit = gameLookup::UnitAt(static_cast<std::uint32_t>(rva));
        if (!unit) {
            return;
        }
        for (std::uint32_t i = 0; i < unit->fieldCount; ++i) {
            const auto at = unit->rva + gameLookup::fields[unit->firstField + i].offset;
            if (at >= rva && at + 4 <= rva + patch.stock.size()) {
                std::memcpy(patch.stock.data() + (at - rva),
                    reinterpret_cast<const void*>(base_ + gameLookup::Rva(at)), 4);
            }
        }
    }

    struct Patch
    {
        std::uintptr_t rva;
        std::vector<std::byte> stock;
        std::vector<std::byte> value;
        bool executable;
    };

    std::uintptr_t base_;
    std::string_view name_;
    std::vector<Patch> patches_;
    bool unavailable_ = false;
};

// Cards are designed for the 16:9 screen, where the storefront is 2160 logical
// units tall. A wider screen scales the storefront by its width, which enlarges
// everything, so Ultrawide shrinks the cards to keep the same size and shape on
// screen and fits more of them across.
constexpr float marketplaceHomeCardWidth = 468.0f;
constexpr float marketplaceCardArtHeight = 230.0f;
constexpr float marketplaceCardFooterHeight = 175.0f;
constexpr float marketplaceRowSpan = 3500.0f;  // Seven 500-unit slots at 16:9

struct CardMetrics
{
    int perRow;       // Tiles across a Home row, and columns in results
    float pitch;      // Horizontal distance between card centers
    float scale;      // Logical size relative to the 16:9 card
    float width;
    float artHeight;
    float height;     // Artwork plus footer
};

CardMetrics MakeCardMetrics(float aspect, bool ultrawide)
{
    CardMetrics card{};
    card.scale = ultrawide ? (16.0f / 9.0f) / aspect : 1.0f;
    // More than ten tiles would leave the hidden neighbor of a row on screen.
    card.perRow = std::clamp(static_cast<int>(7.0f / card.scale), 7, 10);
    card.pitch = marketplaceRowSpan / static_cast<float>(card.perRow);
    card.width = marketplaceHomeCardWidth * card.scale;
    card.artHeight = marketplaceCardArtHeight * card.scale;
    card.height = (marketplaceCardArtHeight + marketplaceCardFooterHeight) * card.scale;
    return card;
}

void InstallFullscreenGalleryArrows(std::uintptr_t base)
{
    // Redirect both arrow placement calls together. Each 14-byte site is
    // cleared and receives a 5-byte call, which uses a 14-byte trampoline jump.
    constexpr std::array<unsigned char, 14> leftArrowPosition{
        0x48, 0x8B, 0x01, 0xC5, 0xCA, 0x58, 0x0D, 0x7D, 0xAD, 0x29, 0x02, 0xFF, 0x50, 0x38
    };
    constexpr std::array<unsigned char, 14> rightArrowPosition{
        0x48, 0x8B, 0x01, 0xC5, 0xCA, 0x58, 0x0D, 0xD2, 0xB0, 0x29, 0x02, 0xFF, 0x50, 0x38
    };
    std::array<unsigned char, 14> arrowHook{};
    arrowHook.fill(0x90);
    constexpr std::uintptr_t leftArrowPositionRva = 0x2C69E6C;
    constexpr std::uintptr_t rightArrowPositionRva = 0x2C69E8F;
    constexpr std::size_t trampolineJumpSize = 14;
    auto& trampoline = REL::GetTrampoline();
    if (trampoline.free_size() < 2 * trampolineJumpSize) {
        REX::WARN("Creation Menu Overhaul: fullscreen arrow alignment unavailable");
        return;
    }
    MarketplacePatchSet arrows{ base, "Fullscreen gallery arrows" };
    arrows.Value(leftArrowPositionRva, leftArrowPosition, arrowHook, true);
    arrows.Value(rightArrowPositionRva, rightArrowPosition, arrowHook, true);
    if (!arrows.Apply()) {
        return;
    }
    trampoline.write_call<5>(base + gameLookup::Rva(leftArrowPositionRva), &PositionFullscreenLeftArrow);
    trampoline.write_call<5>(base + gameLookup::Rva(rightArrowPositionRva), &PositionFullscreenRightArrow);
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<const void*>(base + gameLookup::Rva(leftArrowPositionRva)), arrowHook.size());
    FlushInstructionCache(GetCurrentProcess(), reinterpret_cast<const void*>(base + gameLookup::Rva(rightArrowPositionRva)), arrowHook.size());
}

void InstallPreviewGalleryArrows(std::uintptr_t base, float previewLeft, float previewWidth)
{
    // The arrow positions are their centers. Keep them inside the preview, or
    // the same distance outside both sides when the stock left arrow already is.
    constexpr float arrowInset = 48.0f;
    const float leftX = (std::min)(arrowInset, previewLeft + arrowInset);
    const float rightX = 2.0f * previewLeft + previewWidth - leftX;

    // The code loads each X from a nearby constant, so hold ours in the trampoline.
    constexpr std::size_t positionsSize = 2 * sizeof(float);
    auto& trampoline = REL::GetTrampoline();
    if (trampoline.free_size() < positionsSize) {
        REX::WARN("Creation Menu Overhaul: preview arrow alignment unavailable");
        return;
    }
    auto* positions = static_cast<float*>(trampoline.allocate(positionsSize));
    positions[0] = leftX;
    positions[1] = rightX;
    const auto distance = reinterpret_cast<std::intptr_t>(positions) - static_cast<std::intptr_t>(base);
    constexpr std::intptr_t margin = 0x10000000;
    if (distance < INT32_MIN + margin || distance > INT32_MAX - margin) {
        REX::WARN("Creation Menu Overhaul: preview arrow positions are out of range");
        return;
    }
    const auto positionsRva = static_cast<std::int32_t>(distance);

    MarketplacePatchSet arrows{ base, "Preview gallery arrows" };
    arrows.RedirectTo(0x2C6A264, 0x4F04BF4, positionsRva);  // Left X 48
    arrows.RedirectTo(0x2C6A281, 0x4F04EFC, positionsRva + static_cast<std::int32_t>(sizeof(float)));  // Right X 2000
    // The gallery clips its arrows to its own box, which is narrower than the
    // preview. Give them the full-viewport clip that fullscreen mode uses.
    using Load = std::array<unsigned char, 7>;
    constexpr Load galleryClip{ 0x48, 0x8B, 0x93, 0xD8, 0x00, 0x00, 0x00 };
    const auto loadViewportClip = [](std::uintptr_t next) {
        Load load{ 0x48, 0x8D, 0x15 };
        const auto displacement = Displacement(next, 0x592F9A8);
        std::memcpy(load.data() + 3, &displacement, sizeof(displacement));
        return load;
    };
    arrows.Value(0x2C69CE9, galleryClip, loadViewportClip(0x2C69CF0), true);
    arrows.Value(0x2C69CF6, galleryClip, loadViewportClip(0x2C69CFD), true);
    arrows.Apply();
}

void InstallMarketplaceDetailBounds(std::uintptr_t base, float aspect, bool ultrawide)
{
    const float logicalHeight = 3840.0f / aspect;
    // The bottom command bar occupies the last part of the viewport.
    const float shift = std::clamp(1973.0f + 96.0f - logicalHeight, 0.0f, 600.0f);
    // Standard has room for the same compact controls without a vertical shift.

    constexpr std::uintptr_t actionOrientationRva = 0x2C3921D;
    constexpr std::uintptr_t actionWidgetWidthRva = 0x4F05FD8;
    constexpr std::uint32_t stockOrientation = 2;
    constexpr float stockActionWidgetWidth = 1020.0f;

    constexpr float actionRowHeight = 116.0f;
    constexpr float galleryWidth = 2048.0f;
    constexpr float thumbnailInset = galleryWidth * 0.05f;
    constexpr float thumbnailLift = 14.0f;
    constexpr float previewTrim = 34.0f;
    constexpr float fullscreenVerticalInset = 168.0f;
    constexpr float actionWidgetWidth = 460.0f;
    constexpr float actionGap = 28.0f;
    constexpr float actionSlotWidth = actionWidgetWidth + actionGap;
    constexpr float actionListWidth = 5.0f * actionSlotWidth;
    constexpr float visibleActionWidth = 3.0f * actionSlotWidth + actionWidgetWidth;
    static_assert(visibleActionWidth <= galleryWidth);
    constexpr float actionLeft = 100.0f + (galleryWidth - visibleActionWidth) / 2.0f;
    constexpr float capacityLeft = actionLeft + actionListWidth + 40.0f;
    const float galleryShift = (std::max)(0.0f, shift - (400.0f - actionRowHeight));
    const float previewHeight = 1152.0f - galleryShift - previewTrim;
    const float previewWidth = previewHeight * 16.0f / 9.0f;
    const float previewLeft = (galleryWidth - previewWidth) / 2.0f - thumbnailInset;
    const float fullscreenHeight = (std::min)(1823.0f, logicalHeight - 2.0f * fullscreenVerticalInset);
    const float fullscreenWidth = fullscreenHeight * 16.0f / 9.0f;

    MarketplacePatchSet details{ base, "Marketplace details" };
    using Rect = std::array<float, 4>;
    details.Value(0x4F06380, Rect{ 0, 0, 2048, 1152 },
        Rect{ previewLeft, 0, previewLeft + previewWidth, previewHeight }, false);
    details.Value(0x4F06420, Rect{ 2170, 180, 3740, 1758 }, Rect{ 2170, 180, 3740, 1758 - shift }, false);
    details.Value(0x4F06450, Rect{ 0, 0, 3240, 1823 }, Rect{ 0, 0, fullscreenWidth, fullscreenHeight }, false);
    details.Value(0x4F06470, Rect{ 2170, 1780, 3740, 1845 }, Rect{ 2170, 1780 - shift, 3740, 1845 - shift }, false);
    // Standard has room for the storage-capacity widget under the action row.
    // Ultrawide keeps it on the right, after the fifth action that installed
    // items can expose, so its bar and labels do not overlap that row.
    const float capacityTop = 1573 - galleryShift + actionRowHeight + 36.0f;
    details.Value(0x4F064C0, Rect{ 2170, 1850, 3740, 1921 },
        ultrawide ? Rect{ capacityLeft, 1850 - shift, 3740, 1921 - shift } :
                    Rect{ actionLeft, capacityTop, actionLeft + visibleActionWidth, capacityTop + 71.0f },
        false);
    details.Value(0x4F064D0, Rect{ 100, 1573, 1120, 1973 },
        Rect{ actionLeft, 1573 - galleryShift, actionLeft + actionListWidth, 1573 - galleryShift + actionRowHeight }, false);

    // Inset the thumbnail strip and its scissor rectangle within the gallery.
    constexpr float galleryBottom = 1544.0f;
    constexpr float stockLeft = 100.0f;
    constexpr float stockRight = stockLeft + galleryWidth;
    const float newGalleryLeft = stockLeft + thumbnailInset;
    const float newGalleryRight = stockRight - thumbnailInset;
    const float newGalleryBottom = galleryBottom - galleryShift - thumbnailLift;
    details.Value(0x2C68B44, stockLeft, newGalleryLeft, true);
    details.Value(0x2C68B58, stockRight, newGalleryRight, true);
    details.Value(0x2C68B62, galleryBottom, newGalleryBottom, true);
    details.Value(0x2C68B81, stockLeft, newGalleryLeft, true);
    details.Value(0x2C68B6E,
        std::array<unsigned char, 8>{ 0xC5, 0xFA, 0x10, 0x0D, 0x96, 0xC3, 0x29, 0x02 },
        std::array<unsigned char, 8>{ 0xC5, 0xFA, 0x10, 0x8B, 0xE8, 0x00, 0x00, 0x00 }, true);
    // Position the track using the saved compact gallery bottom, while
    // retaining the constructor's vertical bounds for thumbnail clipping.
    details.Value(0x2C68D2B,
        std::array<unsigned char, 18>{
            0xC5, 0xFA, 0x10, 0x4B, 0x2C, 0xC5, 0xF2, 0x5C, 0x43, 0x24,
            0xC5, 0xFA, 0x58, 0x35, 0x7B, 0xBC, 0x29, 0x02 },
        std::array<unsigned char, 18>{
            0xC5, 0xFA, 0x10, 0x8B, 0xEC, 0x00, 0x00, 0x00,
            0xC5, 0xF2, 0x5C, 0x43, 0x24, 0xC5, 0xF8, 0x28, 0xF0, 0x90 }, true);

    // The fullscreen gallery uses the current viewport width for horizontal
    // centering, but retains a 2160-high coordinate space vertically. Keep
    // the stock vertical anchor so the shorter image starts below the header.
    details.Value(0x4F04EE8, 1620.0f, fullscreenWidth / 2.0f, false);
    details.Value(0x4F04F6C, 3192.0f, fullscreenWidth - 48.0f, false);
    // This rectangle is used only by the detail-action constructors. Match
    // their initial child widths to the horizontal list's smaller slots.
    details.Value(actionWidgetWidthRva, stockActionWidgetWidth, actionWidgetWidth, false);
    // The download-progress control keeps a separate maximum fill width from
    // its compacted action rectangle. Without updating it, the animated fill
    // retains the stock 1020px width and draws behind the adjacent buttons.
    details.Value(0x2C3A263, stockActionWidgetWidth, actionWidgetWidth, true);
    details.Value(actionOrientationRva, stockOrientation, std::uint32_t{1}, true);
    constexpr std::uintptr_t detailsInputSlot = 0x4EFCBB8;
    originalDetailsInput = reinterpret_cast<DetailsInputHandler>(base + gameLookup::Rva(0x2C3F6B0));
    details.Value(detailsInputSlot, originalDetailsInput, &HandleHorizontalDetailsInput, false);
    // The action labels use explicit font sizes in the detail constructor.
    // Keep the compact labels so the download size and ownership text can share a slot.
    for (const auto rva : { 0x2C38F72, 0x2C38F90, 0x2C38FAE, 0x2C39426 }) {
        details.Value(rva, std::uint8_t{48}, std::uint8_t{28}, true);
    }
    details.Value(0x2C38FC6, std::uint8_t{49}, std::uint8_t{26}, true);
    details.Value(0x2C38FCC, std::uint8_t{40}, std::uint8_t{24}, true);
    // The sale badge sits before the credit icon and prices in the Purchase
    // button's inner layout. Its stock 420px reservation pushes them out of
    // the compact button, even when the badge itself is hidden.
    constexpr float saleBadgeWidth = 112.0f;
    details.Value(0x4F04DE4, 420.0f, saleBadgeWidth, false);
    details.Value(0x4F05F58, 420.0f, saleBadgeWidth, false);
    details.Value(0x4F05F98, 420.0f, saleBadgeWidth, false);
    details.Value(0x2C435E7, 40.0f, 26.0f, true);
    details.Value(0x2C66BFD, 40.0f, 34.0f, true);
    details.Value(0x4F0421C, 0.24725276f, 0.185f, false);
    // The detail panel creates each tag label separately from its text body.
    details.Value(0x2C676E6, 45.0f, 35.0f, true);
    // Description body text. The taller Standard panel has room for larger text.
    details.Value(0x2C66854, std::uint32_t{47}, std::uint32_t{ultrawide ? 35u : 44u}, true);

    // Use the same paragraph gap when building, measuring, and positioning
    // the rich text so the description and its scroll range stay in sync.
    constexpr std::int32_t stockParagraphGap = 0x4F04BE0;  // 40 logical pixels
    constexpr std::int32_t compactParagraphGap = 0x4F04B1C;  // 20 logical pixels
    for (const auto operand : { 0x2C740BF, 0x2C748B0, 0x2C749A0 }) {
        details.Redirect(operand, stockParagraphGap, compactParagraphGap);
    }

    // Both normal gallery arrow positions load this same vertical midpoint.
    details.Value(0x4F04E1C, 576.0f, previewHeight / 2.0f, false);

    if (!details.Apply()) {
        return;
    }
    REX::INFO("Creation Menu Overhaul: Marketplace details: logical height {:.1f}, detail bounds reduced by {:.1f}", logicalHeight, shift);

    fullscreenArrowCenterY = fullscreenVerticalInset + fullscreenHeight / 2.0f;
    fullscreenArrowLeftX = (3840.0f - fullscreenWidth) / 2.0f - 64.0f;
    fullscreenArrowRightX = (3840.0f + fullscreenWidth) / 2.0f + 64.0f;
    InstallFullscreenGalleryArrows(base);
    InstallPreviewGalleryArrows(base, previewLeft, previewWidth);
}

void InstallMarketplaceResultsHeading(std::uintptr_t base)
{
    // SearchResultsPage adds 450 logical pixels to both heading bounds
    // when the results fit on one row. In the wide layout that puts the
    // heading behind the cards. Use the same 20px inset as the two-row case.
    constexpr std::uintptr_t singleRowHeadingRva = 0x2C46B38;
    constexpr std::array<unsigned char, 16> stock{
        0xC5, 0x3A, 0x58, 0x05, 0xB8, 0xE2, 0x2B, 0x02,
        0xC5, 0x32, 0x58, 0x0D, 0xB0, 0xE2, 0x2B, 0x02
    };
    std::array<unsigned char, 16> compact{
        0xC5, 0x3A, 0x58, 0x05, 0x00, 0x00, 0x00, 0x00,
        0xC5, 0x32, 0x58, 0x0D, 0x00, 0x00, 0x00, 0x00
    };
    const auto first = Displacement(0x2C46B40, 0x4F04B1C);
    const auto second = Displacement(0x2C46B48, 0x4F04B1C);
    std::memcpy(compact.data() + 4, &first, sizeof(first));
    std::memcpy(compact.data() + 12, &second, sizeof(second));
    MarketplacePatchSet heading{ base, "Single row heading" };
    heading.Value(singleRowHeadingRva, stock, compact, true);
    heading.Apply();
}

void InstallCompactMarketplaceResultsGrid(std::uintptr_t base, const CardMetrics& card)
{
    using namespace std::literals;
    struct GridPatch
    {
        std::uintptr_t rva;
        std::string_view stock;
        std::string_view replacement;
    };
    // The native grid inlines its five-column arithmetic. Use the chosen column
    // count consistently for layout, scrolling, input, and selection
    // restoration. The replacements below are written for seven columns and
    // adjusted afterwards. Rounding up 2^N / columns divides these small
    // non-negative counts exactly without the shift that follows each stock
    // divide by five.
    constexpr std::array patches{
        GridPatch{ 0x2C46AC5, "\xCD\xCC\xCC\xCC\xCC\xCC\xCC\xCC"sv,
            "\x93\x24\x49\x92\x24\x49\x92\x24"sv }, // Heading row count: divide by 7
        GridPatch{ 0x2C46AD4, "\x48\xF7\xE1\x48\xC1\xEA\x02"sv,
            "\x48\xF7\xE1\x0F\x1F\x40\x00"sv },
        GridPatch{ 0x2C471CE, "\xCD\xCC\xCC\xCC\xCC\xCC\xCC\xCC"sv,
            "\x93\x24\x49\x92\x24\x49\x92\x24"sv }, // Mouse-wheel scroll limit
        GridPatch{ 0x2C4720D, "\x48\xF7\xE1\x48\xC1\xEA\x02"sv,
            "\x48\xF7\xE1\x0F\x1F\x40\x00"sv },
        GridPatch{ 0x2C4763C, "\xCD\xCC\xCC\xCC\xCC\xCC\xCC\xCC"sv,
            "\x93\x24\x49\x92\x24\x49\x92\x24"sv }, // Layout row count
        GridPatch{ 0x2C47666, "\x48\xF7\xE2\x48\xC1\xEA\x02"sv,
            "\x48\xF7\xE2\x0F\x1F\x40\x00"sv },
        GridPatch{ 0x2C47CB9, "\xCD\xCC\xCC\xCC\xCC\xCC\xCC\xCC"sv,
            "\x93\x24\x49\x92\x24\x49\x92\x24"sv }, // Focus scroll limit
        GridPatch{ 0x2C47CCC, "\x48\xF7\xE1\xC5\xF8\x57\xC0\x48\xC1\xEA\x02"sv,
            "\x48\xF7\xE1\xC5\xF8\x57\xC0\x0F\x1F\x40\x00"sv },
        GridPatch{ 0x2C4778E, "\x67\x66\x66\x66"sv,
            "\x25\x49\x92\x24"sv }, // Visible card index / 7
        GridPatch{ 0x2C47798, "\x41\xD1\xFD"sv,
            "\x0F\x1F\x00"sv },
        GridPatch{ 0x2C47860, "\x42\x8D\x04\xAD\x00\x00\x00\x00\x41\x03\xC5"sv,
            "\x41\x6B\xC5\x07"sv }, // First index of the visible row
        GridPatch{ 0x2C46DE1, "\x44\x8D\x04\x80"sv,
            "\x44\x6B\xC0\x07"sv }, // Up
        GridPatch{ 0x2C46E42, "\x43\x8D\x0C\x86\x41\x03\xC8"sv,
            "\x41\x6B\xC8\x07\x41\x03\xCE"sv }, // Down candidate
        GridPatch{ 0x2C46E5D, "\x67\x66\x66\x66"sv,
            "\x25\x49\x92\x24"sv }, // Down row clamp
        GridPatch{ 0x2C46E64, "\xD1\xFA"sv,
            "\x66\x90"sv },
        GridPatch{ 0x2C46E72, "\x8D\x04\x92"sv,
            "\x6B\xC2\x07"sv }, // Down partial row
        GridPatch{ 0x2C46E99, "\x43\x8D\x04\x83\x45\x89\x82\x90\x00\x00\x00\x44\x03\xC0\x45\x89\x9A\x8C\x00\x00\x00"sv,
            "\x45\x89\x82\x90\x00\x00\x00\x45\x89\x9A\x8C\x00\x00\x00\x45\x6B\xC0\x07\x45\x03\xC3"sv }, // Down selected index
        GridPatch{ 0x2C46F03, "\x43\x8D\x04\x81\x44\x03\xC0"sv,
            "\x45\x6B\xC0\x07\x45\x03\xC1"sv }, // Left from input handler
        GridPatch{ 0x2C474E6, "\x43\x8D\x04\x81\x44\x03\xC0"sv,
            "\x45\x6B\xC0\x07\x45\x03\xC1"sv }, // Left from navigation action
        GridPatch{ 0x2C47506, "\x67\x66\x66\x66"sv,
            "\x25\x49\x92\x24"sv }, // Right row clamp
        GridPatch{ 0x2C47532, "\xD1\xFA"sv,
            "\x66\x90"sv },
        GridPatch{ 0x2C47543, "\x04"sv,
            "\x06"sv }, // Right edge comparison
        GridPatch{ 0x2C47548, "\x04\x00\x00\x00"sv,
            "\x06\x00\x00\x00"sv }, // Right edge clamp
        GridPatch{ 0x2C4754E, "\x8D\x04\x92"sv,
            "\x6B\xC2\x07"sv }, // Right partial row
        GridPatch{ 0x2C47572, "\x47\x8D\x04\x90\x45\x03\xC2"sv,
            "\x41\x6B\xC2\x07\x44\x03\xC0"sv }, // Right selected index
        GridPatch{ 0x2C47E22, "\x67\x66\x66\x66"sv,
            "\x25\x49\x92\x24"sv }, // Selected index / 7
        GridPatch{ 0x2C47E28, "\xD1\xFA"sv,
            "\x66\x90"sv },
        GridPatch{ 0x2C47E37, "\x8D\x04\x92"sv,
            "\x6B\xC2\x07"sv }, // Selected column remainder
    };
    MarketplacePatchSet grid{ base, "Seven-column results" };
    const auto columns = static_cast<std::uint8_t>(card.perRow);
    const std::uint64_t magic64 = UINT64_MAX / columns + 1;
    const std::uint32_t magic32 = UINT32_MAX / columns + 1;
    for (const auto& patch : patches) {
        std::array<unsigned char, 23> replacement;
        replacement.fill(0x90);
        std::memcpy(replacement.data(), patch.replacement.data(), patch.replacement.size());
        if (patch.replacement == "\x93\x24\x49\x92\x24\x49\x92\x24"sv) {
            std::memcpy(replacement.data(), &magic64, sizeof(magic64));
        } else if (patch.replacement == "\x25\x49\x92\x24"sv) {
            std::memcpy(replacement.data(), &magic32, sizeof(magic32));
        } else if (patch.rva == 0x2C47543 || patch.rva == 0x2C47548) {
            replacement[0] = static_cast<unsigned char>(columns - 1);  // Last column
        } else {
            // imul by the column count: 6B /r imm8.
            for (std::size_t i = 0; i + 2 < patch.replacement.size(); ++i) {
                if (replacement[i] == 0x6B && replacement[i + 2] == 0x07) {
                    replacement[i + 2] = columns;
                }
            }
        }
        grid.Bytes(patch.rva, patch.stock.data(), replacement.data(), patch.stock.size(), true);
    }

    // Match Home's pitch, which leaves 32 units between seven cards. The row of
    // columns leaves 170 units on each side.
    grid.Value(0x2C44F3B, 632.0f, 440.0f * card.scale, true);
    grid.Value(0x2C44F46, 730.0f, card.pitch, true);
    grid.Redirect(0x2C476FE, 0x4F04CB8, 0x4F04D40); // Origin 100 -> 170
    // Cards hang from their centers. Ultrawide starts its first row at 370.
    const float gridTop = card.scale < 1.0f ? 370.0f + card.height / 2.0f : 560.0f;
    grid.Constant(0x2C476D4, 0x4F04E28, gridTop); // Long grid top
    grid.Apply();
}

constexpr float marketplaceBannerWidth = 2768.0f;
// Ultrawide card tops sit this far above the row origin.
constexpr float ultrawideHomeCardRise = 120.0f;
constexpr float standardHomeHeadingInset = 101.0f;

// Ultrawide rows sit a little closer to leave room for its taller banner.
constexpr float HomeRowPitch(float scale)
{
    return 512.0f * scale - (scale < 1.0f ? 20.0f : 0.0f);
}

// The entry notice covers the store while it loads. Skip it: on its first
// update, jump past the drawing and waiting to the step that closes it and
// shows Home. The store's artwork then fills in as it arrives.
void InstallMarketplaceNoticeSkip(std::uintptr_t base)
{
    MarketplacePatchSet notice{ base, "Entry notice skip" };
    notice.Value(0x2C31E1A,
        std::array<unsigned char, 8>{ 0xC5, 0xFA, 0x10, 0x05, 0xC6, 0x26, 0x2D, 0x02 },
        std::array<unsigned char, 8>{ 0xE9, 0xA0, 0x01, 0x00, 0x00, 0x0F, 0x1F, 0x00 }, true);
    notice.Apply();
}

void InstallCompactMarketplaceCategoryList(std::uintptr_t base)
{
    MarketplacePatchSet list{ base, "Compact category list" };
    list.Value(0x2C2D391, 105.0f, 72.0f, true);  // Entry spacing
    list.Constant(0x2C2D84D, 0x4F05FF0, MarketplaceRect{ 0.0f, 0.0f, 915.0f, 66.0f });
    // The font size compared first, then the size written.
    list.Constant(0x2C2D866, 0x4F04C04, 40.0f);
    list.Value(0x2C2D892, 52.0f, 40.0f, true);
    list.Apply();
}

void InstallCompactMarketplaceBanner(std::uintptr_t base, const CardMetrics& card)
{
    MarketplacePatchSet banner{ base, "Compact Home banner" };
    // Ultrawide shrinks the banner along with the cards.
    const float scale = card.scale;
    const float width = marketplaceBannerWidth * scale;
    const float left = (3840.0f - width) / 2.0f;
    // Keep the centered banner width in sync with its native overlay offsets.
    banner.Value(0x2C53854, 3640.0f, width, true);

    // The banner draws its lower shadow separately from the artwork and overlays.
    banner.Value(0x2C551C6, std::array<unsigned char, 3>{ 0xFF, 0x50, 0x10 },
        std::array<unsigned char, 3>{ 0x0F, 0x1F, 0x00 }, true);

    // Move the overlays up with the bottom edge.
    constexpr float stockHeight = 900.0f;
    const float compactHeight = 410.0f * scale;
    // Ultrawide art is taller than that. It grows downward, because the page
    // fades out anything above the stock top edge. Tags and dots follow it.
    const float bannerHeight = compactHeight + (scale < 1.0f ? 60.0f : 0.0f);
    banner.Value(0x2C5385E, stockHeight, bannerHeight, true);
    // Home places the first card row one row pitch plus this extent below the
    // banner origin. Ultrawide keeps the first heading just under the banner.
    const float extent = scale < 1.0f ? 85.0f + bannerHeight - HomeRowPitch(scale) : 63.0f;
    banner.Value(0x2C62616, 310.0f, extent, true);
    // The banner hangs from its center. Hold its top edge in place.
    const float center = bannerHeight / 2.0f - 100.0f;
    banner.Value(0x2C6260A, 350.0f, center, true);

    // The banner row and both arrows take clicks over the stock 900 px height,
    // which covers the first card row. The height is this value plus 100, which
    // ends the area at the bottom of the compact banner.
    banner.Constant(0x2C6262B, 0x4F04E64, bannerHeight);

    // The two arrow icons share a local Y coordinate inside their hit areas.
    // Use half the hit area height so they stay on the banner's centerline.
    banner.Value(0x2C62B6B, std::array<unsigned char, 4>{ 0xC5, 0xF2, 0x58, 0xD5 },
        std::array<unsigned char, 4>{ 0xC5, 0xF8, 0x28, 0xD1 }, true); // xmm2 = height
    banner.Value(0x2C62B96,
        std::array<unsigned char, 8>{ 0xC5, 0x7A, 0x58, 0x05, 0x42, 0x20, 0x2A, 0x02 },
        std::array<unsigned char, 8>{ 0xC5, 0x78, 0x28, 0xC3, 0x0F, 0x1F, 0x40, 0x00 }, true); // xmm8 = height / 2
    // Move the arrow hit areas and their children together. The right X is
    // mirror of the left, so the arrows sit equally far from the centered banner.
    // The icons draw 79 below this offset; Ultrawide centers them on the art.
    banner.LoadXmm5(0x2C62B54, { 0xC5, 0xFA, 0x10, 0xAB, 0xA4, 0x00, 0x00, 0x00 },
        scale < 1.0f ? center - 79.0f : 25.0f);
    const float leftArrow = left - 86.0f;
    banner.Constant(0x2C62B7B, 0x4F04BF8, leftArrow); // Left arrow center
    std::array<unsigned char, 12> rightArrowLoad{ 0xB8, 0x00, 0x00, 0x00, 0x00, 0x66, 0x0F, 0x6E, 0xC8, 0x0F, 0x28, 0xD6 };
    const float rightArrow = 3840.0f - leftArrow;
    std::memcpy(rightArrowLoad.data() + 1, &rightArrow, sizeof(rightArrow));
    banner.Value(0x2C62BDF,
        std::array<unsigned char, 12>{ 0xC5, 0xFA, 0x10, 0x0D, 0xAD, 0x23, 0x2A, 0x02, 0xC5, 0xF8, 0x28, 0xD6 },
        rightArrowLoad, true); // Right arrow center

    // Account for the narrower banner in the lower overlay positions.
    banner.Constant(0x2C54EAC, 0x4F04CA4, left - 36.0f); // Tag left offset
    banner.Constant(0x2C631F1, 0x4F04C40, left - 66.0f); // Diamond right anchor

    // The native loading sprite has horizontal padding. Give its ring a
    // 340x200 destination so it looks round and stays inside the banner.
    banner.Constant(0x2C5487F, 0x4F04D8C, 100.0f * scale); // Loading Y half-size
    banner.Constant(0x2C5494D, 0x4F04DE8, 170.0f * scale); // Loading X half-size
    banner.Constant(0x2C54A3F, 0x4F04E68, 340.0f * scale); // Loading width
    banner.Constant(0x2C54A47, 0x4F04E04, 200.0f * scale); // Loading height

    const float titleRight = 2700.0f * scale;
    banner.Value(0x4F062E0, std::array{ 75.0f, 470.0f, 3675.0f, 750.0f },
        std::array{ 75.0f * scale, 0.0f, titleRight, 263.0f * scale }, false);
    banner.Value(0x4F062F0, std::array{ 75.0f, 600.0f, 3675.0f, 750.0f },
        std::array{ 75.0f * scale, 115.0f * scale, titleRight, 263.0f * scale }, false);

    struct BannerOffset
    {
        std::int32_t operand;
        std::int32_t stock;
        float compact;  // At 16:9
    };
    constexpr std::array bannerOffsets{
        BannerOffset{ 0x2C539D8, 0x4F04E20, 115.0f },  // 600 -> 115
        BannerOffset{ 0x2C53ABC, 0x4F04DFC, 0.0f },  // 470 -> 0
        BannerOffset{ 0x2C53B09, 0x4F04E4C, 263.0f },  // 750 -> 263
        BannerOffset{ 0x2C53B77, 0x4F04E50, 263.0f },
        BannerOffset{ 0x2C53BE5, 0x4F04E54, 263.0f },
        BannerOffset{ 0x2C53CFF, 0x4F04E44, 263.0f },
        BannerOffset{ 0x2C53D65, 0x4F04E40, 263.0f },
        BannerOffset{ 0x2C53AFB, 0x4F04F8C, 2700.0f },  // Title right edge
        BannerOffset{ 0x2C53B69, 0x4F04F88, 2700.0f },
        BannerOffset{ 0x2C53BD7, 0x4F04F84, 2700.0f },
        BannerOffset{ 0x2C53C3D, 0x4F04F80, 2700.0f },
        BannerOffset{ 0x2C53C9B, 0x4F04F7C, 2700.0f },
    };
    for (const auto& offset : bannerOffsets) {
        banner.Constant(offset.operand, offset.stock, offset.compact * scale);
    }

    // Tag labels: the size compared first, then the size written.
    const float tagFont = 45.0f * scale;
    banner.Constant(0x2C54453, 0x4F04BF0, tagFont);
    banner.Value(0x2C544D9, 45.0f, tagFont, true);

    // Slide dots: spacing and row height, then each dot and its hit area.
    banner.Value(0x2C32DD0, 80.0f, 80.0f * scale, true);
    // Ultrawide also lowers the dots into line with the tags.
    const float drop = scale < 1.0f ? 34.0f * scale : 0.0f;
    banner.Value(0x2C32DC6, 70.0f, 70.0f * scale + drop, true);
    banner.Constant(0x2C63425, 0x4F05F40,
        MarketplaceRect{ 0.0f, drop, 50.0f * scale, drop + 50.0f * scale });
    banner.Constant(0x2C6344D, 0x4F05F80,
        MarketplaceRect{ -10.0f * scale, drop - 10.0f * scale, 60.0f * scale, drop + 60.0f * scale });

    constexpr std::array titleFontOperands{
        0x2C53A0B, 0x2C53B32, 0x2C53BA0, 0x2C53C0E, 0x2C53C6C,
        0x2C53CCA, 0x2C53D28, 0x2C53D8E, 0x2C53DDC
    };
    for (const auto operand : titleFontOperands) {
        banner.Value(operand, std::uint32_t{138}, static_cast<std::uint32_t>(std::lround(84.0f * scale)), true);
    }

    // The creator byline has a separate baseline and font from the title.
    banner.Constant(0x2C5412D, 0x4F04E48, 263.0f * scale); // Byline baseline
    banner.Value(0x2C543B3, std::uint32_t{70}, static_cast<std::uint32_t>(std::lround(47.0f * scale)), true);
    banner.Apply();
}

using MarketplaceRowDraw = void (*)(void*);
MarketplaceRowDraw drawMarketplaceRow = nullptr;
const float* marketplaceLayoutScale = nullptr;
const std::int32_t* marketplaceViewportHeight = nullptr;

using MarketplaceArtworkReady = bool (*)(std::uint64_t);
using MarketplaceArtworkLookup = const void* (*)(std::uint64_t, bool);
using MarketplaceImageDraw = void (*)(void*);
using MarketplaceDrawMatrix = std::array<float, 8>;
using SetMarketplaceDrawMatrix = void (*)(const MarketplaceDrawMatrix*);
using FlushMarketplaceDraw = void (*)(void*);
MarketplaceArtworkReady isMarketplaceArtworkReady = nullptr;
MarketplaceArtworkLookup lookupMarketplaceArtwork = nullptr;
MarketplaceImageDraw drawMarketplaceImage = nullptr;
SetMarketplaceDrawMatrix setMarketplaceDrawMatrix = nullptr;
FlushMarketplaceDraw flushMarketplaceDraw = nullptr;
void* const* marketplaceRenderer = nullptr;
std::uint32_t* marketplaceDrawMode = nullptr;
const void* const* marketplaceArtworkCache = nullptr;

struct MarketplaceStaticImage
{
    std::uint32_t id;
    std::byte padding[0x1C];
    const void* texture;
    const MarketplaceStaticImage* next;
};
const MarketplaceStaticImage* const* marketplaceStaticImages = nullptr;

template <class T>
T ReadMarketplaceField(const std::byte* object, std::size_t offset)
{
    T value{};
    std::memcpy(&value, object + offset, sizeof(value));
    return value;
}

template <class T>
void WriteMarketplaceField(std::byte* object, std::size_t offset, const T& value)
{
    std::memcpy(object + offset, &value, sizeof(value));
}

void SetMarketplaceWidgetRect(std::byte* widget, const MarketplaceRect& rect)
{
    using SetRect = void (*)(void*, const MarketplaceRect*);
    const auto* vtable = ReadMarketplaceField<const std::byte*>(widget, 0);
    ReadMarketplaceField<SetRect>(vtable, 0x40)(widget, &rect);
}

// Ribbon and Bundle badge sizes are given for the seven-per-row card.
float marketplaceCardScale = 1.0f;
constexpr float marketplaceRibbonHeight = 56.0f;
constexpr float marketplaceBundleBadgeWidth = 190.0f;

float ScaleToCard(float value)
{
    return value * marketplaceCardScale;
}

bool HasMarketplaceCardSaleRibbon(const std::byte* tile, const std::byte* data,
    const MarketplaceRect& artwork)
{
    if (!data || ReadMarketplaceField<bool>(data, 0xFB) || !ReadMarketplaceField<bool>(tile, 0x18D)) {
        return false;
    }
    const auto* ribbon = ReadMarketplaceField<const std::byte*>(tile, 0x108);
    const float originalPrice = ReadMarketplaceField<float>(ribbon, 0x88);
    const float salePrice = ReadMarketplaceField<float>(ribbon, 0x8C);
    const auto [left, top, right, bottom] = artwork;
    return salePrice >= 0.0f && salePrice < originalPrice &&
        right > left && bottom >= top + ScaleToCard(marketplaceRibbonHeight);
}

void DrawMarketplaceWidget(std::byte* widget)
{
    const auto* vtable = ReadMarketplaceField<const std::byte*>(widget, 0);
    ReadMarketplaceField<MarketplaceImageDraw>(vtable, 0x10)(widget);
}

void SetMarketplaceCardMatrix(const MarketplaceDrawMatrix& matrix)
{
    // Match the game's card draw order when changing the renderer transform.
    if (*marketplaceDrawMode == 1) {
        flushMarketplaceDraw(*marketplaceRenderer);
    }
    *marketplaceDrawMode = 0;
    setMarketplaceDrawMatrix(&matrix);
}

void DrawTranslatedMarketplaceLabel(std::byte* label, const MarketplaceDrawMatrix& matrix,
    float offsetX, float offsetY)
{
    // Keep the original text rectangle and Scaleform resource intact.
    // Translate just this draw using the same matrix as the native card.
    auto translated = matrix;
    translated[3] += matrix[0] * offsetX;
    translated[7] += matrix[5] * offsetY;
    SetMarketplaceCardMatrix(translated);
    DrawMarketplaceWidget(label);
    SetMarketplaceCardMatrix(matrix);
}

void DrawMarketplaceCardSale(const std::byte* tile, const MarketplaceDrawMatrix& matrix)
{
    const auto* data = ReadMarketplaceField<const std::byte*>(tile, 0x70);
    auto* ribbon = ReadMarketplaceField<std::byte*>(tile, 0x108);
    const auto* image = ReadMarketplaceField<const std::byte*>(tile, 0x110);
    const auto artwork = ReadMarketplaceField<MarketplaceRect>(image, 0x20);
    if (HasMarketplaceCardSaleRibbon(tile, data, artwork)) {
        const auto [left, top, right, bottom] = artwork;
        // The sale group has separate diagonal stripe and green ribbon images.
        // Use the green ribbon for every card with a lower sale price.
        auto* greenRibbon = ReadMarketplaceField<std::byte*>(ribbon, 0x80);
        auto* label = ReadMarketplaceField<std::byte*>(ribbon, 0x78);
        constexpr std::size_t visibilityOffset = 0x10;
        const bool ribbonVisible = ReadMarketplaceField<bool>(greenRibbon, visibilityOffset);
        const bool labelVisible = ReadMarketplaceField<bool>(label, visibilityOffset);
        WriteMarketplaceField(greenRibbon, visibilityOffset, true);
        WriteMarketplaceField(label, visibilityOffset, true);
        SetMarketplaceWidgetRect(greenRibbon, { left, top, right, top + ScaleToCard(marketplaceRibbonHeight) });
        DrawMarketplaceWidget(greenRibbon);

        const auto bounds = ReadMarketplaceField<MarketplaceRect>(label, 0x20);
        const float shiftX = (left + right - bounds[0] - bounds[2]) * 0.5f;
        DrawTranslatedMarketplaceLabel(label, matrix, shiftX, top + ScaleToCard(7.0f) - bounds[1]);
        WriteMarketplaceField(label, visibilityOffset, labelVisible);
        WriteMarketplaceField(greenRibbon, visibilityOffset, ribbonVisible);
    } else {
        DrawMarketplaceWidget(ribbon);
    }
    DrawMarketplaceWidget(ReadMarketplaceField<std::byte*>(tile, 0xE8));
}

const void* FindMarketplaceBlackBackdrop()
{
    constexpr std::uint32_t backdropId = 0x1D;
    for (auto* asset = *marketplaceStaticImages; asset; asset = asset->next) {
        if (asset->id == backdropId) {
            return asset->texture;
        }
    }
    return nullptr;
}

void DrawMarketplaceBundleBadge(const std::byte* tile, const MarketplaceDrawMatrix& matrix)
{
    const auto* data = ReadMarketplaceField<const std::byte*>(tile, 0x70);
    if (!data || !ReadMarketplaceField<bool>(data, 0x109)) {
        return;
    }
    auto* image = ReadMarketplaceField<std::byte*>(tile, 0x110);
    const auto artwork = ReadMarketplaceField<MarketplaceRect>(image, 0x20);
    const auto [left, top, right, bottom] = artwork;
    const float badgeHeight = ScaleToCard(marketplaceRibbonHeight);
    const float badgeWidth = ScaleToCard(marketplaceBundleBadgeWidth);
    const float badgeTop = top + (HasMarketplaceCardSaleRibbon(tile, data, artwork) ? badgeHeight : 0.0f);
    const auto* blackTexture = FindMarketplaceBlackBackdrop();
    if (blackTexture && right >= left + badgeWidth && bottom >= badgeTop + badgeHeight) {
        // Keep the dark backing with the badge and clear of the sale ribbon.
        constexpr std::size_t alphaOffset = 0xC0;
        constexpr std::size_t textureOffset = 0xD0;
        const float alpha = ReadMarketplaceField<float>(image, alphaOffset);
        const auto* texture = ReadMarketplaceField<const void*>(image, textureOffset);
        WriteMarketplaceField(image, 0x20,
            MarketplaceRect{ left, badgeTop, left + badgeWidth, badgeTop + badgeHeight });
        WriteMarketplaceField(image, alphaOffset, alpha * 0.75f);
        WriteMarketplaceField(image, textureOffset, blackTexture);
        drawMarketplaceImage(image);
        WriteMarketplaceField(image, textureOffset, texture);
        WriteMarketplaceField(image, alphaOffset, alpha);
        WriteMarketplaceField(image, 0x20, artwork);
    }
    auto* icon = ReadMarketplaceField<std::byte*>(tile, 0x130);
    auto* label = ReadMarketplaceField<std::byte*>(tile, 0xF0);
    SetMarketplaceWidgetRect(icon, { left + ScaleToCard(8.0f), badgeTop + ScaleToCard(11.0f),
        left + ScaleToCard(42.0f), badgeTop + ScaleToCard(45.0f) });
    DrawMarketplaceWidget(icon);
    const auto bounds = ReadMarketplaceField<MarketplaceRect>(label, 0x20);
    DrawTranslatedMarketplaceLabel(label, matrix, left + ScaleToCard(48.0f) - bounds[0],
        badgeTop + ScaleToCard(7.0f) - bounds[1]);
}

template <std::size_t handleOffset, bool banner>
void DrawCurrentMarketplaceArtwork(const std::byte* tile)
{
    const auto* data = ReadMarketplaceField<const std::byte*>(tile, 0x70);
    auto* image = ReadMarketplaceField<std::byte*>(tile, 0x110);
    if (!data || !image || !*marketplaceArtworkCache) {
        return;
    }

    const auto artworkHandle = ReadMarketplaceField<std::uint64_t>(data, handleOffset);
    const auto* assignedTexture = ReadMarketplaceField<const void*>(image, 0xD0);
    // Layout stores a borrowed texture. Looking up another tile can evict it
    // before this tile is drawn. Compare it with the current cache entry before
    // calling the renderer. The separately registered loading backdrop can
    // cover the full slot, while the spinner keeps its round proportions.
    const bool ready = isMarketplaceArtworkReady(artworkHandle);
    const void* blackTexture = nullptr;
    if constexpr (!banner) {
        if (!ready) {
            blackTexture = FindMarketplaceBlackBackdrop();
        }
    }
    const auto* currentTexture = ready ? lookupMarketplaceArtwork(artworkHandle, banner) : blackTexture;
    if (assignedTexture && assignedTexture == currentTexture) {
        drawMarketplaceImage(image);
    }
}

void InstallMarketplaceArtworkDrawGuard(std::uintptr_t base)
{
    MarketplacePatchSet drawGuard{ base, "Creations artwork draw guard" };
    auto& trampoline = REL::GetTrampoline();
    if (trampoline.free_size() < 4 * sizeof(std::uintptr_t)) {
        REX::WARN("Creation Menu Overhaul: Creations artwork draw guard unavailable");
        return;
    }
    isMarketplaceArtworkReady = reinterpret_cast<MarketplaceArtworkReady>(base + gameLookup::Rva(0x2C29E20));
    lookupMarketplaceArtwork = reinterpret_cast<MarketplaceArtworkLookup>(base + gameLookup::Rva(0x2C29D30));
    drawMarketplaceImage = reinterpret_cast<MarketplaceImageDraw>(base + gameLookup::Rva(0x2C38870));
    setMarketplaceDrawMatrix = reinterpret_cast<SetMarketplaceDrawMatrix>(base + gameLookup::Rva(0x2C27240));
    flushMarketplaceDraw = reinterpret_cast<FlushMarketplaceDraw>(base + gameLookup::Rva(0x320F690));
    marketplaceRenderer = reinterpret_cast<void* const*>(base + gameLookup::Rva(0x5E7B9B8));
    marketplaceDrawMode = reinterpret_cast<std::uint32_t*>(base + gameLookup::Rva(0x5E7B9AC));
    marketplaceArtworkCache = reinterpret_cast<const void* const*>(base + gameLookup::Rva(0x5FD40C8));
    marketplaceStaticImages = reinterpret_cast<const MarketplaceStaticImage* const*>(base + gameLookup::Rva(0x5FD4078));

    bool hooksInRange = true;
    const auto installDrawHook = [&]<std::size_t size>(std::uintptr_t rva,
                                     const std::array<unsigned char, size>& stock, auto draw) {
        // Pass the tile in RBX to the hook instead of dispatching the child.
        std::array<unsigned char, size> replacement{};
        replacement.fill(0x90);
        constexpr std::array<unsigned char, 3> tileArgument{ 0x48, 0x8B, 0xCB };
        constexpr std::array<unsigned char, 5> matrixArgument{ 0x48, 0x8D, 0x54, 0x24, 0x20 };
        constexpr bool passMatrix =
            std::is_invocable_v<decltype(draw), const std::byte*, const MarketplaceDrawMatrix&>;
        auto* call = std::ranges::copy(tileArgument, replacement.data()).out;
        if constexpr (passMatrix) {
            // The native card keeps the unscaled matrix at RSP + 0x20.
            call = std::ranges::copy(matrixArgument, call).out;
        }
        *call++ = 0xFF;
        *call++ = 0x15;
        const auto endOfCall = (call - replacement.data()) + sizeof(std::int32_t);
        const auto slot = trampoline.allocate_branch6(reinterpret_cast<std::uintptr_t>(draw));
        const auto distance = static_cast<std::intptr_t>(slot) - static_cast<std::intptr_t>(base + gameLookup::Rva(rva) + endOfCall);
        if (!std::in_range<std::int32_t>(distance)) {
            REX::WARN("Creation Menu Overhaul: Creations draw hook is out of range at RVA {:#x}", rva);
            hooksInRange = false;
            return;
        }
        const auto displacement = static_cast<std::int32_t>(distance);
        std::memcpy(call, &displacement, sizeof(displacement));
        drawGuard.Value(rva, stock, replacement, true);
    };

    constexpr std::array<unsigned char, 13> stockArtworkDraw{
        0x48, 0x8B, 0x8B, 0x10, 0x01, 0x00, 0x00, 0x48, 0x8B, 0x01, 0xFF, 0x50, 0x10
    };
    installDrawHook(0x2C551C9, stockArtworkDraw, &DrawCurrentMarketplaceArtwork<0x128, true>);
    installDrawHook(0x2C5967C, stockArtworkDraw, &DrawCurrentMarketplaceArtwork<0x120, false>);

    constexpr std::array<unsigned char, 26> stockSaleDraw{
        0x48, 0x8B, 0x8B, 0x08, 0x01, 0x00, 0x00, 0x48, 0x8B, 0x01, 0xFF, 0x50, 0x10,
        0x48, 0x8B, 0x8B, 0xE8, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x01, 0xFF, 0x50, 0x10
    };
    installDrawHook(0x2C596FA, stockSaleDraw, &DrawMarketplaceCardSale);

    // The stock card sets this flag from the promotion type even when it
    // already has a sale price. Enable native percentage text preparation
    // in the card's sale initialization path, including for discounted bundles.
    drawGuard.Value(0x2C583D8,
        std::array<unsigned char, 13>{ 0x0F, 0xB6, 0x80, 0xF7, 0x00, 0x00, 0x00, 0x88, 0x81, 0x90, 0x00, 0x00, 0x00 },
        std::array<unsigned char, 13>{ 0xC6, 0x81, 0x90, 0x00, 0x00, 0x00, 0x01, 0x66, 0x0F, 0x1F, 0x44, 0x00, 0x00 }, true);

    constexpr std::array<unsigned char, 26> stockBundleDraw{
        0x48, 0x8B, 0x8B, 0x30, 0x01, 0x00, 0x00, 0x48, 0x8B, 0x01, 0xFF, 0x50, 0x10,
        0x48, 0x8B, 0x8B, 0xF0, 0x00, 0x00, 0x00, 0x48, 0x8B, 0x01, 0xFF, 0x50, 0x10
    };
    installDrawHook(0x2C5972E, stockBundleDraw, &DrawMarketplaceBundleBadge);
    if (hooksInRange) {
        drawGuard.Apply();
    }
}

void DrawMarketplaceRowAboveFooter(void* row)
{
    constexpr std::size_t rowTopOffset = 0x24;
    constexpr float footerClearance = 150.0f;
    float top = 0.0f;
    std::memcpy(&top, static_cast<const std::byte*>(row) + rowTopOffset, sizeof(top));

    const float scale = *marketplaceLayoutScale;
    const auto height = *marketplaceViewportHeight;
    if (scale > 0.0f && height > 0 &&
        top >= static_cast<float>(height) / scale - footerClearance) {
        return;
    }
    drawMarketplaceRow(row);
}

void InstallCompactMarketplaceHomeRows(std::uintptr_t base, bool ultrawide, const CardMetrics& card)
{
    MarketplacePatchSet rows{ base, "Compact Home rows" };
    const float scale = card.scale;
    const auto scaledFont = [scale](float size) {
        return static_cast<std::uint32_t>(std::lround(size * scale));
    };
    // Category headings and the View All label are half size on Ultrawide.
    if (ultrawide) {
        rows.Value(0x2C48269, 52.0f, 26.0f, true);
        rows.Value(0x2C6DE6E, std::uint32_t{70}, std::uint32_t{35}, true);
    }
    rows.Value(0x2C31AB9, 730.0f, HomeRowPitch(scale), true); // Row pitch
    // Cards hang from their centers, this far below the row origin. Ultrawide
    // holds the card top just under the category heading.
    const float headingInset = ultrawide ? card.height / 2.0f - ultrawideHomeCardRise : standardHomeHeadingInset;
    rows.Value(0x2C4857A, 200.0f, headingInset, true);
    // Center the tiles. The first center is one pitch past the row offset.
    rows.Constant(0x2C48555, 0x4F04E38, card.pitch);
    rows.Constant(0x2C48566, 0x4F053C8,
        1920.0f - static_cast<float>(card.perRow + 1) / 2.0f * card.pitch);
    // Exclude card centers outside the viewport so adjacent tiles stay out of the arrow lanes.
    rows.Value(0x2C4932E, std::array<unsigned char, 5>{0xC4, 0xC1, 0x62, 0x58, 0xE3},
        std::array<unsigned char, 5>{0xC4, 0xC1, 0x78, 0x28, 0xE3}, true);
    rows.Value(0x2C49353, std::array<unsigned char, 4>{0xC5, 0xE0, 0x57, 0xD7},
        std::array<unsigned char, 4>{0xC5, 0xE8, 0x57, 0xD2}, true);

    // These writes initialize the two title lines used by the native splitter.
    for (const auto operand : {0x2C584E4, 0x2C58579}) {
        rows.Value(operand, 50.0f, 39.0f * scale, true);
    }
    rows.Constant(0x2C5A073, 0x4F04AD8, 8.0f * scale); // Title inset

    // The card update places the localized bundle caption next to the icon.
    rows.Constant(0x2C57D27, 0x4F04C0C, 35.0f * scale); // Bundle label font
    rows.Value(0x2C57D53, 53.0f, 35.0f * scale, true);

    // The ring occupies a narrow part of the sprite texture, so use a
    // centered 180x100 box to keep it round and clear of neighboring cards.
    // The height load reads an object field. Load a constant instead.
    // The height load reads an object field. Turn it into a constant load: new
    // opcode, then the displacement, then a filler byte.
    rows.Value(0x2C59B9E, std::array<unsigned char, 4>{ 0xC4, 0xC1, 0x7A, 0x10 },
        std::array<unsigned char, 4>{ 0xC5, 0xFA, 0x10, 0x1D }, true);
    constexpr std::int32_t loadingHeightOperand = 0x2C59BA2;
    constexpr std::int32_t stockFieldOffset = 0xAC9F;  // Bytes 9F AC 00 00
    rows.ReplaceField(loadingHeightOperand, stockFieldOffset, 100.0f * scale);
    rows.Value(0x2C59BA6, std::uint8_t{0x00}, std::uint8_t{0x90}, true);
    rows.Constant(0x2C59BD5, 0x4F04DB8, 90.0f * scale); // Loading X half-size
    rows.Constant(0x2C59BDD, 0x4F04E2C, 180.0f * scale); // Loading width

    // The shadow is a separate image under each card and its focus border.
    rows.Value(0x2C59679, std::array<unsigned char, 3>{ 0xFF, 0x50, 0x10 },
        std::array<unsigned char, 3>{ 0x0F, 0x1F, 0x00 }, true);

    // Allow a partial row above the footer so the game's footer gradient
    // can fade it out. Cull rows that start inside the command bar.
    constexpr std::uintptr_t rowDrawSlot = 0x4EFD098;
    drawMarketplaceRow = reinterpret_cast<MarketplaceRowDraw>(base + gameLookup::Rva(0x2C49080));
    constexpr std::uintptr_t marketplaceScaleRva = 0x592F9D0;
    marketplaceLayoutScale = reinterpret_cast<const float*>(base + gameLookup::Rva(marketplaceScaleRva));
    marketplaceViewportHeight = reinterpret_cast<const std::int32_t*>(base + gameLookup::Rva(0x592F9BC));
    rows.Value(rowDrawSlot, drawMarketplaceRow, &DrawMarketplaceRowAboveFooter, false);

    // The native two-line title splitter measures against a fixed stock width.
    for (const auto operand : {0x2C58668, 0x2C58C93}) {
        rows.Constant(operand, 0x4F04E30, card.width - 18.0f);
    }
    // Row, arrow, and clip height must cover the artwork, both text lines, and focus growth.
    const float rowHeight = ultrawide ? 349.0f : 450.0f;
    rows.Constant(0x2C4879D, 0x4F04E14, rowHeight);
    // Position the arrow icons inside the compact card rows and align their hit
    // areas. The Ultrawide values keep them level with the middle of the artwork.
    // An arrow sits (inset + height) * ratio - inset below the row origin, so this
    // ratio centers it on the Ultrawide cards.
    rows.Constant(0x2C494D4, 0x4F0433C,
        ultrawide ? 2.0f * headingInset / (headingInset + rowHeight) : 0.3f);
    // Ultrawide also brings both arrows in from the screen edges. Each arrow
    // follows its hit area: the left one starts here, the right one there.
    if (ultrawide) {
        constexpr float inward = 40.0f;
        std::array<unsigned char, 10> leftStart{ 0xC7, 0x44, 0x24, 0x20, 0, 0, 0, 0, 0x66, 0x90 };
        std::memcpy(leftStart.data() + 4, &inward, sizeof(inward));
        rows.Value(0x2C494DC,
            std::array<unsigned char, 10>{ 0xC5, 0xF8, 0x57, 0xC0, 0xC5, 0xFA, 0x11, 0x44, 0x24, 0x20 },
            leftStart, true);
        rows.Constant(0x2C494EA, 0x4F04CB8, 100.0f + inward);  // Left end
        rows.Constant(0x2C4955D, 0x4F04F90, 3740.0f - inward);  // Right start
    }
    // Hit top, measured down from the card center's inset: the card top plus 32.
    rows.Constant(0x2C494BC, 0x4F04CE4,
        ultrawide ? headingInset - ultrawideHomeCardRise + 32.0f : 32.0f);
    for (const auto operand : { 0x2C49510, 0x2C49595 }) {
        rows.Redirect(operand, 0x4F04C84, 0x4F04D3C); // Hit bottom inset 80 -> 168
    }
    rows.Value(0x2C57F45, 715.0f, card.width, true);
    rows.Value(0x2C57F4F, 402.0f, card.artHeight, true);
    rows.Value(0x2C4984A, 715.0f, card.width, true);
    rows.Value(0x2C49854, 402.0f, card.artHeight, true); // View All

    // Keep the carousel's visible count, selection wrap, and paging in sync.
    // View All takes the last slot of the row.
    const auto visibleCards = static_cast<std::uint8_t>(card.perRow - 1);
    const auto finalCardIndex = static_cast<std::uint8_t>(visibleCards - 1);
    constexpr std::array visibleCountOperands{
        0x2C48997, 0x2C48C38, 0x2C48C47, 0x2C48C52, 0x2C48C55,
        0x2C48CE2, 0x2C48EC2, 0x2C49193, 0x2C49469
    };
    for (const auto operand : visibleCountOperands) {
        rows.Value(operand, std::uint8_t{5}, visibleCards, true);
    }
    rows.Value(0x2C48FBA, std::uint8_t{4}, finalCardIndex, true);
    rows.Value(0x2C48FC4, std::uint32_t{4}, std::uint32_t{finalCardIndex}, true);
    rows.Value(0x2C49031, std::uint8_t{4}, finalCardIndex, true);
    rows.Value(0x2C4903F, std::uint32_t{4}, std::uint32_t{finalCardIndex}, true);
    // Moving focus between Home rows keeps the on-screen card slot and clamps
    // it to the target row only when that row is shorter than the visible count.
    constexpr std::array rowChangeClampOperands{ 0x2C2F625, 0x2C2F880 }; // Up, Down
    for (const auto operand : rowChangeClampOperands) {
        rows.Value(operand, std::uint8_t{5}, visibleCards, true);
    }

    constexpr std::array footerHeightOperands{ 0x2C5993C, 0x2C59E0C, 0x2C6DFDF };
    for (const auto operand : footerHeightOperands) {
        rows.Constant(operand, 0x4F04D70, marketplaceCardFooterHeight * scale);
    }
    constexpr std::array footerLineOperands{ 0x2C5A07B, 0x2C5A0C7 };
    for (const auto operand : footerLineOperands) {
        rows.Constant(operand, 0x4F04C40, 55.0f * scale);
    }
    // The same formatter sets the font for Owned, regular, and both sale prices.
    constexpr std::array priceFontOperands{ 0x2C581AA, 0x2C5823F, 0x2C582F9, 0x2C58366 };
    for (const auto operand : priceFontOperands) {
        rows.Value(operand, std::uint32_t{53}, scaledFont(40.0f), true);
    }
    // Keep the icon size and the space reserved next to the text in sync.
    rows.Constant(0x2C5A178, 0x4F04C30, 44.0f * scale); // Credit size
    rows.Constant(0x2C5A1D5, 0x4F04C30, 44.0f * scale);
    // Both badge variants use the same 45x45 draw bounds. The right edge is
    // 50 units from the left anchor, and the top is 5 units above the baseline.
    for (const auto operand : { 0x2C5A290, 0x2C5A34E }) {
        rows.Redirect(operand, 0x4F04B1C, 0x4F0531C); // Left extension 20 -> -5
    }
    for (const auto operand : { 0x2C5A2AA, 0x2C5A368 }) {
        rows.Redirect(operand, 0x4F04C40, 0x4F04BE0); // Bottom offset 65 -> 40
    }
    // The price line needs room below the title line inside the card frame.
    rows.Constant(0x2C5A0FE, 0x4F04D78, marketplaceCardFooterHeight * scale); // Price text lower bound

    // Keep focus visible without letting the enlarged card cover the next row.
    constexpr std::array focusScaleOperands{ 0x2C59ACE, 0x2C6E148, 0x2C6E3DB };
    for (const auto operand : focusScaleOperands) {
        rows.Redirect(operand, 0x4F0424C, 0x4F04050); // 30% -> 7%
    }
    rows.Constant(0x2C59AD6, 0x4F04C84, 20.0f * scale); // Focus rise
    rows.Apply();
}

constexpr float compactLoadOrderRowHeight = 96.0f;
using LoadOrderPointerActivate = void (*)(void*, const std::byte*);
LoadOrderPointerActivate originalLoadOrderPointerActivate = nullptr;
float loadOrderAspect = 0.0f;

void ActivateLoadOrderCheckbox(void* page, const std::byte* hit)
{
    // Row hover/selection and keyboard commands use separate handlers.
    constexpr std::uint32_t rowHit = 3;
    if (!hit) {
        return;
    }
    if (ReadMarketplaceField<std::uint32_t>(hit, 0x14) == rowHit) {
        const auto* list = ReadMarketplaceField<const std::byte*>(static_cast<const std::byte*>(page), 0x88);
        const auto window = GetForegroundWindow();
        DWORD process = 0;
        RECT client{};
        POINT cursor{};
        if (!list || !window || !GetWindowThreadProcessId(window, &process) ||
            process != GetCurrentProcessId() || !GetClientRect(window, &client) ||
            !GetCursorPos(&cursor) || !ScreenToClient(window, &cursor) ||
            client.right <= client.left) {
            return;
        }

        // The storefront spans 3840 logical units across its movie. When the
        // window is wider than the layout, such as Standard on an ultrawide
        // display, the renderer centers that movie between side bars.
        constexpr float logicalWidth = 3840.0f;
        const float clientWidth = static_cast<float>(client.right - client.left);
        const float clientHeight = static_cast<float>(client.bottom - client.top);
        const float movieWidth = clientHeight > 0.0f && loadOrderAspect > 0.0f ?
            (std::min)(clientWidth, clientHeight * loadOrderAspect) : clientWidth;
        const float movieLeft = (clientWidth - movieWidth) / 2.0f;
        const float x = (static_cast<float>(cursor.x) - movieLeft) * logicalWidth / movieWidth;
        const float checkboxLeft = ReadMarketplaceField<float>(list, 0x20);
        if (x < checkboxLeft || x >= checkboxLeft + compactLoadOrderRowHeight) {
            return;
        }
    }
    originalLoadOrderPointerActivate(page, hit);
}

void InstallCompactMarketplaceLoadOrder(std::uintptr_t base, float aspect)
{
    MarketplacePatchSet loadOrder{ base, "Compact Load Order" };
    // The stock page is authored for a 1920-logical-pixel viewport: its list
    // ends at Y=1700 and each of the eight entry slots is 168 pixels tall.
    // At 21:9 the logical viewport is only about 1607 pixels high, so the list
    // continues underneath the command footer. Keep its bottom above that bar
    // and fit ten smaller rows into the remaining space.
    constexpr float stockListBottom = 1700.0f;
    constexpr float listTop = 300.0f;
    constexpr float footerClearance = 168.0f;
    const float logicalHeight = 3840.0f / aspect;
    const float listBottom = (std::min)(stockListBottom, logicalHeight - footerClearance);
    loadOrder.Value(0x4F06400,
        std::array{ 100.0f, listTop, 2153.0f, stockListBottom },
        std::array{ 100.0f, listTop, 2153.0f, listBottom }, false);

    constexpr float compactRowHeight = compactLoadOrderRowHeight;
    for (const auto operand : { 0x2C6F3EA, 0x2C6F8BE, 0x2C70D68 }) {
        loadOrder.Value(operand, 168.0f, compactRowHeight, true);
    }

    // Keep the per-row child geometry inside the reduced card. The checkbox,
    // selection backing, title, and metadata are separate native widgets.
    loadOrder.Value(0x4F06180, std::array{ 0.0f, 0.0f, 168.0f, 168.0f },
        std::array{ 0.0f, 0.0f, compactRowHeight, compactRowHeight }, false);
    loadOrder.Value(0x4F06190, std::array{ 174.0f, 0.0f, 2040.0f, 168.0f },
        std::array{ 102.0f, 0.0f, 2040.0f, compactRowHeight }, false);
    loadOrder.Value(0x4F06130, std::array{ 199.0f, 25.0f, 2015.0f, 143.0f },
        std::array{ 128.0f, 8.0f, 2015.0f, 88.0f }, false);

    // Row updates rebuild the text bounds, so redirect those calculations to
    // the same compact values used by the constructor.
    loadOrder.Redirect(0x2C709BC, 0x4F04D64, 0x4F04CF4); // Left 199 -> 128
    loadOrder.Redirect(0x2C709C4, 0x4F04B60, 0x4F04A40); // Top 25 -> 8
    loadOrder.Redirect(0x2C709E9, 0x4F04D1C, 0x4F06154); // Bottom 143 -> 88
    loadOrder.Redirect(0x2C70A28, 0x4F04CBC, 0x4F04C28); // Metadata top 105 -> 58
    loadOrder.Redirect(0x2C70A30, 0x4F04D3C, 0x4F04CAC); // Metadata bottom 168 -> 96

    loadOrder.Value(0x2C7019F, std::uint32_t{45}, std::uint32_t{32}, true);
    loadOrder.Value(0x2C701A7, std::uint32_t{49}, std::uint32_t{36}, true);
    loadOrder.Value(0x2C701C7, std::uint32_t{36}, std::uint32_t{24}, true);

    // The native spacing formula lays out N rows as
    // (list height - row height * N) / (N - 1). Match its constants and both
    // scroll-limit calculations. 32:9 has room for six rows with spacing.
    const bool fitsTenRows = listBottom - listTop >= 10 * compactRowHeight;
    loadOrder.Redirect(0x2C70DAD, 0x4F04A40, fitsTenRows ? 0x4F04A64 : 0x4F049EC);
    loadOrder.Redirect(0x2C70DB9, 0x4F04148, fitsTenRows ? 0x4F040EC : 0x4F041CC);
    const auto lastVisibleRow = fitsTenRows ? std::uint8_t{9} : std::uint8_t{5};
    loadOrder.Value(0x2C7110D, std::uint8_t{7}, lastVisibleRow, true);
    loadOrder.Value(0x2C71B1A, std::uint8_t{7}, lastVisibleRow, true);

    // Reserve room for the Like icon at the right edge (2040 -> 1920).
    loadOrder.Redirect(0x2C70A20, 0x4F04F04, 0x4F04EF8);

    loadOrderAspect = aspect;
    originalLoadOrderPointerActivate = reinterpret_cast<LoadOrderPointerActivate>(base + gameLookup::Rva(0x2C61E30));
    loadOrder.Value(0x4EFDFB0, originalLoadOrderPointerActivate,
        &ActivateLoadOrderCheckbox, false);
    loadOrder.Apply();
}

using UpdateDisclaimerPanel = void (*)(std::byte*);
UpdateDisclaimerPanel updateDisclaimerPanel = nullptr;

void FitStandardDisclaimerPanel(std::byte* notice)
{
    updateDisclaimerPanel(notice);

    // The stock draw path recalculates the panel each frame. Match its final
    // horizontal bounds to the centered text, preserving the measured height.
    constexpr std::size_t panelOffset = 0x1C0;
    constexpr std::size_t textOffset = 0x2A0;
    constexpr std::size_t rectOffset = 0x20;
    constexpr float horizontalPadding = 46.0f;
    const auto text = ReadMarketplaceField<MarketplaceRect>(notice + textOffset, rectOffset);
    auto panel = ReadMarketplaceField<MarketplaceRect>(notice + panelOffset, rectOffset);
    panel[0] = text[0] - horizontalPadding;
    panel[2] = text[2] + horizontalPadding;
    SetMarketplaceWidgetRect(notice + panelOffset, panel);
}

void InstallCompactMarketplaceDialogs(std::uintptr_t base, bool ultrawide)
{
    MarketplacePatchSet dialogs{ base, "Compact dialogs" };
    // Keep the two-choice Load Order Archive dialog centered, but reduce its
    // stock 2400-pixel width to a compact 1400-pixel presentation while
    // retaining enough room for the longer Restore action label.
    dialogs.Value(0x4F063B0,
        std::array{ 720.0f, 830.0f, 3120.0f, 1330.0f },
        std::array{ 1220.0f, 830.0f, 2620.0f, 1330.0f }, false);
    dialogs.Value(0x4F06320,
        std::array{ 720.0f, 830.0f, 3120.0f, 980.0f },
        std::array{ 1220.0f, 830.0f, 2620.0f, 980.0f }, false);
    dialogs.Value(0x4F06350,
        std::array{ 750.0f, 860.0f, 3100.0f, 1010.0f },
        std::array{ 1250.0f, 860.0f, 2600.0f, 1010.0f }, false);
    dialogs.Value(0x4F06370,
        std::array{ 740.0f, 1020.0f, 3090.0f, 1130.0f },
        std::array{ 1240.0f, 1020.0f, 2590.0f, 1130.0f }, false);
    dialogs.Value(0x4F063A0,
        std::array{ 730.0f, 1180.0f, 3080.0f, 1290.0f },
        std::array{ 1230.0f, 1180.0f, 2580.0f, 1290.0f }, false);

    // The notice background is sized from the text's measured height, but
    // centers against a separate copy of the stock text box height.
    const std::uint32_t noticeTextBoxHeight = ultrawide ? 373 : 500;
    constexpr std::uint32_t noticeAnchorY = 890;
    const float noticeTextWidth = ultrawide ? 1329.0f : 1781.0f;
    const float noticeFontSize = ultrawide ? 37.5f : 50.25f;
    const std::uint8_t noticePadding = ultrawide ? 63 : 84;
    dialogs.Value(0x2C3340D, 72.0f, noticeFontSize, true);
    dialogs.Value(0x4F062C0, std::array{ 0.0f, 0.0f, 2540.0f, 710.0f },
        std::array{ 0.0f, 0.0f, noticeTextWidth, static_cast<float>(noticeTextBoxHeight) }, false);
    dialogs.Value(0x2C33AE6, std::uint32_t{710}, noticeTextBoxHeight, true);
    dialogs.Redirect(0x2C33AAD, 0x4F04F40, 0x4F04ECC); // Compact background width
    dialogs.Value(0x2C33AB3, std::uint8_t{100}, noticePadding, true);
    dialogs.Redirect(0x2C33432, 0x4F04E88, 0x4F04E6C); // 945 -> 890
    dialogs.Value(0x2C33AFB, std::uint32_t{945}, noticeAnchorY, true);

    // Use the native button rectangles so mouse and controller selection
    // follow the compact layout.
    dialogs.Value(0x4F06460, std::array{ 720.0f, 330.0f, 3120.0f, 1830.0f },
        std::array{ 925.0f, 330.0f, 2915.0f, 1180.0f }, false);
    dialogs.Value(0x4F06280, std::array{ 720.0f, 330.0f, 3120.0f, 480.0f },
        std::array{ 925.0f, 330.0f, 2915.0f, 450.0f }, false);
    dialogs.Value(0x4F062A0, std::array{ 750.0f, 360.0f, 3100.0f, 510.0f },
        std::array{ 945.0f, 350.0f, 2900.0f, 450.0f }, false);
    dialogs.Value(0x4F062B0, std::array{ 740.0f, 500.0f, 3090.0f, 610.0f },
        std::array{ 945.0f, 470.0f, 2900.0f, 550.0f }, false);
    dialogs.Value(0x4F062D0, std::array{ 740.0f, 640.0f, 3090.0f, 750.0f },
        std::array{ 945.0f, 570.0f, 2900.0f, 650.0f }, false);
    dialogs.Value(0x4F06300, std::array{ 740.0f, 780.0f, 3090.0f, 890.0f },
        std::array{ 945.0f, 666.0f, 2900.0f, 746.0f }, false);
    dialogs.Redirect(0x2C5BE11, 0x4F04E60, 0x4F04E2C); // 780 -> 666
    dialogs.Redirect(0x2C5BE19, 0x4F04E6C, 0x4F04E40); // 890 -> 746
    dialogs.Redirect(0x2C5C039, 0x4F04D14, 0x4F04CB8); // 140 -> 100
    dialogs.Redirect(0x2C5C05C, 0x4F04E3C, 0x4F04E88); // 740 -> 945
    dialogs.Redirect(0x2C5C070, 0x4F04F64, 0x4F04F54); // 3090 -> 2900
    constexpr std::array optionFontOperands{
        0x2C5B736, 0x2C5B9AC, 0x2C5BD95, 0x2C5BFFE, 0x2C5C211, 0x2C5C3CD, 0x2C5C578
    };
    for (const auto operand : optionFontOperands) {
        dialogs.Value(operand, 72.0f, 49.0f, true);
    }
    // The button subtracts vertical padding from both ends of the text box.
    // Recover 20 units of label height inside the existing compact rows.
    constexpr std::array optionVerticalPaddingOperands{
        0x2C5B7DC, 0x2C5BB6B, 0x2C5BE29, 0x2C5C051, 0x2C5C25C, 0x2C5C418, 0x2C5C5B9
    };
    for (const auto operand : optionVerticalPaddingOperands) {
        dialogs.Value(operand, 20.0f, 10.0f, true);
    }
    dialogs.Value(0x2C5B453, 90.0f, 65.0f, true);
    if (!dialogs.Apply()) {
        return;
    }

    // Standard fits the disclaimer panel to the compact text each frame.
    if (!ultrawide) {
        constexpr std::uintptr_t panelUpdateCall = 0x2C31EB1;
        constexpr std::uintptr_t panelUpdateRva = 0x2C33A20;
        const auto* site = reinterpret_cast<const std::byte*>(base + gameLookup::Rva(panelUpdateCall));
        std::array<std::uint8_t, 5> stockCall{ 0xE8 };
        const auto stockDistance = Displacement(panelUpdateCall + stockCall.size(), panelUpdateRva);
        std::memcpy(stockCall.data() + 1, &stockDistance, sizeof(stockDistance));
        auto& trampoline = REL::GetTrampoline();
        if (trampoline.free_size() >= 14 &&
            std::memcmp(site, stockCall.data(), stockCall.size()) == 0) {
            updateDisclaimerPanel = reinterpret_cast<UpdateDisclaimerPanel>(base + gameLookup::Rva(panelUpdateRva));
            trampoline.write_call<5>(base + gameLookup::Rva(panelUpdateCall), &FitStandardDisclaimerPanel);
            FlushInstructionCache(GetCurrentProcess(), site, stockCall.size());
        } else {
            REX::WARN("Creation Menu Overhaul: Standard disclaimer panel fitting unavailable");
        }
    }
}

constexpr float minimumUltrawideAspect = 2.2f;
constexpr float standardAspect = 16.0f / 9.0f;
constexpr std::uintptr_t marketplaceConstructRva = 0x2C145D0;
std::uintptr_t marketplaceModule = 0;

enum class LayoutMode { automatic, standard, ultrawide };
LayoutMode layoutMode = LayoutMode::automatic;

void ReadLayoutMode()
{
    const auto plugin = GetModuleHandleW(L"CreationMenuOverhaul.dll");
    std::wstring path(32768, L'\0');
    const auto length = plugin ? GetModuleFileNameW(plugin, path.data(), static_cast<DWORD>(path.size())) : 0;
    if (length == 0 || length >= path.size()) {
        REX::WARN("Creation Menu Overhaul: could not locate the settings file. Choosing the layout automatically.");
        return;
    }
    path.resize(length);
    path.resize(path.find_last_of(L"\\/") + 1);

    path += L"CreationMenuOverhaul.ini";

    std::array<wchar_t, 32> value{};
    GetPrivateProfileStringW(L"Layout", L"Mode", L"Auto", value.data(),
        static_cast<DWORD>(value.size()), path.c_str());
    if (_wcsicmp(value.data(), L"Ultrawide") == 0) {
        layoutMode = LayoutMode::ultrawide;
    } else if (_wcsicmp(value.data(), L"Standard") == 0) {
        layoutMode = LayoutMode::standard;
    } else if (_wcsicmp(value.data(), L"Auto") != 0) {
        REX::WARN("Creation Menu Overhaul: unrecognized layout mode. Choosing the layout automatically.");
    }
    REX::INFO("Creation Menu Overhaul: layout mode is {}",
        layoutMode == LayoutMode::ultrawide ? "Ultrawide" :
        layoutMode == LayoutMode::standard  ? "Standard" :
                                              "Auto");
}

// Ultrawide needs both Native Ultrawide Menus and a wide storefront viewport.
// Anything else gets the Standard layout, which fits inside any wider screen.
bool UseUltrawideLayout(float movieAspect)
{
    if (layoutMode == LayoutMode::standard) {
        return false;
    }
    const bool menus = GetModuleHandleW(L"NativeUltrawideMenus.dll") != nullptr;
    const bool wide = movieAspect >= minimumUltrawideAspect;
    if (menus && wide) {
        return true;
    }
    if (!menus && (wide || layoutMode == LayoutMode::ultrawide)) {
        REX::WARN("Creation Menu Overhaul: the Ultrawide layout requires Native Ultrawide Menus. Using Standard.");
    } else if (layoutMode == LayoutMode::ultrawide) {
        REX::WARN("Creation Menu Overhaul: the storefront viewport is not wide enough for Ultrawide. Using Standard.");
    }
    return false;
}

struct ViewportSize
{
    std::int32_t width = 0;
    std::int32_t height = 0;
};

BOOL CALLBACK FindLargestProcessWindow(HWND window, LPARAM parameter)
{
    DWORD processId = 0;
    GetWindowThreadProcessId(window, &processId);
    if (processId != GetCurrentProcessId() || !IsWindowVisible(window)) {
        return TRUE;
    }

    RECT client{};
    if (!GetClientRect(window, &client)) {
        return TRUE;
    }
    const ViewportSize candidate{ client.right - client.left, client.bottom - client.top };
    auto& largest = *reinterpret_cast<ViewportSize*>(parameter);
    if (candidate.width > 0 && candidate.height > 0 &&
        static_cast<std::int64_t>(candidate.width) * candidate.height >
            static_cast<std::int64_t>(largest.width) * largest.height) {
        largest = candidate;
    }
    return TRUE;
}

bool InstallUltrawideViewport()
{
    // Use the supplied movie area in both construction and resize.
    // Leave the shared engine aspect constant untouched.
    constexpr std::uintptr_t resizeBranch = 0x13C59D3;
    constexpr std::uintptr_t startupBranch = 0x2C14995;
    constexpr std::array<unsigned char, 2> resizeStock{ 0x77, 0x15 };
    constexpr std::array<unsigned char, 2> resizeUncapped{ 0x66, 0x90 };
    constexpr std::array<unsigned char, 2> startupStock{ 0x76, 0x49 };
    constexpr std::array<unsigned char, 2> startupUncapped{ 0xEB, 0x49 };
    const auto* resizeSite = reinterpret_cast<const void*>(marketplaceModule + gameLookup::Rva(resizeBranch));
    const auto* startupSite = reinterpret_cast<const void*>(marketplaceModule + gameLookup::Rva(startupBranch));
    if (std::memcmp(resizeSite, resizeStock.data(), resizeStock.size()) != 0 ||
        std::memcmp(startupSite, startupStock.data(), startupStock.size()) != 0) {
        REX::WARN("Creation Menu Overhaul: unexpected storefront viewport branch");
        return false;
    }
    UpdateMarketplaceValue(marketplaceModule, gameLookup::Rva(resizeBranch), resizeStock, resizeUncapped, true);
    if (std::memcmp(resizeSite, resizeUncapped.data(), resizeUncapped.size()) != 0) {
        return false;
    }
    UpdateMarketplaceValue(marketplaceModule, gameLookup::Rva(startupBranch), startupStock, startupUncapped, true);
    return std::memcmp(startupSite, startupUncapped.data(), startupUncapped.size()) == 0;
}

void PrepareCreationsLayout(float width, float height)
{
    static std::atomic_bool installed = false;
    if (installed.load()) {
        return;
    }

    if (width <= 0 || height <= 0) {
        return;
    }
    const float movieAspect = width / height;
    const bool ultrawide = UseUltrawideLayout(movieAspect);
    // Standard uses the engine's stock 16:9 viewport. Adjust geometry only.
    const float aspect = ultrawide ? movieAspect : standardAspect;

    static std::once_flag install;
    std::call_once(install, [width, height, aspect, ultrawide] {
        if (ultrawide && !InstallUltrawideViewport()) {
            return;
        }
        const auto card = MakeCardMetrics(aspect, ultrawide);
        marketplaceCardScale = card.scale;
        REX::INFO("Creation Menu Overhaul: {} tiles per row at {:.0f}% card size", card.perRow, card.scale * 100.0f);
        InstallMarketplaceDetailBounds(marketplaceModule, aspect, ultrawide);
        InstallMarketplaceResultsHeading(marketplaceModule);
        InstallCompactMarketplaceResultsGrid(marketplaceModule, card);
        InstallCompactMarketplaceBanner(marketplaceModule, card);
        InstallCompactMarketplaceHomeRows(marketplaceModule, ultrawide, card);
        InstallCompactMarketplaceLoadOrder(marketplaceModule, aspect);
        InstallMarketplaceArtworkDrawGuard(marketplaceModule);
        InstallCompactMarketplaceDialogs(marketplaceModule, ultrawide);
        InstallMarketplaceNoticeSkip(marketplaceModule);
        if (ultrawide) {
            InstallCompactMarketplaceCategoryList(marketplaceModule);
        }
        installed.store(true);
        REX::INFO("Creation Menu Overhaul: {} layout initialized at {:.0f}x{:.0f}",
            ultrawide ? "Ultrawide" : "Standard", width, height);
    });
}

void PrepareAndConstructMarketplace(void* settings)
{
    // The caller reads the movie viewport before constructing the storefront.
    const auto* bytes = static_cast<const std::byte*>(settings);
    const auto width = ReadMarketplaceField<float>(bytes, 0x18);
    const auto height = ReadMarketplaceField<float>(bytes, 0x1C);
    ViewportSize window{};
    EnumWindows(&FindLargestProcessWindow, reinterpret_cast<LPARAM>(&window));
    REX::INFO("Creation Menu Overhaul: Creations movie {:.0f}x{:.0f}, game window {}x{}",
        width, height, window.width, window.height);

    // The renderer can pillarbox the movie inside a wider window. For
    // layout, use the tighter aspect to also tolerate a stale movie viewport
    // immediately after changing display settings.
    if (window.width > 0 && window.height > 0 && height > 0 &&
        static_cast<float>(window.width) / window.height < width / height) {
        PrepareCreationsLayout(static_cast<float>(window.width), static_cast<float>(window.height));
    } else {
        PrepareCreationsLayout(width, height);
    }
    reinterpret_cast<void (*)(void*)>(marketplaceModule + gameLookup::Rva(marketplaceConstructRva))(settings);
}

bool LocateGameCode(bool tested)
{
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    std::string error;
    if (base && gameLookup::Initialize(base, error)) {
        return true;
    }
    if (tested) {
        // Most likely another plugin already changed a function. The patch
        // groups it did not touch can still apply.
        REX::INFO("Creation Menu Overhaul: {}. Using the tested version's addresses.", error);
        gameLookup::UseReferenceAddresses();
        return true;
    }
    REX::WARN("Creation Menu Overhaul: this game version is not compatible: {}. The menu is unchanged.", error);
    return false;
}

bool InstallMarketplaceEntryHooks()
{
    const auto base = reinterpret_cast<std::uintptr_t>(GetModuleHandleW(nullptr));
    if (!base) {
        return false;
    }

    // Install the layout before the warning and Home widgets are built.
    constexpr std::uintptr_t constructCall = 0x13C4EC0;
    const auto* site = reinterpret_cast<const std::byte*>(base + gameLookup::Rva(constructCall));
    const auto destination = static_cast<std::intptr_t>(gameLookup::Rva(constructCall) + 5) +
        ReadMarketplaceField<std::int32_t>(site, 1);
    if (ReadMarketplaceField<unsigned char>(site, 0) != 0xE8 || destination != gameLookup::Rva(marketplaceConstructRva)) {
        REX::WARN("Creation Menu Overhaul: unexpected storefront constructor call");
        return false;
    }

    marketplaceModule = base;
    auto& trampoline = REL::GetTrampoline();
    trampoline.write_call<5>(base + gameLookup::Rva(constructCall), &PrepareAndConstructMarketplace);
    FlushInstructionCache(GetCurrentProcess(), site, 5);
    return true;
}
}

SFSE_PLUGIN_LOAD(const SFSE::LoadInterface* sfse)
{
    if (!sfse) {
        return false;
    }
    SFSE::Init(sfse, { .trampoline = true, .trampolineSize = pluginTrampolineSize });
    const auto runtime = sfse->RuntimeVersion();
    if (runtime != testedRuntime) {
        REX::INFO("Creation Menu Overhaul: Starfield {} is newer or older than the tested {}. "
                  "Looking for the menu code.", runtime.string(), testedRuntime.string());
    }
    if (!LocateGameCode(runtime == testedRuntime)) {
        return false;
    }
    ReadLayoutMode();
    return InstallMarketplaceEntryHooks();
}
