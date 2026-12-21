// glyph_atlas_regressions.cpp — persistent glyph raster cache behavior.
//
// Uses the synthetic rectangle-glyph font fixture (tests/data/rectangle.ttf,
// see generate_font.py): 'A' is a solid 600×700 box, so coverage and pixel
// placement are exactly predictable. No commercial font data.

#include "render/glyph_atlas.h"
#include "render/rft_font.h"
#include "stb_truetype.h"

#include <cstdint>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>

#ifndef ARTC_TEST_DATA
#define ARTC_TEST_DATA "data"
#endif

namespace {
int g_failures = 0;
void Check(bool ok, const std::string &what) {
    if (!ok) {
        ++g_failures;
        std::cerr << "FAIL: " << what << "\n";
    }
}
} // namespace

int main() {
    std::ifstream file(std::string(ARTC_TEST_DATA) + "/rectangle.ttf",
                       std::ios::binary);
    Check(bool(file), "open synthetic font");
    if (!file) return 1;
    std::vector<unsigned char> font{std::istreambuf_iterator<char>(file), {}};

    stbtt_fontinfo info;
    const int offset = stbtt_GetFontOffsetForIndex(font.data(), 0);
    Check(offset >= 0, "font offset");
    if (offset < 0 || !stbtt_InitFont(&info, font.data(), offset)) {
        std::cerr << "FAIL: stbtt_InitFont\n";
        return 1;
    }
    const int glyph_a = stbtt_FindGlyphIndex(&info, 'A');
    Check(glyph_a > 0, "glyph index for 'A'");

    // Key.scale is the stbtt font-unit → pixel scale (what SetText gets from
    // stbtt_ScaleForMappingEmToPixels), not the point size.
    const float s32 = stbtt_ScaleForMappingEmToPixels(&info, 32.0f);
    const float s48 = stbtt_ScaleForMappingEmToPixels(&info, 48.0f);

    artc::GlyphAtlas atlas;

    // ---- miss then hit: the same key resolves the same entry, no re-raster ----
    const size_t m0 = atlas.Misses(), h0 = atlas.Hits();
    const artc::GlyphAtlas::Entry *e1 =
        atlas.Lookup(&info, {glyph_a, s32, 0, 0xffffff, 0});
    Check(e1 != nullptr, "first lookup places a cell");
    if (!e1) return 1;
    Check(atlas.Misses() == m0 + 1, "first lookup is a miss");
    const artc::GlyphAtlas::Entry *e1b =
        atlas.Lookup(&info, {glyph_a, s32, 0, 0xffffff, 0});
    Check(e1b == e1, "repeat lookup returns the same entry");
    Check(atlas.Hits() == h0 + 1, "repeat lookup is a hit");
    Check(atlas.Misses() == m0 + 1, "repeat lookup adds no miss");
    Check(e1->w > 0 && e1->h > 0, "'A' cell has extent");

    // ---- the cell actually contains coverage: solid rectangle → an opaque
    // pixel near the cell interior ----
    {
        const auto &page = atlas.Pages()[e1->page];
        const int px = static_cast<int>(e1->u0 * artc::GlyphAtlas::Page::kWidth);
        const int py = static_cast<int>(e1->v0 * artc::GlyphAtlas::Page::kHeight);
        size_t opaque = 0;
        for (int y = 0; y < e1->h; ++y)
            for (int x = 0; x < e1->w; ++x) {
                const size_t off =
                    (static_cast<size_t>(py + y) * artc::GlyphAtlas::Page::kWidth +
                     px + x) * 4;
                if (page.pixels[off + 3] > 250) ++opaque;
            }
        Check(opaque > 0, "cell pixels carry coverage");
    }

    // ---- style variations are distinct cache keys ----
    const artc::GlyphAtlas::Entry *outline =
        atlas.Lookup(&info, {glyph_a, s32, 2, 0xffffff, 0x000000});
    Check(outline != nullptr && outline != e1, "outline variant is a new cell");
    Check(outline->w == e1->w + 4 && outline->h == e1->h + 4,
          "outline padding widens the cell");
    const artc::GlyphAtlas::Entry *bigger =
        atlas.Lookup(&info, {glyph_a, s48, 0, 0xffffff, 0});
    Check(bigger != e1 && bigger->w > e1->w, "scale variant is a new, larger cell");
    const artc::GlyphAtlas::Entry *recolor =
        atlas.Lookup(&info, {glyph_a, s32, 0, 0xff0000, 0});
    Check(recolor != e1, "color variant is a new cell");

    // ---- cells on the same page do not overlap ----
    auto disjoint = [](const artc::GlyphAtlas::Entry *a,
                      const artc::GlyphAtlas::Entry *b) {
        return a->u1 <= b->u0 || b->u1 <= a->u0 || a->v1 <= b->v0 ||
               b->v1 <= a->v0;
    };
    Check(disjoint(e1, outline) && disjoint(e1, recolor) && disjoint(outline, recolor),
          "packed cells are pairwise disjoint");

    // ---- page generation advances on placement only ----
    const uint64_t gen = atlas.Pages()[e1->page].generation;
    atlas.Lookup(&info, {glyph_a, s32, 0, 0xffffff, 0}); // hit
    Check(atlas.Pages()[e1->page].generation == gen, "hit does not touch the page");
    atlas.Lookup(&info, {glyph_a, s32, 1, 0xffffff, 0}); // new placement
    Check(atlas.Pages()[e1->page].generation == gen + 1,
          "placement bumps the page generation");

    // ---- invalidate drops everything; the next lookup re-rasterizes ----
    atlas.Invalidate();
    Check(atlas.Pages().empty(), "invalidate clears pages");
    Check(atlas.Lookup(&info, {glyph_a, s32, 0, 0xffffff, 0}) != nullptr,
          "lookup after invalidate re-places");
    Check(atlas.Misses() == m0 + 6, "post-invalidate lookup is a miss");
    Check(!atlas.WasReset(), "manual invalidate is not an eviction");

    // ---- font identity is part of the key --------------------------------
    // Two active faces may contain the same glyph index with different
    // outlines; cells must not be shared across fonts.
    const auto *font1 = atlas.Lookup(&info, {glyph_a, s32, 0, 0xffffff, 0, 1});
    const auto *font2 = atlas.Lookup(&info, {glyph_a, s32, 0, 0xffffff, 0, 2});
    Check(font1 && font2 && font1 != font2, "same glyph in two fonts gets distinct cells");
    Check(atlas.Lookup(&info, {glyph_a, s32, 0, 0xffffff, 0, 1}) == font1,
          "font keyed lookup hits its own cell");
    Check(atlas.Misses() == m0 + 8, "font variants both miss");

    // ---- pre-rasterized (rft raster font) coverage cells ------------------
    // Same footprint/compositing path as stbtt cells, without a font file.
    {
        const uint8_t patch[4] = {255, 255, 255, 255};
        const auto *rc = atlas.LookupCoverage(patch, 2, 2, -2, -3,
                                              {7, 1.0f, 0, 0xff0000, 0, 9});
        Check(rc != nullptr && rc->w == 2 && rc->h == 2 &&
                  rc->xoff == -2 && rc->yoff == -3,
              "coverage lookup keeps bitmap size and caller offsets");
        const auto *rh = atlas.LookupCoverage(patch, 2, 2, -2, -3,
                                              {7, 1.0f, 0, 0xff0000, 0, 9});
        Check(rh == rc, "coverage lookup caches by key");
        const auto &rp = atlas.Pages()[rc->page];
        const int rx = static_cast<int>(rc->u0 * artc::GlyphAtlas::Page::kWidth);
        const int ry = static_cast<int>(rc->v0 * artc::GlyphAtlas::Page::kHeight);
        const size_t roff = (static_cast<size_t>(ry) * artc::GlyphAtlas::Page::kWidth + rx) * 4;
        Check(rp.pixels[roff] == 255 && rp.pixels[roff + 3] == 255,
              "coverage lookup composites colour and alpha");
    }

    // ---- rft3 container parsing and CP932 slot layout ---------------------
    {
        static const uint8_t kPng2x2[] = {
            0x89,0x50,0x4e,0x47,0x0d,0x0a,0x1a,0x0a,
            0x00,0x00,0x00,0x0d,0x49,0x48,0x44,0x52,
            0x00,0x00,0x00,0x02,0x00,0x00,0x00,0x02,
            0x08,0x00,0x00,0x00,0x00,0x57,0xdd,0x52,0xf8,
            0x00,0x00,0x00,0x0e,0x49,0x44,0x41,0x54,
            0x78,0xda,0x63,0x60,0x70,0x60,0x68,0xf8,0x0f,
            0x00,0x03,0x05,0x01,0xc0,0x53,0x5b,0x15,0x9f,
            0x00,0x00,0x00,0x00,0x49,0x45,0x4e,0x44,0xae,0x42,0x60,0x82};
        const int count = 40;
        const uint32_t first = 4 + count * 8;
        std::vector<uint8_t> rft;
        auto put_le = [&](uint32_t v) {
            rft.push_back(v & 0xFF); rft.push_back((v >> 8) & 0xFF);
            rft.push_back((v >> 16) & 0xFF); rft.push_back((v >> 24) & 0xFF);
        };
        rft.insert(rft.end(), {'r','f','t','3'});
        for (int i = 0; i < count; ++i) {
            put_le(first);
            put_le(sizeof(kPng2x2));
        }
        rft.insert(rft.end(), std::begin(kPng2x2), std::end(kPng2x2));
        artc::RftFont font;
        Check(font.Load(rft, 26) && font.valid(), "parse synthetic rft3 container");
        Check(font.native_size() == 26, "retain native raster size");
        Check(artc::RftFont::SlotForCode(0x0021) == 1, "ASCII '!' slot 1");
        Check(artc::RftFont::SlotForCode(0x007E) == 94, "ASCII '~' slot 94");
        Check(artc::RftFont::SlotForCode(0x00A1) == 95, "Latin-1 0xA1 slot 95");
        Check(artc::RftFont::SlotForCode(0x00DF) == 157, "Latin-1 0xDF slot 157");
        Check(artc::RftFont::SlotForCode(0x824F) == 429, "CP932 ０ slot 429");
        Check(artc::RftFont::SlotForCode(0x82A0) == 510, "CP932 あ slot 510");
        Check(artc::RftFont::SlotForCode(0x8A66) == 2500, "CP932 廓 slot 2500");
        Check(artc::RftFont::SlotForCode(0x9FE2) == 8000, "CP932 溪 slot 8000");
        Check(artc::RftFont::SlotForCode(0xE7F5) == 10000, "CP932 鋏 high-lead slot 10000");
        Check(artc::RftFont::SlotForCode(0xEAA4) == 10687, "CP932 熙 high-lead slot 10687");
        Check(font.GlyphIndex('A') == 33, "Unicode ASCII resolves through cp932");
        int gw = 0, gh = 0;
        Check(font.GlyphSize(33, &gw, &gh) && gw == 2 && gh == 2, "glyph PNG header size");
        artc::RftBitmap bitmap;
        Check(font.Glyph(33, &bitmap) && bitmap.width == 2 && bitmap.height == 2 &&
                  bitmap.alpha.size() == 4 &&
                  bitmap.alpha[0] == 0 && bitmap.alpha[1] == 64 &&
                  bitmap.alpha[2] == 128 && bitmap.alpha[3] == 255,
              "decode grayscale glyph mask");
        std::vector<uint8_t> bad = {'r','f','t','2',0,0,0,0};
        artc::RftFont rejected;
        Check(!rejected.Load(bad, 26), "reject non-rft3 container");
    }

    if (g_failures == 0) std::cout << "glyph_atlas_regressions: ok\n";
    return g_failures == 0 ? 0 : 1;
}
