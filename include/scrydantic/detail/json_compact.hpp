#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <iterator>
#include <optional>
#include <scrydantic/detail/json_number.hpp>
#include <scrydantic/detail/json_utf.hpp>
#include <string>
#include <string_view>
#include <utility>

// Constexpr JSON compaction, shared by the public scrydantic::compact_json()
// and compile-time scrydantic::keyword values. It checks the same grammar,
// UTF-8, finite-double range, and nesting-depth rules that JsonView::parse()
// checks, while dropping only whitespace between tokens: object key order,
// duplicate members, string escapes, and number spellings stay as written.
namespace scrydantic::detail {

[[nodiscard]] constexpr bool is_json_digit(const char character) noexcept {
  return character >= '0' && character <= '9';
}

// The part of a JSON number before its exponent, as a decimal: its digits
// without leading zeros, with the exponent that its fraction digits give them.
[[nodiscard]] constexpr exact_decimal significand_of(const std::string_view spelling) {
  exact_decimal value{};
  bool in_fraction = false;
  for (const char character : spelling) {
    if (character == '.') {
      in_fraction = true;
    } else if (is_json_digit(character)) {
      if (character != '0' || !value.digits.empty()) {
        value.digits.push_back(character);
      }
      value.exponent -= in_fraction ? 1 : 0;
    }
  }
  return value;
}

// The size of the digits that significand_of() gives, plus its exponent,
// counted without storing a digit; nothing when the part is zero. A number
// needs its digits only next to the largest double and the smallest.
[[nodiscard]] constexpr std::optional<std::int64_t>
significand_top(const std::string_view spelling) noexcept {
  std::int64_t top = 0;
  bool significant = false;
  bool in_fraction = false;
  for (const char character : spelling) {
    if (character == '.') {
      in_fraction = true;
    } else if (is_json_digit(character)) {
      significant = significant || character != '0';
      top += significant ? 1 : 0;
      top -= in_fraction ? 1 : 0;
    }
  }
  if (!significant) {
    return std::nullopt;
  }
  return top;
}

// The exponent of a JSON number, from the text after its `e`. It is read no
// further than a limit that the digits of no text are many enough to offset.
[[nodiscard]] constexpr std::int64_t
exponent_of(const std::string_view spelling) noexcept {
  constexpr std::int64_t limit = 1'000'000'000'000'000;
  std::int64_t exponent = 0;
  for (const char character : spelling) {
    if (is_json_digit(character) && exponent < limit) {
      exponent = (exponent * 10) + (character - '0');
    }
  }
  return spelling.starts_with('-') ? -exponent : exponent;
}

// Whether a number with this JSON spelling rounds to a finite double, and not to
// zero unless it is zero; the parser rejects any other. Its first digit says so
// but next to the largest double and the smallest, where the number is compared
// with the halfway point beyond each, from which a tie rounds to the even
// neighbour: infinity and zero.
[[nodiscard]] constexpr bool rounds_to_finite_double(const std::string_view spelling) {
  const auto split = std::min(spelling.find_first_of("eE"), spelling.size());
  const auto significand = spelling.substr(0, split);
  const auto significand_digits = significand_top(significand);
  if (!significand_digits) {
    return true;
  }
  const auto exponent =
      split < spelling.size() ? exponent_of(spelling.substr(split + 1)) : 0;
  // The value is at least 10^(top - 1) and below 10^top. The largest double is
  // below 10^309, and the smallest above 10^-324.
  const auto top = *significand_digits + exponent;
  if (top > -322 && top <= 308) {
    return true;
  }
  if (top > 309 || top < -323) {
    return false;
  }
  auto value = significand_of(significand);
  value.exponent += static_cast<int>(exponent);
  if (top == 309) {
    constexpr std::uint64_t past_largest = (std::uint64_t{1} << 54U) - 1U;
    return compare(value, dyadic_decimal(past_largest, 970)) < 0;
  }
  return compare(value, dyadic_decimal(1, -1075)) > 0;
}

// Reads JSON from the front of `text`, copying each token to `output` and none
// of the whitespace between tokens. Each read_ function is false where the text
// is not what it reads, and leaves the reader in no particular state.
struct compact_json_reader {
  std::string_view text{};
  std::size_t max_depth{};
  std::size_t position{};
  std::string output{};

  // The next character, or a NUL at the end, which no JSON holds unescaped.
  [[nodiscard]] constexpr char peek() const noexcept {
    return position < text.size() ? text[position] : '\0';
  }

  constexpr void take() { output.push_back(text[position++]); }

  constexpr bool take_if(const char character) {
    if (peek() != character) {
      return false;
    }
    take();
    return true;
  }

