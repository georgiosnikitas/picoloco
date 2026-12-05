#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string_view>

#include "core/fixed_string.hpp"
#include "mongoose.h"

namespace picoloco::adapters::spotify {

// Reading Spotify's JSON without allocating. Mongoose finds the tokens; these
// helpers interpret them. Mongoose's own string getters are not used: one
// allocates, and the other turns "\u00XX" into a raw byte and stops at any
// other "\u" escape.

// The text of a Mongoose string; empty for a null one.
std::string_view view_of(struct mg_str text);

// The raw token at `path` (see mg_json_get_tok()): a string keeps its quotes
// and escapes, and null is "null". Empty when the path is missing or the
// JSON is invalid.
std::string_view json_token(struct mg_str json, const char* path);
std::string_view json_token(std::string_view json, const char* path);

// The text between the quotes of a JSON string token, escapes and all, or
// nullopt for any other token.
std::optional<std::string_view> string_text(std::string_view token);

// 1 to `max_digits` decimal digits; values past UINT32_MAX saturate.
std::optional<std::uint32_t> parse_digits(std::string_view text, std::size_t max_digits);

// A response's Retry-After when it is 1 to 9 digits, in seconds; nullopt for
// none or any other form, such as an HTTP date.
std::optional<std::uint32_t> retry_after_s(const mg_http_message& response);

// Decoding a JSON string token, quotes included, into UTF-8 text: every
// escape is decoded, "\uXXXX" with surrogate pairs too, and a lone surrogate
// becomes U+FFFD. U+0000 to U+001F and U+007F, escaped or raw, become a
// space, so the text never holds a NUL or a control character.

// The decoded size in bytes, or nullopt for a token that is not a string or
// has a malformed escape.
std::optional<std::size_t> json_text_size(std::string_view token);

namespace json_text_detail {

// Receives the decoded text piece by piece; returns false to stop.
using Sink = bool (*)(void* context, std::string_view piece);

// Passes the decoded text of a token that json_text_size() accepts to `sink`
// until it returns false.
void decode(std::string_view token, Sink sink, void* context);

}  // namespace json_text_detail

// Appends the decoded text to `out`, cut at a UTF-8 boundary when it does not
// fit. False, with `out` unchanged, for a token that is not a string or has a
// malformed escape.
template <std::size_t N>
bool append_json_text(std::string_view token, core::FixedString<N>& out) {
  if (!json_text_size(token)) {
    return false;
  }
  json_text_detail::decode(
      token,
      [](void* context, std::string_view piece) {
        return static_cast<core::FixedString<N>*>(context)->append(piece);
      },
      &out);
  return true;
}

// Replaces `out` with the decoded text, cut at a UTF-8 boundary when it does
// not fit. False, with `out` empty, for a token that is not a string or has a
// malformed escape.
template <std::size_t N>
bool decode_json_text(std::string_view token, core::FixedString<N>& out) {
  out.clear();
  return append_json_text(token, out);
}

}  // namespace picoloco::adapters::spotify
