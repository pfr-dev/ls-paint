#include <algorithm>
#include <cmath>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <memory>
#include <utility>
#include <vector>

#include "core/canvas_document.hpp"
#include "core/pixel_buffer.hpp"
#include "drawing/history/history_stack.hpp"
#include "drawing/selection/selection_ops.hpp"
#include "drawing/tools/selection_handles.hpp"
#include "drawing/tools/selection_tool.hpp"
#include "drawing/tools/tool_context.hpp"
#include "engine/cpu/cpu_engine.hpp"
#include "util/math.hpp"

using namespace lsp;

namespace {

int failures = 0;

#define CHECK(cond)                                                     \
    do {                                                                \
        if (!(cond)) {                                                  \
            std::printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #cond); \
            ++failures;                                                 \
        }                                                               \
    } while (0)

PixelBuffer ramp(int width, int height) {
    PixelBuffer pixels(width, height);
    for (int y = 0; y < height; ++y)
        for (int x = 0; x < width; ++x)
            pixels.at(x, y) = {static_cast<std::uint8_t>(10 + x * 20 + y * 10),
                               static_cast<std::uint8_t>(200 - x * 9 - y * 11),
                               static_cast<std::uint8_t>(x * 20 + y * 5),
                               static_cast<std::uint8_t>(60 + (x * 7 + y * 19) % 150)};
    return pixels;
}

struct Fixture {
    CanvasDocument doc{std::make_unique<CpuEngine>(32, 32, kWhite)};
    HistoryStack history{doc};
    Brush brush;
    ColorPair colors;
    SelectionShape shape = SelectionShape::Rectangular;
    ShapeOptions shape_options;
    TextOptions text_options;
    ToolContext ctx{doc, history, brush, colors, shape, shape_options, text_options};

