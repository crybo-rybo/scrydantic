#include <array>
#include <catch2/catch_test_macros.hpp>
#include <cstddef>
#include <optional>
#include <scrydantic/json.hpp>
#include <string>
#include <string_view>

namespace {

using scrydantic::compact_json;
using scrydantic::is_valid_json;
using scrydantic::JsonView;
using scrydantic::max_json_depth;

constexpr bool compacts_to(const std::string_view input,
                           const std::string_view expected) {
  const auto result = compact_json(input);
  return result.has_value() && *result == expected;
}

constexpr std::string nested_arrays(const std::size_t depth) {
  return std::string(depth, '[') + std::string(depth, ']');
}

constexpr std::string nested_objects(const std::size_t depth) {
  std::string text{};
  for (std::size_t level = 0; level < depth; ++level) {
    text += R"({ "k" : )";
  }
  text += "0";
  for (std::size_t level = 0; level < depth; ++level) {
    text += " }";
  }
  return text;
}

constexpr std::string compact_nested_objects(const std::size_t depth) {
  std::string text{};
  for (std::size_t level = 0; level < depth; ++level) {
    text += R"({"k":)";
  }
  text += "0";
  text.append(depth, '}');
  return text;
}

// Compile-time checks proving compact_json() works in plain C++23 constexpr
// evaluation for both valid and invalid inputs, including strings past SSO.
static_assert(compacts_to(" null ", "null"));
static_assert(compacts_to("\ttrue\r\n", "true"));
static_assert(compacts_to("\n false \t", "false"));
static_assert(compacts_to(" { \"z\" : 1.0 , \"a\" : [ 1e3 , -0 , 2.50 ] , \"z\" : 2 } ",
                          R"({"z":1.0,"a":[1e3,-0,2.50],"z":2})"));
static_assert(
    compacts_to(" { \"text\" : \" a \\t\\n \\\" \\\\ \\u0041 \\uD83D\\uDE00 \" } ",
                R"({"text":" a \t\n \" \\ \u0041 \uD83D\uDE00 "})"));
static_assert(compacts_to(" \"caf\xC3\xA9 \xE2\x9C\x93 \xF0\x9F\x98\x80\" ",
                          "\"caf\xC3\xA9 \xE2\x9C\x93 \xF0\x9F\x98\x80\""));
static_assert(compacts_to(" 9007199254740993 ", "9007199254740993"));
static_assert(compacts_to(" 5e-324 ", "5e-324"));
static_assert(compacts_to(" 1.7976931348623157e308 ", "1.7976931348623157e308"));
static_assert(compacts_to(nested_arrays(8), nested_arrays(8)));

static_assert(!compact_json("").has_value());
static_assert(!compact_json(" \t\r\n ").has_value());
static_assert(!compact_json("1 2").has_value());
static_assert(!compact_json("{} trailing").has_value());
static_assert(!compact_json("1e400").has_value());
static_assert(!compact_json("1e-400").has_value());
static_assert(!compact_json(R"("\uD83D")").has_value());
static_assert(!compact_json("\"a\nb\"").has_value());
static_assert(!compact_json("\"\xC3\"").has_value());

} // namespace

TEST_CASE("compact_json removes whitespace between tokens across all JSON forms") {
  CHECK(compact_json(" \t\r\n null \r\n\t ") == "null");
  CHECK(compact_json("\t true \n") == "true");
  CHECK(compact_json("\r\n false ") == "false");
  CHECK(compact_json(" [ \n\t ] ") == "[]");
  CHECK(compact_json(" { \r\n\t } ") == "{}");
  CHECK(compact_json(
            "{\n  \"items\" : [\r\n    1 ,\t 2 ,\n    { \"nested\" : [ ] }\n  ]\n}") ==
        R"({"items":[1,2,{"nested":[]}]})");
}

TEST_CASE("compact_json preserves string whitespace, escapes, and UTF-8 verbatim") {
  constexpr std::string_view input =
      " { \"escaped\" : \" a \\t\\n \\\" \\\\ \\/ \\b\\f\\r \\u0041 \\uD83D\\uDE00 \" "
      ", "
      "\"utf8\" : \" caf\xC3\xA9 \xE2\x9C\x93 \xF0\x9F\x98\x80 \" , "
      "\"del\" : \"\x7F\" , \"empty\" : \"\" } ";
  constexpr std::string_view expected =
      "{\"escaped\":\" a \\t\\n \\\" \\\\ \\/ \\b\\f\\r \\u0041 \\uD83D\\uDE00 \","
      "\"utf8\":\" caf\xC3\xA9 \xE2\x9C\x93 \xF0\x9F\x98\x80 \","
      "\"del\":\"\x7F\",\"empty\":\"\"}";

  const auto compacted = compact_json(input);
  REQUIRE(compacted);
  CHECK(*compacted == expected);
  // Idempotent on already-compact input.
  CHECK(compact_json(*compacted) == *compacted);
}