  constexpr void skip_whitespace() noexcept {
    while (peek() == ' ' || peek() == '\t' || peek() == '\n' || peek() == '\r') {
      ++position;
    }
  }

  constexpr bool read_word(const std::string_view word) {
    if (!text.substr(position).starts_with(word)) {
      return false;
    }
    output.append(word);
    position += word.size();
    return true;
  }

  constexpr bool read_digits() {
    if (!is_json_digit(peek())) {
      return false;
    }
    while (is_json_digit(peek())) {
      take();
    }
    return true;
  }

  constexpr bool read_number() {
    const auto begin = position;
    take_if('-');
    // A leading zero stands alone.
    if (!take_if('0') && !read_digits()) {
      return false;
    }
    if (take_if('.') && !read_digits()) {
      return false;
    }
    if (take_if('e') || take_if('E')) {
      if (!take_if('+')) {
        take_if('-');
      }
      if (!read_digits()) {
        return false;
      }
    }
    return rounds_to_finite_double(text.substr(begin, position - begin));
  }

  // The four hexadecimal digits of a \u escape.
  constexpr bool read_code_unit(unsigned& unit) {
    unit = 0;
    for (int digit = 0; digit < 4; ++digit) {
      const char character = peek();
      if (is_json_digit(character)) {
        unit = (unit * 16U) + static_cast<unsigned>(character - '0');
      } else if (character >= 'a' && character <= 'f') {
        unit = (unit * 16U) + static_cast<unsigned>(character - 'a') + 10U;
      } else if (character >= 'A' && character <= 'F') {
        unit = (unit * 16U) + static_cast<unsigned>(character - 'A') + 10U;
      } else {
        return false;
      }
      take();
    }
    return true;
  }

  // What follows a backslash. A \u escape of a surrogate is a high one followed
  // at once by a \u escape of a low one.
  constexpr bool read_escape() {
    if (!take_if('u')) {
      constexpr std::string_view short_escapes = "\"\\/bfnrt";
      if (!short_escapes.contains(peek())) {
        return false;
      }
      take();
      return true;
    }
    unsigned unit{};
    if (!read_code_unit(unit) || (unit >= 0xDC00U && unit <= 0xDFFFU)) {
      return false;
    }
    if (unit < 0xD800U || unit > 0xDBFFU) {
      return true;
    }
    unsigned low{};
    return take_if('\\') && take_if('u') && read_code_unit(low) && low >= 0xDC00U &&
           low <= 0xDFFFU;
  }

  constexpr bool read_string() {
    if (!take_if('"')) {
      return false;
    }
    while (true) {
      const char character = peek();
      // A control character, or the end of the text.
      if (static_cast<unsigned char>(character) < 0x20U) {
        return false;
      }
      take();
      if (character == '"') {
        return true;
      }
      if (character == '\\' && !read_escape()) {
        return false;
      }
    }
  }

  // The rest of an array or an object whose opening bracket is `open`, which
  // makes `depth` of them open.
  constexpr bool read_container(const char open, const std::size_t depth) {
    const char close = open == '[' ? ']' : '}';
    take();
    skip_whitespace();
    if (take_if(close)) {
      return true;
    }
    while (true) {
      if (open == '{') {
        skip_whitespace();
        if (!read_string()) {
          return false;
        }
        skip_whitespace();
        if (!take_if(':')) {
          return false;
        }
      }
      if (!read_value(depth)) {
        return false;
      }
      skip_whitespace();
      if (take_if(close)) {
        return true;
      }
      if (!take_if(',')) {
        return false;
      }
    }
  }

  // One value, with `depth` arrays and objects open around it.
  constexpr bool read_value(const std::size_t depth) {
    skip_whitespace();
    switch (peek()) {
    case '{':
    case '[':
      return depth < max_depth && read_container(peek(), depth + 1);
    case '"':
      return read_string();
    case 't':
      return read_word("true");
    case 'f':
      return read_word("false");
    case 'n':
      return read_word("null");
    default:
      return read_number();
    }
  }
};

// `text` without the whitespace between its tokens, when it is exactly one JSON
// value nested at most `max_depth` arrays and objects deep, and otherwise
// nothing.
[[nodiscard]] constexpr std::optional<std::string>
compact_json(const std::string_view text, const std::size_t max_depth) {
  if (!is_utf8(text)) {
    return std::nullopt;
  }
  compact_json_reader reader{.text = text, .max_depth = max_depth};
  reader.skip_whitespace();
  if (reader.position == text.size()) {
    return std::nullopt;
  }
  reader.output.reserve(text.size() - reader.position);
  if (!reader.read_value(0)) {
    return std::nullopt;
  }
  reader.skip_whitespace();
  if (reader.position != text.size()) {
    return std::nullopt;
  }
  return std::move(reader.output);
}

} // namespace scrydantic::detail
