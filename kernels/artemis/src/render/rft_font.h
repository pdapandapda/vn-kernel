// rft_font.h — native reader for the `.rft` (rft3) raster font container.
//
// Layout (little-endian):
//   char[4]  "rft3"
//   u32      offset of first data block (the table starts at byte 4 and has
//            (first_offset - 4) / 8 entries of {u32 offset, u32 size})
//   entries[0]  block 0: INI text  "[FONT]\r\nCHARSET = Shift_JIS\r\n..."
//   entries[1..] glyph slots: one grayscale PNG per slot, indexed by the
//               slot number (the entry index).
//
// The slot of a Shift_JIS/CP932 code follows the layout of the original
// font tables: ASCII 0x21..0x7E at slots 1..94, Latin-1 U+00A1..U+00DF at
// 95..157, JIS X 0208 double-byte codes at 256-slot regions starting at 158
// (lead 0x81..0x9F) and continuing at 8027 for lead 0xE0..; unknown slots
// hold a replacement bitmap. Large trailing ranges are unassigned slots.
//
// Each PNG is one glyph: width is the advance (side bearings included),
// height is the line cell (descenders are one row taller), the image top is
// aligned to the line top and the baseline sits at roughly 0.885 of the
// font's pixel size. The compositor converts the grayscale mask into its
// colour/outline glyph atlas like it does for stb_truetype outlines.
#pragma once
#include <cstdint>
#include <string>
#include <unordered_map>
#include <utility>
#include <vector>

namespace artc {

struct RftBitmap {
    int width = 0;
    int height = 0;
    std::vector<uint8_t> alpha;
};

class RftFont {
public:
    RftFont() = default;
    RftFont(const RftFont &) = delete;
    RftFont &operator=(const RftFont &) = delete;

    // Parse the container. `native_size` is the pixel size encoded in the
    // file name (e.g. 26 for FOT-..._26.rft); used for metric scaling.
    bool Load(std::vector<uint8_t> bytes, int native_size);
    bool valid() const { return valid_; }
    int native_size() const { return native_size_; }

    // Raw slot number for a CP932 code (0 when the code has no slot).
    static int SlotForCode(uint16_t cp932);

    // Unicode code point → glyph slot. Returns -1 when the character has no
    // CP932 mapping (or maps beyond the stored table). ASCII space has no
    // glyph and is handled by the compositor's layout.
    int GlyphIndex(uint32_t codepoint) const;

    // Decoded grayscale bitmap for a slot (cached).
    bool Glyph(int slot, RftBitmap *out) const;
    // PNG pixel dimensions without decoding the full image.
    bool GlyphSize(int slot, int *width, int *height) const;

    // Baseline ratio derived from the stored glyphs (ascent / native size).
    static constexpr float kAscentRatio = 0.885f;

private:
    struct Span {
        uint32_t offset = 0;
        uint32_t size = 0;
    };
    bool SpanFor(int slot) const;
    bool Decode(int slot, RftBitmap *out) const;

    std::vector<uint8_t> bytes_;
    std::vector<Span> spans_;
    int native_size_ = 0;
    bool valid_ = false;
    mutable std::unordered_map<int, RftBitmap> bitmaps_;
    mutable std::unordered_map<int, std::pair<int, int>> sizes_;
};

} // namespace artc