TEST_CASE("compact_json preserves key order, duplicate keys, and number spellings") {
  constexpr std::string_view input =
      " { \"z\" : 1.0 , \"a\" : 1e3 , \"b\" : -0 , \"a\" : 2.50 , "
      "\"subnormal\" : 5e-324 , \"max\" : 1.7976931348623157e308 , "
      "\"edge_max\" : 1.7976931348623158e308 , \"edge_min\" : 2.5e-324 , "
      "\"big_int\" : 9007199254740993 , \"huge_int\" : 123456789012345678901234567890 "
      ", "
      "\"zero_exp\" : 0.000e-999999999999 } ";
  constexpr std::string_view expected =
      R"({"z":1.0,"a":1e3,"b":-0,"a":2.50,)"
      R"("subnormal":5e-324,"max":1.7976931348623157e308,)"
      R"("edge_max":1.7976931348623158e308,"edge_min":2.5e-324,)"
      R"("big_int":9007199254740993,"huge_int":123456789012345678901234567890,)"
      R"("zero_exp":0.000e-999999999999})";

  const auto compacted = compact_json(input);
  REQUIRE(compacted);
  CHECK(*compacted == expected);

  const auto from_input = JsonView::parse(input);
  const auto from_compacted = JsonView::parse(*compacted);
  REQUIRE(from_input);
  REQUIRE(from_compacted);
  CHECK(from_compacted->to_json().text == from_input->to_json().text);
}

TEST_CASE(
    "compact_json agrees with JsonView::parse and is_valid_json on valid inputs") {
  constexpr std::array<std::string_view, 14> inputs{
      "null",
      " true ",
      "\tfalse\n",
      " 0 ",
      " -0 ",
      " 1.0 ",
      " 1e3 ",
      " 2.50 ",
      " 5e-324 ",
      " 9007199254740993 ",
      R"( "hello  world" )",
      R"( [ 1 , "two" , null , true , { "b" : 2 , "a" : 1 } ] )",
      R"( { "dup" : 1 , "dup" : 2.50 , "nested" : [ ] } )",
      " \r\n\t { \"k\" : \"v\" } \t\r\n ",
  };

  for (const std::string_view input : inputs) {
    CAPTURE(input);
    CHECK(is_valid_json(input));
    const auto compacted = compact_json(input);
    REQUIRE(compacted);
    CHECK(is_valid_json(*compacted));
    const auto parsed_input = JsonView::parse(input);
    const auto parsed_compacted = JsonView::parse(*compacted);
    REQUIRE(parsed_input);
    REQUIRE(parsed_compacted);
    CHECK(parsed_compacted->to_json().text == parsed_input->to_json().text);
    CHECK(compact_json(*compacted) == *compacted);
  }
}

TEST_CASE("compact_json rejects invalid JSON and matches is_valid_json") {
  constexpr std::array<std::string_view, 50> invalid_inputs{
      "",
      " ",
      " \t\r\n ",
      "1 2",
      "true false",
      "{}{}",
      "[1] trailing",
      std::string_view{"1\0", 2},
      "1,",
      "nul",
      "nulll",
      "True",
      "undefined",
      "NaN",
      "Infinity",
      "+1",
      "-",
      "01",
      "-01",
      "1.",
      ".5",
      "1.e3",
      "1e",
      "1e+",
      "0x10",
      "1e400",
      "-1e400",
      "1e-400",
      "1e309",
      "1.7976931348623159e308",
      "1e-324",
      "2.4703282292062327e-324",
      "'text'",
      "\"open",
      "\"\\\"",
      R"("\x41")",
      R"("\u12")",
      R"("\u12G4")",
      R"("\uD83D")",
      R"("\uD83D\u0041")",
      R"("\uDE00")",
      R"("\uDE00\uD83D")",
      "\"line\nbreak\"",
      "\"tab\there\"",
      std::string_view{"\"a\0b\"", 5},
      "\"ctrl\x1f\"",
      "\"\xC3\"",
      "\"\xFF\"",
      "\"\xED\xA0\x80\"",
      "\xEF\xBB\xBFnull",
  };

  for (const std::string_view input : invalid_inputs) {
    CAPTURE(input);
    CHECK_FALSE(is_valid_json(input));
    CHECK_FALSE(JsonView::parse(input));
    CHECK_FALSE(compact_json(input).has_value());
  }
}

TEST_CASE("compact_json enforces max_json_depth") {
  const auto max_arrays = nested_arrays(max_json_depth);
  CHECK(is_valid_json(max_arrays));
  CHECK(compact_json(max_arrays) == max_arrays);

  const auto too_deep_arrays = nested_arrays(max_json_depth + 1);
  CHECK_FALSE(is_valid_json(too_deep_arrays));
  CHECK_FALSE(compact_json(too_deep_arrays).has_value());

  const auto max_objects = nested_objects(max_json_depth);
  CHECK(is_valid_json(max_objects));
  CHECK(compact_json(max_objects) == compact_nested_objects(max_json_depth));

  const auto too_deep_objects = nested_objects(max_json_depth + 1);
  CHECK_FALSE(is_valid_json(too_deep_objects));
  CHECK_FALSE(compact_json(too_deep_objects).has_value());
}
