#include <cstdio>
#include <filesystem>

#include "app/app_controller.hpp"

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

const Rgba8 kRed{255, 0, 0, 255};
const Rgba8 kFill{1, 2, 3, 255};

std::filesystem::path scratch(const char* name) {
    return std::filesystem::temp_directory_path() / name;
}

PixelBuffer picture(Rgba8 hole) {
    PixelBuffer pixels(4, 4, kRed);
    pixels.at(0, 0) = hole;
    return pixels;
}

void write_png(const PixelBuffer& pixels, const std::filesystem::path& path) {
    AppController writer;
    writer.document().restore(pixels);
    const Codec* codec = writer.codecs().writer_for_path(path);
    CHECK(codec != nullptr);
    if (codec != nullptr) CHECK(writer.save_document(path, *codec).ok);
}

void test_open_sets_the_flag_from_alpha() {
    const std::filesystem::path path = scratch("ls_paint_transparent_open.png");
    write_png(picture({0, 0, 0, 128}), path);

    AppController app;
    app.set_keep_transparency(false);
    CHECK(app.open_document(path).ok);
    CHECK(app.document().transparent_background());
    CHECK(app.document().alpha_display());
    CHECK(app.document().snapshot().at(0, 0).a == 128);
    CHECK((app.document().snapshot().at(1, 0) == kRed));
    std::filesystem::remove(path);
}

void test_open_leaves_an_opaque_picture_off() {
    const std::filesystem::path path = scratch("ls_paint_opaque_open.png");
    write_png(picture(kRed), path);

    AppController app;
    app.set_transparent_background(true);
    CHECK(app.open_document(path).ok);
    CHECK(!app.document().transparent_background());
    CHECK(!app.document().alpha_display());
    std::filesystem::remove(path);
}

void test_open_and_new_reset_the_flag() {
    const std::filesystem::path path = scratch("ls_paint_reset_open.png");
    write_png(picture(kTransparent), path);

    AppController app;
    CHECK(app.open_document(path).ok);
    app.set_transparent_background(false);
    CHECK(app.open_document(path).ok);
    CHECK(app.document().transparent_background());
    CHECK(app.new_document().ok);
    CHECK(!app.document().transparent_background());
    std::filesystem::remove(path);
}

void test_override_flips_the_fill_and_keeps_the_pixels() {
    AppController app;
    app.document().restore(picture(kTransparent));
    const PixelBuffer before = app.document().snapshot();

    app.set_transparent_background(true);
    CHECK(app.document().transparent_background());
    CHECK((app.document().vacated(kFill) == kTransparent));
    app.set_transparent_background(false);
    CHECK(!app.document().transparent_background());
    CHECK((app.document().vacated(kFill) == kFill));
    CHECK(app.document().snapshot() == before);
    CHECK(!app.history().is_modified());
}

void test_alpha_display_stays_on_when_the_flag_goes_off() {
    AppController app;
    CHECK(!app.document().alpha_display());
    app.set_transparent_background(true);
    CHECK(app.document().alpha_display());
    app.set_transparent_background(false);
    CHECK(!app.document().transparent_background());
    CHECK(app.document().alpha_display());

    app.invert_colors();
    CHECK(app.history().is_modified());
    app.undo();
    CHECK(app.document().alpha_display());

    CHECK(app.new_document().ok);
    CHECK(!app.document().alpha_display());
}

void test_pasted_alpha_never_reaches_an_opaque_canvas() {
    for (const int size : {2, 12}) {
        AppController app;
        app.document().restore(PixelBuffer(8, 8, kRed));
        app.set_keep_transparency(true);
        PixelBuffer block(size, size, kRed);
        block.at(size - 1, size - 1) = Rgba8{0, 0, 255, 128};
        CHECK(app.paste_image(block).ok);
        app.context().commit_selection();
        CHECK(!has_transparency(app.document().snapshot()));
        CHECK(!app.document().transparent_background());
        CHECK(!app.document().alpha_display());
    }
}

void test_delete_leaves_the_fill_the_flag_picks() {
    for (const bool transparent : {true, false}) {
        AppController app;
        app.document().restore(PixelBuffer(8, 8, kRed));
        app.colors().secondary = kFill;
        app.set_transparent_background(transparent);
        app.document().selection().fill_rect({2, 2, 2, 2});
        app.delete_selection_contents();
        const PixelBuffer after = app.document().snapshot();
        CHECK((after.at(2, 2) == (transparent ? kTransparent : kFill)));
        CHECK((after.at(0, 0) == kRed));
    }
}

void test_canvas_expand_fill_follows_the_flag() {
    for (const bool transparent : {true, false}) {
        AppController app;
        app.document().restore(PixelBuffer(8, 8, kRed));
        app.set_transparent_background(transparent);
        app.resize_canvas(12, 12, kWhite);
        const PixelBuffer after = app.document().snapshot();
        CHECK(after.width() == 12 && after.height() == 12);
        CHECK((after.at(10, 10) == (transparent ? kTransparent : kWhite)));
        CHECK((after.at(0, 0) == kRed));
    }
}

}

int main() {
    test_open_sets_the_flag_from_alpha();
    test_open_leaves_an_opaque_picture_off();
    test_open_and_new_reset_the_flag();
    test_override_flips_the_fill_and_keeps_the_pixels();
    test_alpha_display_stays_on_when_the_flag_goes_off();
    test_pasted_alpha_never_reaches_an_opaque_canvas();
    test_delete_leaves_the_fill_the_flag_picks();
    test_canvas_expand_fill_follows_the_flag();

    std::printf(failures == 0 ? "ALL OK\n" : "%d FAILURES\n", failures);
    return failures == 0 ? 0 : 1;
}
