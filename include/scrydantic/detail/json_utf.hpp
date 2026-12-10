#pragma once

#include <cstddef>
#include <string_view>

// The one definition of well-formed UTF-8 that the JSON core, compact_json(),
// and the reflected codec share.
namespace scrydantic::detail {

// A UTF-8 lead byte's sequence length and the range its second byte must fall
// in (Unicode Table 3-7, "Well-Formed UTF-8 Byte Sequences"). Length zero marks
// a byte that cannot start a sequence: a continuation byte, an overlong lead
// (C0, C1), or one beyond U+10FFFF (F5 and up).
struct utf8_lead {
  std::size_t length{};
  unsigned int low{};
  unsigned int high{};
};

// The sequence that `byte`, which is not ASCII, starts.
[[nodiscard]] constexpr utf8_lead utf8_lead_of(const unsigned char byte) noexcept {
  if (byte < 0xC2U) {
    return {};
  }
  if (byte <= 0xDFU) {
    return {.length = 2, .low = 0x80U, .high = 0xBFU};
  }
  if (byte <= 0xEFU) {
    // E0 would be overlong below A0; ED above 9F encodes a surrogate.
    return {.length = 3,
            .low = byte == 0xE0U ? 0xA0U : 0x80U,
            .high = byte == 0xEDU ? 0x9FU : 0xBFU};
  }
  if (byte <= 0xF4U) {
    // F0 would be overlong below 90; F4 above 8F is past U+10FFFF.
    return {.length = 4,
            .low = byte == 0xF0U ? 0x90U : 0x80U,
            .high = byte == 0xF4U ? 0x8FU : 0xBFU};
  }
  return {};
}

// Whether the first `length` bytes of `sequence`, its lead byte among them,
// follow the lead as `expected` requires.
[[nodiscard]] constexpr bool utf8_follows(const char* const sequence,
                                          const utf8_lead& expected,
                                          const std::size_t length) noexcept {
  if (length < 2) {
    return true;
  }
  const auto second = static_cast<unsigned char>(sequence[1]);
  if (second < expected.low || second > expected.high) {
    return false;
  }
  for (std::size_t index = 2; index < length; ++index) {
    const auto continuation = static_cast<unsigned char>(sequence[index]);
    if (continuation < 0x80U || continuation > 0xBFU) {
      return false;
    }
  }
  return true;
}

// The length of the well-formed UTF-8 sequence that starts `text`, whose first
// byte is not ASCII, or zero when `text` starts with none.
[[nodiscard]] constexpr std::size_t
utf8_sequence_length(const std::string_view text) noexcept {
  const auto expected = utf8_lead_of(static_cast<unsigned char>(text.front()));
  if (expected.length == 0 || text.size() < expected.length ||
      !utf8_follows(text.data(), expected, expected.length)) {
    return 0;
  }
  return expected.length;
}

// Whether `text` is well-formed UTF-8: what a JSON string may hold. Usable at
// compile time, for compact_json() and the keys, tags, and enumerator names the
// codec writes.
[[nodiscard]] constexpr bool is_utf8(std::string_view text) noexcept {
  while (!text.empty()) {
    std::size_t length = 1;
    if (static_cast<unsigned char>(text.front()) >= 0x80U) {
      length = utf8_sequence_length(text);
      if (length == 0) {
        return false;
      }
    }
    text.remove_prefix(length);
  }
  return true;
}

} // namespace scrydantic::detail
