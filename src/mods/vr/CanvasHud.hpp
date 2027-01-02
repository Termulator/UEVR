#pragma once

#include <array>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <span>
#include <string_view>

#include "MibChaseHud.hpp"

// Moves an AHUD that draws through FCanvas from the left eye of the scene
// target to the dedicated UI layer. UE draws the player's HUD once, into the
// primary view rectangle, so the right eye never receives it.
//
// The object layouts are the UE5.9.0 ones already used by MibChaseHud.hpp. The
// functions are located by signature, not address, so game updates that keep
// the same engine build keep working. Any miss leaves the original draw alone.
namespace uevr::canvas_hud {

constexpr bool executable_matches(std::wstring_view path) noexcept {
    path.remove_prefix(path.find_last_of(L"/\\") + 1);
    constexpr std::wstring_view name = L"siriusreborn-win64-shipping.exe";
    if (path.size() != name.size()) { return false; }
    for (size_t i = 0; i < name.size(); ++i) {
        const auto c = path[i];
        if ((c >= L'A' && c <= L'Z' ? c + (L'a' - L'A') : c) != name[i]) { return false; }
    }
    return true;
}

// UGameViewportClient::Draw: load PlayerController->MyHUD, call AHUD::PostRender
// (slot 0x7c0), then restore UCanvas::Canvas (+0x2e8).
inline constexpr char post_render_call[] =
    "48 8B 8B ? ? ? ? 48 8B 01 FF 90 C0 07 00 00 48 8B 45 ? 48 8B 4D ? 48 89 B8 E8 02 00 00";
inline constexpr size_t my_hud_displacement = 3;
inline constexpr size_t post_render_return = 16;
inline constexpr size_t post_render_slot = 0x7c0;

// FCanvas::Flush_GameThread(bool)
inline constexpr char flush_canvas[] =
    "40 55 41 55 48 8D 6C 24 B1 48 81 EC B8 00 00 00 48 8B 05 ? ? ? ? 48 33 C4 48 89 45 27 F6 41 78 01 4C 8B E9";
// FCanvasBatchedElementRenderItem::Render_GameThread (slot 2); Data is at item+8.
inline constexpr char batched_render[] =
    "40 55 41 55 41 57 48 8D 6C 24 B9 48 81 EC D0 00 00 00 48 8B 05 ? ? ? ? 48 33 C4 48 89 45 07 "
    "4C 8B 49 08 4C 8B EA 4C 89 45 BF 4C 8B F9 41 83 79 08 00";
inline constexpr size_t batched_render_slot = 0x10;
// FRenderTarget::GetRenderTargetTexture(FRDGBuilder&) (slot 1)
inline constexpr char render_target_rdg[] =
    "48 89 5C 24 10 57 48 83 EC 20 48 8B 01 48 8B DA FF 50 10 48 8B CB 48 8B 38 48 8B D7 E8";
// FUObjectItem root flag setters, matched at their compare-exchange.
inline constexpr char set_root_flags[] =
    "F0 49 0F B1 0A 75 D0 41 F7 C0 00 00 50 4E 75 0D 45 85 C9 75 08 49 8B CA E8";
inline constexpr size_t set_root_flags_entry = 0x39;
inline constexpr char clear_root_flags[] =
    "F0 49 0F B1 0A 75 CE 41 F7 C0 00 00 50 4E 74 19 45 23 C3 41 F7 C0 00 00 50 4E 75 0D 45 85 C9 75 08 49 8B CA E8";
inline constexpr size_t clear_root_flags_entry = 0x3b;

struct Layout {
    uintptr_t post_render_return{};
    uintptr_t my_hud_offset{};
    uintptr_t flush_canvas{};
    uintptr_t batched_render{};
    uintptr_t render_target_rdg{};
    uintptr_t set_root_flags{};
    uintptr_t clear_root_flags{};
};

using mib_chase_hud::Extent;
using mib_chase_hud::Rect;

// FCanvas::FTransformEntry
struct Transform {
    mib_chase_hud::Matrix matrix{};
    uint32_t crc{};
    uint32_t reserved[3]{};
};
static_assert(sizeof(Transform) == 0x90);
inline constexpr size_t max_transforms = 3; // Window, view origin, optional safe zone.

// The HUD canvas covers the primary view, minus UCanvas's safe-zone padding.
// A view can be smaller than the eye (camera aspect, first frame after resize).
constexpr bool owns_primary_view(Extent window, Extent eye, Rect canvas_rect, Rect scissor, Rect view,
    Extent size, Extent unsafe_size, const std::array<int32_t, 4>& padding) noexcept
{
    const Rect target{0, 0, window.width, window.height};
    if (!window.valid() || !eye.valid() || canvas_rect != target || (scissor != Rect{} && scissor != target) ||
        view.left < 0 || view.top < 0 || view.right > eye.width || view.bottom > eye.height ||
        view.right <= view.left || view.bottom <= view.top)
    {
        return false;
    }
    bool padded{};
    for (const auto pad : padding) {
        if (pad < 0 || pad > 16384) { return false; }
        padded |= pad != 0;
    }
    // The engine clamps padding against the view, so its sum is only an upper bound.
    return unsafe_size == Extent{view.right - view.left, view.bottom - view.top} && unsafe_size.valid() &&
        size.valid() && (size == unsafe_size || (padded &&
            size.width >= unsafe_size.width - padding[0] - padding[2] && size.width <= unsafe_size.width &&
            size.height >= unsafe_size.height - padding[1] - padding[3] && size.height <= unsafe_size.height));
}

// Every entry must be the window projection, differing only by a 2D offset.
inline bool only_offsets_window(std::span<const Transform> transforms, Extent window) noexcept {
    if (transforms.size() < 2 || transforms.size() > max_transforms ||
        !mib_chase_hud::window_projection(transforms[0].matrix, transforms[0].matrix, window))
    {
        return false;
    }
    for (const auto& transform : transforms.subspan(1)) {
        auto matrix = transform.matrix;
        if (!std::isfinite(matrix[12]) || !std::isfinite(matrix[13])) { return false; }
        matrix[12] = transforms[0].matrix[12];
        matrix[13] = transforms[0].matrix[13];
        if (!mib_chase_hud::window_projection(transforms[0].matrix, matrix, window)) { return false; }
    }
    return true;
}

// The translucent canvas modes keep destination alpha, which is right for an
// opaque scene but leaves a transparent UI layer invisible. These are the
// engine's own equivalents that also write alpha.
constexpr int32_t layer_blend(int32_t blend) noexcept {
    switch (blend) {
    case 2: return 11;  // Translucent -> AlphaBlend
    case 12: return 13; // TranslucentAlphaOnly (text) -> TranslucentAlphaOnlyWriteAlpha
    default: return blend;
    }
}

inline constexpr size_t sorted_elements_offset = 0xc0;
inline constexpr size_t sorted_element_size = 0x18;
inline constexpr size_t sprite_elements_offset = 0x60, sprite_size = 0x58, sprite_blend = 0x50;
inline constexpr size_t mesh_elements_offset = 0x78, mesh_size = 0x68, mesh_blend = 0x28;

struct Array {
    uintptr_t data{};
    int32_t count{};
    int32_t capacity{};
    constexpr bool plausible(int32_t limit) const noexcept {
        return count >= 0 && count <= capacity && count <= limit && (count == 0 || data != 0);
    }
};
static_assert(sizeof(Array) == 16);

// Updates every queued batch of a canvas that is about to be flushed into the
// UI layer. Read is bool(address, T&); writable is bool(address, size). Returns
// the number of changed elements.
template <typename Read, typename Writable>
size_t write_layer_alpha(uintptr_t canvas, uintptr_t batched_render_function, const Read& read, const Writable& writable) {
    Array sorted{};
    if (!read(canvas + sorted_elements_offset, sorted) || !sorted.plausible(4096)) { return 0; }

    size_t changed{};
    const auto patch = [&]<typename Blend>(uintptr_t field, size_t stride, size_t offset, Blend) {
        Array elements{};
        if (!read(field, elements) || !elements.plausible(1 << 20) || elements.count == 0 ||
            !writable(elements.data, elements.count * stride))
        {
            return;
        }
        for (int32_t i = 0; i < elements.count; ++i) {
            auto& blend = *reinterpret_cast<Blend*>(elements.data + i * stride + offset);
            const auto replacement = static_cast<Blend>(layer_blend(static_cast<int32_t>(blend)));
            if (replacement != blend) {
                blend = replacement;
                ++changed;
            }
        }
    };

    for (int32_t i = 0; i < sorted.count; ++i) {
        Array items{};
        if (!read(sorted.data + i * sorted_element_size + 8, items) || !items.plausible(1 << 16)) { return changed; }
        for (int32_t j = 0; j < items.count; ++j) {
            uintptr_t item{}, table{}, render{}, data{};
            if (!read(items.data + j * sizeof(uintptr_t), item) || item == 0 || !read(item, table) ||
                !read(table + batched_render_slot, render) || render != batched_render_function ||
                !read(item + 8, data) || data == 0)
            {
                continue; // Material tiles and custom items choose their own blending.
            }
            patch(data + sprite_elements_offset, sprite_size, sprite_blend, uint8_t{});
            patch(data + mesh_elements_offset, mesh_size, mesh_blend, int32_t{});
        }
    }
    return changed;
}

} // namespace uevr::canvas_hud
