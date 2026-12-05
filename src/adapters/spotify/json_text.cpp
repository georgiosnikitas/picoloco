#include "adapters/spotify/json_text.hpp"

#include <algorithm>
#include <array>
#include <limits>

namespace picoloco::adapters::spotify {
namespace {

using json_text_detail::Sink;

constexpr char32_t kReplacement = 0xFFFD;
constexpr char32_t kHighSurrogateFirst = 0xD800;
constexpr char32_t kLowSurrogateFirst = 0xDC00;
constexpr char32_t kSurrogateLast = 0xDFFF;
constexpr std::size_t kHexDigits = 4;
// "\uXXXX"
constexpr std::size_t kUnicodeEscapeSize = 2 + kHexDigits;

constexpr bool is_control(char32_t c) { return c < 0x20 || c == 0x7F; }

// A byte that decodes to itself: anything but a quote, a backslash or a
// control character. Bytes of multibyte sequences pass through unchanged.
constexpr bool is_plain(char c) {
  return c != '"' && c != '\\' && !is_control(static_cast<unsigned char>(c));
}

std::optional<char32_t> read_hex4(std::string_view text, std::size_t at) {
  if (text.size() < at + kHexDigits) {
    return std::nullopt;
  }
  char32_t value = 0;
  for (std::size_t i = at; i < at + kHexDigits; ++i) {
    const char c = text[i];
    char32_t digit = 0;
    if (c >= '0' && c <= '9') {
      digit = static_cast<char32_t>(c - '0');
    } else if (c >= 'a' && c <= 'f') {
      digit = static_cast<char32_t>(c - 'a' + 10);
    } else if (c >= 'A' && c <= 'F') {
      digit = static_cast<char32_t>(c - 'A' + 10);
    } else {
      return std::nullopt;
    }
    value = value * 16 + digit;
  }
  return value;
}

// Encodes a code point that is not a surrogate.
std::size_t encode_utf8(char32_t c, std::array<char, 4>& out) {
  const auto byte = [](char32_t value) {
    return static_cast<char>(static_cast<unsigned char>(value));
  };
  if (c < 0x80) {
    out[0] = byte(c);
    return 1;
  }
  if (c < 0x800) {
    out[0] = byte(0xC0 | (c >> 6));
    out[1] = byte(0x80 | (c & 0x3F));
    return 2;
  }
  if (c < 0x10000) {
    out[0] = byte(0xE0 | (c >> 12));
    out[1] = byte(0x80 | ((c >> 6) & 0x3F));
    out[2] = byte(0x80 | (c & 0x3F));
    return 3;
  }
  out[0] = byte(0xF0 | (c >> 18));
  out[1] = byte(0x80 | ((c >> 12) & 0x3F));
  out[2] = byte(0x80 | ((c >> 6) & 0x3F));
  out[3] = byte(0x80 | (c & 0x3F));
  return 4;
}

// Passes the decoded text to `sink` until it returns false, then only checks
// the rest. False for a token that is not a string or has a malformed escape.
bool walk(std::string_view token, Sink sink, void* context) {
  if (token.size() < 2 || token.front() != '"' || token.back() != '"') {
    return false;
  }
  const std::string_view text = token.substr(1, token.size() - 2);
  bool sinking = true;
  const auto emit = [&](std::string_view piece) {
    if (sinking) {
      sinking = sink(context, piece);
    }
  };
  const auto emit_code_point = [&](char32_t c) {
    if (is_control(c)) {
      emit(" ");
      return;
    }
    std::array<char, 4> utf8{};
    emit(std::string_view(utf8.data(), encode_utf8(c, utf8)));
  };

  std::size_t i = 0;
  while (i < text.size()) {
    const std::size_t run_end = static_cast<std::size_t>(
        std::find_if_not(text.begin() + static_cast<std::ptrdiff_t>(i), text.end(), is_plain) -
        text.begin());
    if (run_end > i) {
      emit(text.substr(i, run_end - i));
      i = run_end;
      continue;
    }
    if (text[i] == '"') {
      return false;  // A quote must be escaped.
    }
    if (text[i] != '\\') {
      emit(" ");  // A raw control character.
      ++i;
      continue;
    }
    if (i + 1 >= text.size()) {
      return false;
    }
    const char escape = text[i + 1];
    i += 2;
    switch (escape) {
      case '"':
        emit("\"");
        break;
      case '\\':
        emit("\\");
        break;
      case '/':
        emit("/");
        break;
      case 'b':
      case 'f':
      case 'n':
      case 'r':
      case 't':
        emit(" ");
        break;
      case 'u': {
        const std::optional<char32_t> unit = read_hex4(text, i);
        if (!unit) {
          return false;
        }
        i += kHexDigits;
        char32_t code_point = *unit;
        if (code_point >= kHighSurrogateFirst && code_point < kLowSurrogateFirst) {
          // Pairs only with a low surrogate escape right after it; otherwise
          // whatever follows is decoded on its own.
          const std::optional<char32_t> low =
              i + kUnicodeEscapeSize <= text.size() && text[i] == '\\' && text[i + 1] == 'u'
                  ? read_hex4(text, i + 2)
                  : std::nullopt;
          if (low && *low >= kLowSurrogateFirst && *low <= kSurrogateLast) {
            code_point = 0x10000 + ((code_point - kHighSurrogateFirst) << 10) +
                         (*low - kLowSurrogateFirst);
            i += kUnicodeEscapeSize;
          } else {
            code_point = kReplacement;
          }
        } else if (code_point >= kLowSurrogateFirst && code_point <= kSurrogateLast) {
          code_point = kReplacement;
        }
        emit_code_point(code_point);
        break;
      }
      default:
        return false;
    }
  }
  return true;
}

}  // namespace

std::string_view view_of(struct mg_str text) {
  return text.buf == nullptr ? std::string_view() : std::string_view(text.buf, text.len);
}

std::string_view json_token(struct mg_str json, const char* path) {
  return view_of(mg_json_get_tok(json, path));
}

std::string_view json_token(std::string_view json, const char* path) {
  return json_token(mg_str_n(json.data(), json.size()), path);
}

std::optional<std::string_view> string_text(std::string_view token) {
  if (token.size() < 2 || token.front() != '"' || token.back() != '"') {
    return std::nullopt;
  }
  return token.substr(1, token.size() - 2);
}

std::optional<std::uint32_t> parse_digits(std::string_view text, std::size_t max_digits) {
  if (text.empty() || text.size() > max_digits) {
    return std::nullopt;
  }
  constexpr std::uint64_t kMax = std::numeric_limits<std::uint32_t>::max();
  std::uint64_t value = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') {
      return std::nullopt;
    }
    value = std::min(value * 10 + static_cast<std::uint64_t>(c - '0'), kMax);
  }
  return static_cast<std::uint32_t>(value);
}

std::optional<std::uint32_t> retry_after_s(const mg_http_message& response) {
  constexpr std::size_t kMaxRetryAfterDigits = 9;
  // mg_http_get_header() takes a non-const message but only reads it.
  const struct mg_str* retry_after =
      mg_http_get_header(const_cast<mg_http_message*>(&response), "Retry-After");
  if (retry_after == nullptr) {
    return std::nullopt;
  }
  return parse_digits(view_of(*retry_after), kMaxRetryAfterDigits);
}

std::optional<std::size_t> json_text_size(std::string_view token) {
  std::size_t size = 0;
  const Sink count = [](void* context, std::string_view piece) {
    *static_cast<std::size_t*>(context) += piece.size();
    return true;
  };
  if (!walk(token, count, &size)) {
    return std::nullopt;
  }
  return size;
}

namespace json_text_detail {

void decode(std::string_view token, Sink sink, void* context) {
  static_cast<void>(walk(token, sink, context));
}

}  // namespace json_text_detail

}  // namespace picoloco::adapters::spotify
