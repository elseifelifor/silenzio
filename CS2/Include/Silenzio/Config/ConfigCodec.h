#pragma once
// Silenzio - Config/ConfigCodec.h : canonical config text, schema migrations
// and self-contained share codes ("SLZ1-..." base32 with checksum).
//
// Implemented in ConfigCodec.cpp because serialization needs the complete
// OverlayConfig definition from Gui.h while ConfigManager only needs this
// declaration (it never dereferences OverlayConfig itself).

#include <string>

namespace Silenzio {

struct OverlayConfig;

constexpr int kConfigSchemaVersion = 10;
constexpr int kConfigShortCodeLen = 8;

enum class CodecStatus {
    Ok = 0,
    BadPrefix,
    BadBase32,
    UnsupportedVersion,
    Checksum,
    CorruptPayload,
    ParseError
};

// Canonical text form: fixed key order, fixed float formatting. Two configs
// with identical values always produce byte-identical text.
std::string SerializeConfig(const OverlayConfig& cfg);
std::string SerializeConfigForComparison(const OverlayConfig& cfg);

// Parses canonical/legacy text into `out` (starting from defaults). Handles
// migrations from v1..v3. On failure writes a human-readable reason to `error`.
bool ParseConfigText(const std::string& text, OverlayConfig& out, std::string* error = nullptr);

// Self-contained share code: SLZ1-<base32(schema + checksum + rle(text))>.
std::string EncodeConfigCode(const OverlayConfig& cfg);

// Decodes a share code. On failure `error` explains the reason in English.
CodecStatus DecodeConfigCode(const std::string& code, OverlayConfig& out,
                             std::string& error);

const char* CodecStatusName(CodecStatus st);

// Short display/share code (exactly 8 characters, base32, uppercase). Derived
// deterministically from the schema version + checksum of the canonical text,
// so identical settings always produce an identical 8-character code. The full
// SLZ1- code stays the lossless transport and is kept in the config library.
std::string ConfigShortCode(const std::string& fullCode);

// Re-encodes canonical text into a share code. Returns false when the text
// does not parse. Lets ConfigManager stay independent of OverlayConfig's full
// definition (it only needs the forward declaration).
bool EncodeConfigCodeFromText(const std::string& text, std::string& outCode);
bool DecodeConfigCodeToText(const std::string& code, std::string& outText, std::string& error);

// Exposed for tests / diagnostics.
std::string ConfigChecksumHex(const std::string& text);

} // namespace Silenzio