    Fixture() {
        doc.write_block({4, 4}, ramp(8, 8));
        doc.selection().fill_rect({4, 4, 8, 8});
    }
};

RegionMask whole(const PixelBuffer& pixels) {
    return RegionMask::filled(static_cast<std::size_t>(pixels.width()) * pixels.height());
}

bool all_set(const std::vector<std::uint8_t>& mask) {
    return std::ranges::all_of(mask, [](std::uint8_t cell) { return cell != 0; });
}

void test_no_turn_keeps_pixels_and_mask() {
    const PixelBuffer source = ramp(7, 5);
    std::vector<std::uint8_t> cells(35, 1);
    cells[8] = 0;
    cells[20] = 0;
    PixelBuffer expected = source;
    expected.at(8 % 7, 8 / 7) = kTransparent;
    expected.at(20 % 7, 20 / 7) = kTransparent;
    const TurnedBlock turned = turned_block(source, RegionMask(cells), 0.0f);
    CHECK(turned.pixels == expected);
    CHECK(turned.mask == cells);
}

void test_quarter_turns_equal_the_right_angle_transforms() {
    for (const auto [width, height] : {std::pair{5, 3}, std::pair{6, 4}, std::pair{7, 7}, std::pair{8, 2}}) {
        const PixelBuffer source = ramp(width, height);
        const TurnedBlock cw = turned_block(source, whole(source), radians_from_degrees(90.0f));
        const TurnedBlock half = turned_block(source, whole(source), radians_from_degrees(180.0f));
        const TurnedBlock ccw = turned_block(source, whole(source), radians_from_degrees(270.0f));
        CHECK(cw.pixels == source.rotated_90_cw());
        CHECK(half.pixels == source.rotated_180());
        CHECK(ccw.pixels == source.rotated_90_ccw());
        CHECK(all_set(cw.mask) && all_set(half.mask) && all_set(ccw.mask));
    }
}

void test_a_45_degree_turn_grows_the_box_and_leaves_the_corners_unset() {
    const PixelBuffer source = ramp(8, 8);
    const TurnedBlock turned = turned_block(source, whole(source), radians_from_degrees(45.0f));
    CHECK(turned.pixels.width() == 12);
    CHECK(turned.pixels.height() == 12);
    CHECK(turned.mask[grid_index(0, 0, 12)] == 0);
    CHECK(turned.pixels.at(0, 0).a == 0);
    CHECK(turned.mask[grid_index(11, 11, 12)] == 0);
    CHECK(turned.mask[grid_index(6, 6, 12)] == 1);
}

void test_a_uniform_translucent_block_keeps_its_colour_and_alpha() {
    const Rgba8 colour{10, 20, 30, 128};
    const PixelBuffer source(8, 8, colour);
    const TurnedBlock turned = turned_block(source, whole(source), radians_from_degrees(45.0f));
    CHECK(turned.pixels.at(6, 6) == colour);
    bool faded_edge = false;
    for (int y = 0; y < turned.pixels.height(); ++y)
        for (int x = 0; x < turned.pixels.width(); ++x) {
            const Rgba8 pixel = turned.pixels.at(x, y);
            CHECK(pixel.a <= colour.a);
            if (pixel.a == 0) continue;
            CHECK(pixel.r == colour.r && pixel.g == colour.g && pixel.b == colour.b);
            if (pixel.a < colour.a) faded_edge = true;
        }
    CHECK(faded_edge);
    CHECK(turned.pixels.at(0, 0).a == 0);
}

void test_an_opaque_pixel_beside_a_clear_one_keeps_its_own_colour() {
    const Rgba8 opaque{200, 10, 10, 255};
    PixelBuffer source(8, 8, Rgba8{0, 0, 255, 0});
    for (int y = 0; y < 8; ++y)
        for (int x = 0; x < 4; ++x) source.at(x, y) = opaque;
    const TurnedBlock turned = turned_block(source, whole(source), radians_from_degrees(45.0f));
    bool faded_edge = false;
    bool covered_and_clear = false;
    for (int y = 0; y < turned.pixels.height(); ++y)
        for (int x = 0; x < turned.pixels.width(); ++x) {
            if (turned.mask[grid_index(x, y, turned.pixels.width())] == 0) continue;
            const Rgba8 pixel = turned.pixels.at(x, y);
            if (pixel.a == 0) {
                covered_and_clear = true;
                continue;
            }
            CHECK(pixel.r == opaque.r && pixel.g == opaque.g && pixel.b == opaque.b);
            if (pixel.a < opaque.a) faded_edge = true;
        }
    CHECK(faded_edge);
    CHECK(covered_and_clear);
}

void test_the_rotate_handle_reaches_the_same_screen_distance_at_every_zoom() {
    const RectI bounds{40, 40, 20, 20};
    for (const float zoom : {1.0f, 8.0f, 32.0f}) {
        const Point2f anchor = rotate_handle_anchor(bounds, zoom);
        CHECK(rotate_handle_at(bounds, anchor, zoom));
        CHECK(rotate_handle_at(bounds, {anchor.x + (kRotateHandleRadius - 0.5f) / zoom, anchor.y}, zoom));
        CHECK(rotate_handle_at(bounds, {anchor.x, anchor.y - (kRotateHandleRadius - 0.5f) / zoom}, zoom));
        CHECK(!rotate_handle_at(bounds, {anchor.x + (kRotateHandleRadius + 0.5f) / zoom, anchor.y}, zoom));
        CHECK(!rotate_handle_at(bounds, {anchor.x, anchor.y + (kRotateHandleRadius + 0.5f) / zoom}, zoom));
    }
}

void test_the_handle_of_a_mid_canvas_selection_sits_above_its_top_edge() {
    const RectI bounds{40, 40, 20, 20};
    for (const float zoom : {1.0f, 8.0f, 32.0f}) {
        const Point2f anchor = rotate_handle_anchor(bounds, zoom);
        CHECK(std::fabs(anchor.x - 50.0f) < 1e-4f);
        CHECK(std::fabs(anchor.y - (40.0f - kRotateHandleOffset / zoom)) < 1e-4f);
        CHECK(anchor.y < 40.0f);
        CHECK(!rotate_handle_at(bounds, {50.0f, 40.0f}, zoom));
        CHECK(!rotate_handle_at(bounds, {50.0f, 50.0f}, zoom));
    }
}

void test_the_handle_of_a_selection_at_the_top_edge_sits_inside_the_paper() {
    for (const RectI bounds : {RectI{40, 0, 20, 20}, RectI{0, 0, 100, 100}}) {
        for (const float zoom : {1.0f, 8.0f, 32.0f}) {
            const Point2f anchor = rotate_handle_anchor(bounds, zoom);
            CHECK(std::fabs(anchor.y - kRotateHandleRadius / zoom) < 1e-4f);
            CHECK(rotate_handle_at(bounds, anchor, zoom));
            CHECK(!rotate_handle_at(bounds, {anchor.x, anchor.y - (kRotateHandleRadius + 0.5f) / zoom}, zoom));
        }
    }
}

void test_a_shift_drag_of_about_20_degrees_ends_on_15_degrees() {
    Fixture dragged;
    Fixture turned;
    dragged.ctx.shift = true;

    SelectionTool tool;
    tool.on_pointer_down(dragged.ctx, {14, 1}, PointerButton::Primary);
    tool.on_pointer_move(dragged.ctx, {17, 3});
    tool.on_pointer_up(dragged.ctx, {17, 3});

    (void)rotate_contents(turned.doc.snapshot(), turned.doc.selection(), turned.doc.floating(), 15.0f,
                          turned.colors.ink(PointerButton::Secondary));

    CHECK(dragged.doc.floating().has_value());
    CHECK(turned.doc.floating().has_value());
    if (dragged.doc.floating() && turned.doc.floating()) {
        CHECK(std::fabs(dragged.doc.floating()->rotation - 15.0f) < 1e-3f);
        CHECK(*dragged.doc.floating() == *turned.doc.floating());
    }
    CHECK((dragged.doc.selection() == turned.doc.selection()));
}

}

int main() {
    test_no_turn_keeps_pixels_and_mask();
    test_quarter_turns_equal_the_right_angle_transforms();
    test_a_45_degree_turn_grows_the_box_and_leaves_the_corners_unset();
    test_a_uniform_translucent_block_keeps_its_colour_and_alpha();
    test_an_opaque_pixel_beside_a_clear_one_keeps_its_own_colour();
    test_the_rotate_handle_reaches_the_same_screen_distance_at_every_zoom();
    test_the_handle_of_a_mid_canvas_selection_sits_above_its_top_edge();
    test_the_handle_of_a_selection_at_the_top_edge_sits_inside_the_paper();
    test_a_shift_drag_of_about_20_degrees_ends_on_15_degrees();
    if (failures == 0) std::printf("selection rotation tests passed\n");
    return failures == 0 ? 0 : 1;
}
