#include "render/rft_font.h"
#include "util/encoding.h"

// Declarations only: stb_image's implementation is instantiated in
// compositor.cpp (both the GL and the host builds).
#include "render/stb_image.h"

#include <cmath>
#include <cstring>

namespace artc {
namespace {
uint32_t ReadLe32(const uint8_t *p) {
    return static_cast<uint32_t>(p[0]) | (static_cast<uint32_t>(p[1]) << 8) |
           (static_cast<uint32_t>(p[2]) << 16) | (static_cast<uint32_t>(p[3]) << 24);
}
uint32_t ReadBe32(const uint8_t *p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}
bool ValidTrail(unsigned char t) {
    return (t >= 0x40 && t <= 0x7E) || (t >= 0x80 && t <= 0xFC);
}
} // namespace

bool RftFont::Load(std::vector<uint8_t> bytes, int native_size) {
    bytes_ = std::move(bytes);
    spans_.clear();
    bitmaps_.clear();
    sizes_.clear();
    valid_ = false;
    native_size_ = native_size > 0 ? native_size : 0;
    if (bytes_.size() < 12 || std::memcmp(bytes_.data(), "rft3", 4) != 0) return false;
    const uint32_t first = ReadLe32(bytes_.data() + 4);
    if (first < 12 || first > bytes_.size() || (first - 4) % 8 != 0) return false;
    const size_t count = (first - 4) / 8;
    if (count < 2) return false;
    spans_.reserve(count);
    for (size_t i = 0; i < count; ++i) {
        const uint8_t *entry = bytes_.data() + 4 + i * 8;
        const uint32_t off = ReadLe32(entry);
        const uint32_t size = ReadLe32(entry + 4);
        if (uint64_t(off) + size > bytes_.size() || off < first) return false;
        spans_.push_back({off, size});
    }
    valid_ = true;
    return true;
}

int RftFont::SlotForCode(uint16_t code) {
    const unsigned char lead = static_cast<unsigned char>(code >> 8);
    const unsigned char trail = static_cast<unsigned char>(code & 0xFF);
    if (lead == 0) {
        if (trail >= 0x21 && trail <= 0x7E) return trail - 0x20;          // 1..94
        if (trail >= 0xA1 && trail <= 0xDF) return 95 + (trail - 0xA1);   // 95..157
        return 0;
    }
    if (!ValidTrail(trail)) return 0;
    if (lead >= 0x81 && lead <= 0x9F)
        return 158 + (lead - 0x81) * 256 + (trail - 0x40);
    if (lead >= 0xE0 && lead <= 0xFC)
        return 8027 + (lead - 0xE0) * 256 + (trail - 0x40);
    return 0;
}

int RftFont::GlyphIndex(uint32_t codepoint) const {
    if (!valid_) return -1;
    if (codepoint >= 0x21 && codepoint <= 0x7E) {
        const int slot = static_cast<int>(codepoint) - 0x20;
        return slot < static_cast<int>(spans_.size()) ? slot : -1;
    }
    if (codepoint >= 0xA1 && codepoint <= 0xDF) {
        const int slot = 95 + static_cast<int>(codepoint - 0xA1);
        return slot < static_cast<int>(spans_.size()) ? slot : -1;
    }
    // Encode the single code point to CP932 through the project converter.
    uint32_t cp = codepoint;
    std::string utf8;
    if (cp < 0x80) {
        utf8 += static_cast<char>(cp);
    } else if (cp < 0x800) {
        utf8 += static_cast<char>(0xC0 | (cp >> 6));
        utf8 += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
        utf8 += static_cast<char>(0xE0 | (cp >> 12));
        utf8 += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
        utf8 += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
        return -1;
    }
    std::string sjis;
    if (!Utf8ToShiftJis(utf8, sjis) || sjis.empty()) return -1;
    uint16_t code = 0;
    if (sjis.size() == 1) {
        code = static_cast<unsigned char>(sjis[0]);
    } else if (sjis.size() == 2) {
        code = (static_cast<uint16_t>(static_cast<unsigned char>(sjis[0])) << 8) |
               static_cast<uint16_t>(static_cast<unsigned char>(sjis[1]));
    } else {
        return -1;
    }
    const int slot = SlotForCode(code);
    if (slot <= 0 || slot >= static_cast<int>(spans_.size())) return -1;
    return slot;
}

bool RftFont::SpanFor(int slot) const {
    return slot > 0 && slot < static_cast<int>(spans_.size()) &&
           spans_[slot].size >= 8 && spans_[slot].offset + spans_[slot].size <= bytes_.size();
}

bool RftFont::GlyphSize(int slot, int *width, int *height) const {
    if (!SpanFor(slot)) return false;
    auto cached = sizes_.find(slot);
    if (cached != sizes_.end()) {
        if (width) *width = cached->second.first;
        if (height) *height = cached->second.second;
        return true;
    }
    const Span &s = spans_[slot];
    const uint8_t *p = bytes_.data() + s.offset;
    if (s.size < 24 || std::memcmp(p, "\x89PNG\r\n\x1a\n", 8) != 0) return false;
    const int w = static_cast<int>(ReadBe32(p + 16));
    const int h = static_cast<int>(ReadBe32(p + 20));
    if (w < 1 || h < 1 || w > 4096 || h > 4096) return false;
    sizes_[slot] = {w, h};
    if (width) *width = w;
    if (height) *height = h;
    return true;
}

bool RftFont::Decode(int slot, RftBitmap *out) const {
    if (!SpanFor(slot)) return false;
    int w = 0, h = 0, channels = 0;
    const Span &s = spans_[slot];
    unsigned char *pixels = stbi_load_from_memory(
        bytes_.data() + s.offset, static_cast<int>(s.size), &w, &h, &channels, 1);
    if (!pixels) return false;
    if (w < 1 || h < 1 || w > 4096 || h > 4096) {
        stbi_image_free(pixels);
        return false;
    }
    out->width = w;
    out->height = h;
    out->alpha.assign(pixels, pixels + static_cast<size_t>(w) * h);
    stbi_image_free(pixels);
    sizes_[slot] = {w, h};
    return true;
}

bool RftFont::Glyph(int slot, RftBitmap *out) const {
    auto cached = bitmaps_.find(slot);
    if (cached != bitmaps_.end()) {
        if (out) *out = cached->second;
        return true;
    }
    RftBitmap bitmap;
    if (!Decode(slot, &bitmap)) return false;
    auto inserted = bitmaps_.emplace(slot, bitmap);
    if (out) *out = std::move(bitmap);
    return true;
}

} // namespace artc
