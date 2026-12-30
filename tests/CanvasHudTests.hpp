#pragma once

#include <array>
#include <cstring>
#include <span>
#include <vector>

#include "mods/vr/CanvasHud.hpp"

namespace canvas_hud_tests {

template <typename Expect>
void run(Expect&& expect) {
    using namespace uevr::canvas_hud;
    expect(executable_matches(L"E:\\Games\\SiriusReborn\\Binaries\\Win64\\SiriusReborn-Win64-Shipping.exe") &&
        executable_matches(L"SIRIUSREBORN-WIN64-SHIPPING.EXE"), "canvas HUD matches the exact game image");
    expect(!executable_matches(L"NotSiriusReborn-Win64-Shipping.exe") &&
        !executable_matches(L"SiriusReborn-Win64-Shipping.exe.bak") && !executable_matches(L""),
        "canvas HUD leaves other images alone");
    for (int32_t mode = -1; mode < 15; ++mode) {
        const auto expected = mode == 2 ? 11 : mode == 12 ? 13 : mode;
        expect(layer_blend(mode) == expected, "only modes with an alpha-writing equivalent are converted");
    }

    // Values logged by the game: menu, on foot (12.5% safe zone), first frame after a resize.
    constexpr Extent window{1920, 1080}, eye{1280, 1400};
    constexpr Rect area{0, 0, 1920, 1080}, view{0, 0, 1280, 1400};
    using Padding = std::array<int32_t, 4>;
    constexpr Padding zone{160, 175, 160, 175};
    expect(owns_primary_view(window, eye, area, {}, view, eye, eye, {}), "the menu canvas covers the whole eye");
    expect(owns_primary_view(window, eye, area, {}, view, {960, 1050}, eye, zone), "a safe-zone canvas is accepted");
    expect(owns_primary_view(window, eye, area, {}, {0, 0, 1280, 1080}, {1280, 1080}, {1280, 1080}, {}) &&
        owns_primary_view(window, eye, area, {}, {0, 340, 1280, 1060}, {1280, 720}, {1280, 720}, {}),
        "a view smaller than the eye is accepted");
    expect(!owns_primary_view(window, eye, area, {}, view, {960, 1050}, eye, {}) &&
        !owns_primary_view(window, eye, area, {}, view, {900, 1050}, eye, zone) &&
        !owns_primary_view(window, eye, area, {}, view, {960, 1050}, eye, {-160, 175, 480, 175}),
        "a size that the padding does not explain is rejected");
    expect(!owns_primary_view(window, eye, area, {}, {1280, 0, 2560, 1400}, eye, eye, {}) &&
        !owns_primary_view(window, eye, {0, 0, 2560, 1400}, {}, view, eye, eye, {}) &&
        !owns_primary_view(window, eye, area, {0, 40, 1920, 1080}, view, eye, eye, {}),
        "right-eye, eye-sized and clipped canvases are rejected");

    std::array<Transform, 3> stack{};
    for (auto& entry : stack) {
        entry.matrix = {2.0 / 1920, 0, 0, 0, 0, -2.0 / 1080, 0, 0, 0, 0, 1, 0, -1, 1, 0, 1};
    }
    stack[2].matrix[12] += 160 * 2.0 / 1920;
    stack[2].matrix[13] -= 175 * 2.0 / 1080;
    expect(only_offsets_window(std::span{stack}.first(2), window) && only_offsets_window(stack, window),
        "the view origin and safe zone are plain offsets");
    expect(!only_offsets_window(std::span{stack}.first(1), window) && !only_offsets_window({}, window),
        "an incomplete transform stack is rejected");
    auto scaled = stack;
    scaled[2].matrix[0] *= 0.75;
    expect(!only_offsets_window(scaled, window) && !only_offsets_window(stack, eye),
        "scaled and differently sized projections are rejected");

    using Bytes = std::vector<std::byte>;
    const auto put = [](Bytes& block, size_t offset, const auto& value) {
        std::memcpy(block.data() + offset, &value, sizeof(value));
    };
    const auto at = [](const Bytes& block) { return reinterpret_cast<uintptr_t>(block.data()); };
    const auto int_at = [](const Bytes& block, size_t offset) {
        int32_t value{}; std::memcpy(&value, block.data() + offset, sizeof(value)); return value;
    };
    constexpr uintptr_t batched = 0x1234, custom = 0x5678;
    Bytes meshes(3 * mesh_size), sprites(2 * sprite_size), other(mesh_size);
    put(meshes, mesh_blend, int32_t{2});
    put(meshes, mesh_size + mesh_blend, int32_t{12});
    put(meshes, 2 * mesh_size + mesh_blend, int32_t{3});
    put(sprites, sprite_blend, uint8_t{2});
    put(sprites, sprite_blend + 1, uint8_t{0x7f});
    put(sprites, sprite_size + sprite_blend, uint8_t{0});
    put(other, mesh_blend, int32_t{2});

    Bytes data(0x100), custom_data(0x100), table(0x20), custom_table(0x20), item(0x10), custom_item(0x10);
    put(data, sprite_elements_offset, Array{at(sprites), 2, 2});
    put(data, mesh_elements_offset, Array{at(meshes), 3, 4});
    put(custom_data, mesh_elements_offset, Array{at(other), 1, 1});
    put(table, batched_render_slot, batched);
    put(custom_table, batched_render_slot, custom);
    put(item, 0, at(table)); put(item, 8, at(data));
    put(custom_item, 0, at(custom_table)); put(custom_item, 8, at(custom_data));

    Bytes items(3 * sizeof(uintptr_t)), sorted(sorted_element_size), canvas(0xd0);
    put(items, 0, at(custom_item)); put(items, 16, at(item)); // The middle entry stays null.
    put(sorted, 8, Array{at(items), 3, 3});
    put(canvas, sorted_elements_offset, Array{at(sorted), 1, 1});

    const auto read = [](uintptr_t address, auto& out) {
        if (address < 0x10000) { return false; }
        std::memcpy(&out, reinterpret_cast<const void*>(address), sizeof(out));
        return true;
    };
    expect(write_layer_alpha(at(canvas), batched, read, [](uintptr_t, size_t) { return false; }) == 0 &&
        int_at(meshes, mesh_blend) == 2, "read-only batches are left alone");
    const auto writable = [](uintptr_t, size_t) { return true; };
    expect(write_layer_alpha(at(canvas), batched, read, writable) == 3, "tiles, text and sprites are converted once");
    expect(int_at(meshes, mesh_blend) == 11 && int_at(meshes, mesh_size + mesh_blend) == 13 &&
        int_at(meshes, 2 * mesh_size + mesh_blend) == 3, "mesh blends use the alpha-writing equivalents");
    expect(sprites[sprite_blend] == std::byte{11} && sprites[sprite_blend + 1] == std::byte{0x7f} &&
        sprites[sprite_size + sprite_blend] == std::byte{0}, "sprite conversion writes only the blend byte");
    expect(int_at(other, mesh_blend) == 2, "items with their own renderer are not interpreted as batches");
    expect(write_layer_alpha(at(canvas), batched, read, writable) == 0, "conversion is idempotent");

    put(canvas, sorted_elements_offset, Array{at(sorted), 5, 1});
    expect(write_layer_alpha(at(canvas), batched, read, writable) == 0, "an implausible element array is rejected");
}

} // namespace canvas_hud_tests
