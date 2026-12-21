// encoding.h — CP932 (Shift_JIS) <-> UTF-8 conversion.
//
// Used to match pack entry names: scripts (UTF-8 after charset decoding) ask
// for paths that a Shift_JIS container stores as raw CP932 bytes.
#pragma once
#include <string>

namespace artc {

// Decode CP932 bytes to UTF-8. Returns false on an invalid sequence.
bool ShiftJisToUtf8(const std::string &in, std::string &out);

// Encode a UTF-8 string to CP932. Unmappable code points make it fail.
bool Utf8ToShiftJis(const std::string &in, std::string &out);

// Decode script bytes to UTF-8 per a system.ini CHARSET value. Accepts
// utf-8/utf8 (returned unchanged when already valid) and shift_jis/sjis/
// cp932/ms932; anything else falls back to Shift_JIS (the engine default).
bool DecodeToUtf8(const std::string &bytes, const std::string &charset,
                  std::string &out);

// Project-wide text charset installed at boot (empty = UTF-8/auto).
void SetTextCharset(const std::string &charset);
const std::string &TextCharset();

// Decode one piece of display text to UTF-8. Script sources and runtime
// values may stay CP932 bytes when a title ships Shift_JIS Lua/iet files
// without a system.ini CHARSET (decoding the source itself would corrupt
// CP932 trail bytes such as 0x5C inside Lua string literals). Valid UTF-8
// passes through; otherwise CP932 is decoded; undecodable bytes are kept.
bool DecodeTextToUtf8(const std::string &in, std::string &out);


// CP932-aware byte scanning for .iet/.txt parsers. Script sources stay raw
// CP932 when a title has no system.ini CHARSET; CP932 trail bytes can be
// ASCII syntax characters such as '[' (e.g. ー = 0x81 0x5B) or ']' / '\\'.
// Scanners treat a CP932 double-byte pair as one opaque character so they
// never mistake a trail byte for a bracket. UTF-8 sources must not use the
// CP932 pair table (a trailing UTF-8 byte can lie in the CP932 lead range),
// so each parse/preprocess entry installs a ScriptEncodingGuard that selects
// CP932 only for declared Shift_JIS or non-UTF-8 script bytes.
class ScriptEncodingGuard {
public:
    explicit ScriptEncodingGuard(const std::string &sample);
    ~ScriptEncodingGuard();
    ScriptEncodingGuard(const ScriptEncodingGuard &) = delete;
    ScriptEncodingGuard &operator=(const ScriptEncodingGuard &) = delete;
private:
    bool previous_;
};
size_t ScriptCharLen(const std::string &s, size_t i);
// Next occurrence of `ch` at a character boundary (not inside a CP932 pair).
size_t FindScriptChar(const std::string &s, char ch, size_t from = 0);
// Lead byte of the final character (for "does this line end with ']'?").
char LastScriptChar(const std::string &s);

} // namespace artc
