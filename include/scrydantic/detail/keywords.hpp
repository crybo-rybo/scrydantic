#pragma once

#include <algorithm>
#include <array>
#include <meta>
#include <optional>
#include <scrydantic/annotations.hpp>
#include <scrydantic/detail/constraints.hpp>
#include <scrydantic/detail/json_string.hpp>
#include <scrydantic/detail/model.hpp>
#include <scrydantic/json.hpp>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// The annotations that add a keyword to a schema and do nothing else: neither
// encoding nor decoding reads them. A data member or a class carries them. One
// resolution serves the family checks, which reject what cannot be written, and
// the schema generator, which writes the rest.
namespace scrydantic::detail {

// ---- Annotations -------------------------------------------------------------

// The name a diagnostic gives one of these annotations, or empty for any other.
consteval std::string_view extra_keyword_name(const std::meta::info annotation) {
  if (annotation_matches(annotation, ^^title)) {
    return "scrydantic::title";
  }
  if (annotation_matches(annotation, ^^format)) {
    return "scrydantic::format";
  }
  if (annotation_matches(annotation, ^^deprecated_t)) {
    return "scrydantic::deprecated";
  }
  if (annotation_matches(annotation, ^^keyword)) {
    return "scrydantic::keyword";
  }
  if (annotation_matches(annotation, ^^keyword_string)) {
    return "scrydantic::keyword_string";
  }
  return {};
}

// A keyword or a keyword_string: an annotation that names its own keyword.
consteval bool is_custom_keyword(const std::meta::info annotation) {
  return annotation_matches(annotation, ^^keyword) ||
         annotation_matches(annotation, ^^keyword_string);
}

// A custom keyword, or a shorthand annotation (format, deprecated) that emits a
// fixed JSON Schema keyword and participates in duplicate-key checking with it.
consteval bool is_keyed_extra_annotation(const std::meta::info annotation) {
  return is_custom_keyword(annotation) || annotation_matches(annotation, ^^format) ||
         annotation_matches(annotation, ^^deprecated_t);
}

// The two texts of a custom keyword, read as annotation_text_v reads the one
// text of an annotation that has one.
template <auto Annotation>
inline constexpr static_text keyword_key_v{Annotation.key.text,
                                           sizeof(Annotation.key.text) - 1};

template <auto Annotation>
inline constexpr static_text keyword_value_v{Annotation.value.text,
                                             sizeof(Annotation.value.text) - 1};

consteval std::string_view keyword_text(const std::meta::info annotation,
                                        const std::meta::info variable) {
  const auto text = std::meta::extract<static_text>(
      std::meta::substitute(variable, {std::meta::constant_of(annotation)}));
  return {text.data, text.size};
}

consteval std::string_view keyword_key(const std::meta::info annotation) {
  return keyword_text(annotation, ^^keyword_key_v);
}

// The value a custom keyword has in a schema: the JSON of a keyword without the
// whitespace between its tokens, or the text of a keyword_string as a JSON
// string. Nothing for a keyword whose value is not JSON.
consteval std::optional<std::string> keyword_value(const std::meta::info annotation) {
  const auto text = keyword_text(annotation, ^^keyword_value_v);
  if (annotation_matches(annotation, ^^keyword)) {
    return scrydantic::compact_json(text);
  }
  std::string value{};
  append_json_string(value, text);
  return value;
}

// Every keyword that a schema writer writes of its own accord, in some schema.
// A custom keyword may use none of them, whatever schema it would join: what a
// generated keyword says is the codec's promise, which no annotation changes,
// and one fixed list makes that a rule that no member's type bends. A writer
// that learns a new keyword adds it here.
inline constexpr std::array<std::string_view, 24> reserved_keywords{
    "$defs",
    "$ref",
    "additionalProperties",
    "anyOf",
    "const",
    "default",
    "description",
    "enum",
    "exclusiveMaximum",
    "exclusiveMinimum",
    "items",
    "maxItems",
    "maxLength",
    "maximum",
    "minItems",
    "minLength",
    "minimum",
    "multipleOf",
    "oneOf",
    "pattern",
    "properties",
    "required",
    "title",
    "type",
};

consteval std::string_view extra_annotation_key(const std::meta::info annotation) {
  if (annotation_matches(annotation, ^^format)) {
    return "format";
  }
  if (annotation_matches(annotation, ^^deprecated_t)) {
    return "deprecated";
  }
  return keyword_key(annotation);
}

consteval std::string custom_keyword_problem(const std::meta::info annotation,
                                             const std::string_view key) {
  const auto shown = "the key \"" + owned_text(key) + "\"";
  if (key.empty()) {
    return "carries a keyword annotation with an empty key";
  }
  if (!keyword_value(annotation)) {
    return "carries a scrydantic::keyword with " + shown +
           " whose value is not one JSON value";
  }
  if (std::ranges::contains(reserved_keywords, key)) {
    return "carries a keyword annotation with " + shown +
           ", which Scrydantic writes itself; an annotation cannot replace a "
           "generated keyword";
  }
  return {};
}

// Why the schema of `entity`, a data member, class, or enum, cannot state what
// these annotations of it say; empty when it can. The text follows the entity's
// name.
consteval std::string extra_keywords_problem(const std::meta::info entity) {
  if (annotation_count(entity, ^^title) > 1) {
    return "has more than one scrydantic::title annotation";
  }
  std::vector<std::string_view> keys{};
  for (const auto annotation : std::meta::annotations_of(entity)) {
    if (!is_keyed_extra_annotation(annotation)) {
      continue;
    }
    const auto key = extra_annotation_key(annotation);
    if (is_custom_keyword(annotation)) {
      if (auto reason = custom_keyword_problem(annotation, key); !reason.empty()) {
        return reason;
      }
    }
    if (std::ranges::contains(keys, key)) {
      return "has more than one keyword annotation with the key \"" + owned_text(key) +
             "\"";
    }
    keys.push_back(key);
  }
  return {};
}

// The keywords that these annotations of `entity` add to its schema, in no
// particular order. Only an entity that has passed extra_keywords_problem gets
// here, so each value is JSON.
consteval std::vector<schema_keyword> extra_keywords(const std::meta::info entity) {
  std::vector<schema_keyword> keywords{};
  for (const auto annotation : std::meta::annotations_of(entity)) {
    if (annotation_matches(annotation, ^^title)) {
      std::string value{};
      append_json_string(value, annotation_text(annotation));
      keywords.push_back({.key = "title", .value = std::move(value)});
    } else if (annotation_matches(annotation, ^^format)) {
      std::string value{};
      append_json_string(value, annotation_text(annotation));
      keywords.push_back({.key = "format", .value = std::move(value)});
    } else if (annotation_matches(annotation, ^^deprecated_t)) {
      keywords.push_back({.key = "deprecated", .value = "true"});
    } else if (is_custom_keyword(annotation)) {
      keywords.push_back({.key = owned_text(keyword_key(annotation)),
                          .value = keyword_value(annotation).value()});
    }
  }
  return keywords;
}

} // namespace scrydantic::detail
