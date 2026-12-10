#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <meta>
#include <optional>
#include <scrydantic/detail/constraints.hpp>
#include <scrydantic/detail/defaults.hpp>
#include <scrydantic/detail/json_number.hpp>
#include <scrydantic/detail/json_string.hpp>
#include <scrydantic/detail/keywords.hpp>
#include <scrydantic/detail/meta.hpp>
#include <scrydantic/detail/model.hpp>
#include <scrydantic/field_descriptor.hpp>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// Schema generation is a consteval function of a type's reflection. It runs only
// for types the SupportedValue check has admitted.
//
// A schema is one tree written in place, as many model APIs handle "$ref" poorly
// or not at all, except where a type contains itself. Each aggregate form that
// can contain itself (definitions_of) is written once under the root's "$defs"
// and referred to elsewhere as {"$ref":"#/$defs/<name>"}. A root that contains
// itself stays the root and refers to itself as {"$ref":"#"}, rather than moving
// into "$defs" behind a root "$ref": the root then keeps its own keywords, such
// as the "type":"object" that tool APIs require of an input schema, and a schema
// whose only recursion is its root needs no "$defs" at all.
namespace scrydantic::detail {

using schema_keywords = std::vector<schema_keyword>;

// The nodes a schema refers to rather than writes in place. A root node is
// written in place once, as the root, so meeting it again means recursion. Each
// definition has a name of its own, which the SupportedValue check has ensured.
struct schema_references {
  std::optional<schema_node> root{};
  std::vector<schema_node> definitions{};
};

// Writes one schema, `{"key":value,...}`, with its keywords in the sorted order
// that canonical JSON has. Every writer below gathers the keywords of its own
// shape with those its caller hands it and ends here, so where a keyword stands
// never depends on which others a schema happens to have. No two of them share
// a key: a writer's own differ, and a custom keyword may use none of them
// (reserved_keywords).
consteval void append_schema_object(std::vector<char>& output,
                                    schema_keywords keywords) {
  std::ranges::sort(keywords, {}, &schema_keyword::key);
  if (std::ranges::adjacent_find(keywords, {}, &schema_keyword::key) !=
      keywords.end()) {
    // Unreachable while reserved_keywords lists every keyword a writer adds.
    throw std::meta::exception(u8"schema generation wrote one keyword twice", ^^::);
  }
  output.push_back('{');
  bool first = true;
  for (const auto& keyword : keywords) {
    if (!first) {
      output.push_back(',');
    }
    append_json_string(output, keyword.key);
    output.push_back(':');
    append_json_literal(output, keyword.value);
    first = false;
  }
  output.push_back('}');
}

// `text` as a JSON string: the value of a keyword such as "type".
consteval std::string string_value(const std::string_view text) {
  std::string literal{};
  append_json_string(literal, text);
  return literal;
}

// The keyword whose value is the JSON that `write` appends.
template <typename Write>
consteval schema_keyword written_keyword(std::string key, const Write& write) {
  std::vector<char> value{};
  write(value);
  return {.key = std::move(key), .value = std::string(value.begin(), value.end())};
}

consteval void append_schema(std::vector<char>& output, std::meta::info type,
                             const schema_keywords& member,
                             const schema_keywords& value,
                             const schema_references& references,
                             bool in_sequence_items = false);

consteval void append_typed_schema(std::vector<char>& output,
                                   const std::string_view type,
                                   schema_keywords keywords) {
  keywords.push_back({.key = "type", .value = string_value(type)});
  append_schema_object(output, std::move(keywords));
}

// An integer has one lower and one upper bound: the constraints' where they set
// one, which a valid constraint keeps within the type, and the type's own where
// they do not.
consteval void append_integer_schema(std::vector<char>& output,
                                     const std::meta::info type,
                                     schema_keywords keywords) {
  const auto bounded = [&keywords](const std::string_view inclusive,
                                   const std::string_view exclusive) {
    return std::ranges::any_of(keywords, [&](const schema_keyword& keyword) {
      return keyword.key == inclusive || keyword.key == exclusive;
    });
  };
  const auto numeric = numeric_type_of(type);
  if (!bounded("minimum", "exclusiveMinimum")) {
    keywords.push_back(
        {.key = "minimum",
         .value = bound_text(integer_bound(true, numeric.lowest_magnitude))});
  }
  if (!bounded("maximum", "exclusiveMaximum")) {
    keywords.push_back({.key = "maximum", .value = decimal(numeric.maximum)});
  }
  append_typed_schema(output, "integer", std::move(keywords));
}

// The value of an enum's "enum" keyword: the names of its enumerators.
consteval void append_enumerator_names(std::vector<char>& output,
                                       const std::meta::info type) {
  output.push_back('[');
  bool first = true;
  for (const auto enumerator : std::meta::enumerators_of(type)) {
    if (!first) {
      output.push_back(',');
    }
    append_json_string(output, json_name_of(enumerator));
    first = false;
  }
  output.push_back(']');
}

// Merges a class or enum's own description, title, format, deprecated, and
// custom keywords into `keywords`, letting any key that `keywords` (from a
// member) already states win.
consteval void append_type_keywords(schema_keywords& keywords,
                                    const std::meta::info type) {
  if (const auto text = annotated_text(type, ^^description);
      text && !std::ranges::contains(keywords, std::string_view{"description"},
                                     &schema_keyword::key)) {
    keywords.push_back({.key = "description", .value = string_value(*text)});
  }
  for (auto& keyword : extra_keywords(type)) {
    if (!std::ranges::contains(keywords, keyword.key, &schema_keyword::key)) {
      keywords.push_back(std::move(keyword));
    }
  }
}

// Whether any enumerator of `type` carries a scrydantic::title annotation.
consteval bool has_titled_enumerators(const std::meta::info type) {
  for (const auto enumerator : std::meta::enumerators_of(type)) {
    if (has_annotation(enumerator, ^^title)) {
      return true;
    }
  }
  return false;
}

// The value of a titled enum's "oneOf" or "anyOf" keyword: one schema object
// per enumerator, carrying "const" and, where annotated, "title".
consteval void append_titled_enumerators(std::vector<char>& output,
                                         const std::meta::info type) {
  output.push_back('[');
  bool first = true;
  for (const auto enumerator : std::meta::enumerators_of(type)) {
    if (!first) {
      output.push_back(',');
    }
    schema_keywords entry{};
    entry.push_back({.key = "const", .value = string_value(json_name_of(enumerator))});
    if (const auto label = annotated_text(enumerator, ^^title)) {
      entry.push_back({.key = "title", .value = string_value(*label)});
    }
    append_schema_object(output, std::move(entry));
    first = false;
  }
  output.push_back(']');
}

consteval void append_enum_schema(std::vector<char>& output, const std::meta::info type,
                                  schema_keywords keywords,
                                  const bool in_sequence_items = false) {
  append_type_keywords(keywords, type);
  // A titled enum takes the shapes that MCP elicitation forms name for titled
  // single and multiple choice: "oneOf" for a value and "anyOf" directly under
  // a sequence's "items". MCP's multi-select "items" has no "type"; keeping
  // "type":"string" there says more and is still valid JSON Schema.
  if (has_titled_enumerators(type)) {
    keywords.push_back(written_keyword(in_sequence_items ? "anyOf" : "oneOf",
                                       [type](std::vector<char>& entries) {
                                         append_titled_enumerators(entries, type);
                                       }));
  } else {
    keywords.push_back(written_keyword("enum", [type](std::vector<char>& names) {
      append_enumerator_names(names, type);
    }));
  }
  append_typed_schema(output, "string", std::move(keywords));
}

// A fixed-size array's size is its only item bound; the checks admit no items
// constraint on one. The element's schema may be a "$ref"; the item bounds sit
// beside "items", not inside it. A titled enum directly under "items" uses
// "anyOf" in place of "oneOf".
consteval void append_sequence_schema(std::vector<char>& output,
                                      const std::meta::info type,
                                      schema_keywords keywords,
                                      const schema_references& references) {
  keywords.push_back(written_keyword("items", [&](std::vector<char>& items) {
    append_schema(items, element_of(type), {}, {}, references, true);
  }));
  if (kind_of(type) == value_kind::array) {
    const auto size = decimal(array_size_of(type));
    keywords.push_back({.key = "maxItems", .value = size});
    keywords.push_back({.key = "minItems", .value = size});
  }
  append_typed_schema(output, "array", std::move(keywords));
}

// A map is an object that declares no member: any key is allowed, and the value
// under each has the mapped type's schema, which may be a "$ref". The checks
// admit no constraint on a map, so it takes no keywords.
consteval void append_map_schema(std::vector<char>& output, const std::meta::info type,
                                 schema_keywords keywords,
                                 const schema_references& references) {
  keywords.push_back(
      written_keyword("additionalProperties", [&](std::vector<char>& values) {
        append_schema(values, mapped_of(type), {}, {}, references);
      }));
  append_typed_schema(output, "object", std::move(keywords));
}

// The property a tagged alternative's schema gains under its tag key.
consteval void append_tag_property(std::vector<char>& output,
                                   const std::meta::info alternative) {
  append_json_string(output, tag_key_of(alternative));
  append_json_literal(output, ":{\"enum\":[");
  append_json_string(output, *tag_of(alternative));
  append_json_literal(output, "],\"type\":\"string\"}");
}

// What a member's schema states about the member, whatever value it holds: its
// description, and the default it has when its key is absent. An optional
// member's schema states them beside the "anyOf", where null is a value too, and
// a reference beside the "$ref".
//
// A member has a default when decoding leaves it as its initializer set it: it
// has an initializer, and skip_null does not cover it, since the absence of a
// member that skip_null covers decodes as disengaged whatever its initializer.
// The default is the program's own value, so nothing holds it to the member's
// constraints, as nothing holds an absent member to them when decoding.
consteval schema_keywords member_keywords(const field_layout& field) {
  schema_keywords keywords{};
  if (const auto text = annotated_text(field.member, ^^description)) {
    keywords.push_back({.key = "description", .value = string_value(*text)});
  }
  // A field of a flattened member takes its default from the class that declares
  // it. Where the flattened member has an initializer of its own, that one
  // decides the value instead, and the schema states none.
  const bool overridden = std::ranges::any_of(
      std::span{field.path, field.depth}, std::meta::has_default_member_initializer);
  if (!field.required && !field.omit_null && !overridden) {
    if (const auto text = default_of(field.member); !text.empty()) {
      keywords.push_back({.key = "default", .value = owned_text(text)});
    }
  }
  return keywords;
}

// What a member's schema states about the value it holds: the keywords of its
// constraints, its title, and its custom keywords. An optional member's schema
// states them of the engaged value, inside the "anyOf".
consteval schema_keywords value_keywords(const std::meta::info member) {
  auto keywords = constraint_keywords(member);
  keywords.append_range(extra_keywords(member));
  return keywords;
}

// The schema of one field: the value of its key in its object's `properties`.
// fields_v publishes a field's schema from here too, so the two cannot differ.
consteval void append_field_schema(std::vector<char>& output, const field_layout& field,
                                   const schema_references& references) {
  append_schema(output, value_type_of(field.member), member_keywords(field),
                value_keywords(field.member), references);
}

// Writes the `properties` members, or with `required_only` the `required` names,
// merging the tag key of a tagged node into its sorted position. The tag is
// required but of the alternative that an object without it is read as, whose
// schema keeps the property and leaves its key out of `required`.
consteval void append_object_keys(std::vector<char>& output, const schema_node node,
                                  const bool required_only,
                                  const schema_references& references) {
  const auto key_of_tag = tag_key_of(node.type);
  bool first = true;
  bool tag_pending = node.tagged && !(required_only && is_default_tagged(node.type));
  const auto separate = [&output, &first] {
    if (!first) {
      output.push_back(',');
    }
    first = false;
  };
  const auto flush_tag = [&](const bool before) {
    if (tag_pending && before) {
      separate();
      if (required_only) {
        append_json_string(output, key_of_tag);
      } else {
        append_tag_property(output, node.type);
      }
      tag_pending = false;
    }
  };
  for (const auto& field : fields_of(node.type)) {
    flush_tag(field.key_view() > key_of_tag);
    if (required_only && !field.required) {
      continue;
    }
    separate();
    append_json_string(output, field.key_view());
    if (!required_only) {
      output.push_back(':');
      append_field_schema(output, field, references);
    }
  }
  flush_tag(true);
}

// An aggregate's own schema, which a definition and the root write in place.
// The class's title and custom keywords stand on it wherever it is written, but
// for one that `keywords`, a member's, already state: what a member says of its
// own value is the more specific.
consteval void append_object_schema(std::vector<char>& output, const schema_node node,
                                    schema_keywords keywords,
                                    const schema_references& references) {
  append_type_keywords(keywords, node.type);
  keywords.push_back({.key = "additionalProperties", .value = "false"});
  keywords.push_back(written_keyword("properties", [&](std::vector<char>& properties) {
    properties.push_back('{');
    append_object_keys(properties, node, false, references);
    properties.push_back('}');
  }));
  keywords.push_back(written_keyword("required", [&](std::vector<char>& required) {
    required.push_back('[');
    append_object_keys(required, node, true, references);
    required.push_back(']');
  }));
  append_typed_schema(output, "object", std::move(keywords));
}

// A member's keywords stand beside the "$ref" to its type. JSON Schema 2019-09
// and later apply a keyword beside "$ref"; draft-07 ignores it, which loses the
// annotation alone, since a reference carries no other keyword. Wrapping the
// reference in "allOf" would keep a description for draft-07 too, at the cost of
// a keyword that model APIs support less widely than "$ref".
consteval void append_reference(std::vector<char>& output,
                                const std::string_view target,
                                schema_keywords keywords) {
  keywords.push_back({.key = "$ref", .value = string_value(target)});
  append_schema_object(output, std::move(keywords));
}

consteval void append_node(std::vector<char>& output, const schema_node node,
                           schema_keywords keywords,
                           const schema_references& references) {
  if (references.root == node) {
    return append_reference(output, "#", std::move(keywords));
  }
  if (std::ranges::contains(references.definitions, node)) {
    return append_reference(output, "#/$defs/" + definition_name(node).value(),
                            std::move(keywords));
  }
  append_object_schema(output, node, std::move(keywords), references);
}

// The schema of each alternative, in alternative order: a tagged one's object
// with its tag, null for a std::monostate, and any other's as its type has it
// anywhere. An integer and a floating-point alternative overlap, as a JSON
// integer is valid against both, which "anyOf" allows and decoding settles.
consteval void append_alternatives(std::vector<char>& output,
                                   const std::meta::info variant,
                                   const schema_references& references) {
  bool first = true;
  for (const auto alternative : alternatives_of(variant)) {
    if (!first) {
      output.push_back(',');
    }
    if (is_tagged_alternative(alternative)) {
      append_node(output, {.type = plain_type(alternative), .tagged = true}, {},
                  references);
    } else if (alternative_kind_of(alternative) == alternative_kind::null) {
      append_typed_schema(output, "null", {});
    } else {
      append_schema(output, alternative, {}, {}, references);
    }
    first = false;
  }
}

// An optional variant joins null to the variant's own anyOf rather than nesting one
// anyOf inside another. Constraints bound the engaged value, so their keywords go
// to its schema, and null stays allowed. So do a title and a custom keyword, but
// for an optional variant's, which have no schema apart from the joined anyOf to
// go to.
consteval void append_optional_schema(std::vector<char>& output,
                                      const std::meta::info type,
                                      schema_keywords member,
                                      const schema_keywords& value,
                                      const schema_references& references) {
  const auto element = owned_type(element_of(type));
  member.push_back(written_keyword("anyOf", [&](std::vector<char>& schemas) {
    schemas.push_back('[');
    if (kind_of(element) == value_kind::variant) {
      append_alternatives(schemas, element, references);
    } else {
      append_schema(schemas, element, {}, value, references);
    }
    append_json_literal(schemas, ",{\"type\":\"null\"}]");
  }));
  if (kind_of(element) == value_kind::variant) {
    member.append_range(value);
  }
  append_schema_object(output, std::move(member));
}

consteval void append_variant_schema(std::vector<char>& output,
                                     const std::meta::info type,
                                     schema_keywords keywords,
                                     const schema_references& references) {
  keywords.push_back(written_keyword("anyOf", [&](std::vector<char>& schemas) {
    schemas.push_back('[');
    append_alternatives(schemas, type, references);
    schemas.push_back(']');
  }));
  append_schema_object(output, std::move(keywords));
}

consteval void append_missing_keywords(schema_keywords& target,
                                       schema_keywords source) {
  for (auto& keyword : source) {
    if (!std::ranges::contains(target, keyword.key, &schema_keyword::key)) {
      target.push_back(std::move(keyword));
    }
  }
}

// Writes the schema of a transparent wrapper as its sole data member's schema,
// merging outer member metadata, the wrapper class's own metadata, and the
// inner member's constraints and metadata (outermost wins on duplicate keys).
consteval void append_transparent_schema(std::vector<char>& output,
                                         const std::meta::info type,
                                         schema_keywords member, schema_keywords value,
                                         const schema_references& references,
                                         const bool in_sequence_items = false) {
  const auto inner = transparent_member_of(type);
  const auto add_description = [&](const std::meta::info entity) {
    if (const auto text = annotated_text(entity, ^^description);
        text &&
        !std::ranges::contains(member, std::string_view{"description"},
                               &schema_keyword::key) &&
        !std::ranges::contains(value, std::string_view{"description"},
                               &schema_keyword::key)) {
      member.push_back({.key = "description", .value = string_value(*text)});
    }
  };
  add_description(type);
  add_description(inner);
  append_missing_keywords(value, extra_keywords(type));
  append_missing_keywords(value, value_keywords(inner));
  append_schema(output, value_type_of(inner), member, value, references,
                in_sequence_items);
}

// `member` is what the schema states about a member whatever it holds, and
// `value` what it states about the value held. Only an optional tells the two
// apart, stating `member` beside its "anyOf" and `value` inside it. An indirect
// is the value it owns, so both go to that value's schema. `in_sequence_items`
// holds while directly under a sequence's "items" (through indirect and
// transparent wrappers), where a titled enum uses "anyOf" in place of "oneOf".
consteval void append_schema(std::vector<char>& output, const std::meta::info reflected,
                             const schema_keywords& member,
                             const schema_keywords& value,
                             const schema_references& references,
                             const bool in_sequence_items) {
  const auto type = plain_type(reflected);
  auto keywords = member;
  keywords.append_range(value);
  switch (kind_of(type)) {
  case value_kind::boolean:
    return append_typed_schema(output, "boolean", std::move(keywords));
  case value_kind::integer:
    return append_integer_schema(output, type, std::move(keywords));
  case value_kind::floating:
    return append_typed_schema(output, "number", std::move(keywords));
  case value_kind::string:
    return append_typed_schema(output, "string", std::move(keywords));
  case value_kind::json:
    // A Json holds any JSON value, so its schema is the empty one, which accepts
    // every value, with whatever its member states beside it.
    return append_schema_object(output, std::move(keywords));
  case value_kind::enumeration:
    return append_enum_schema(output, type, std::move(keywords), in_sequence_items);
  case value_kind::optional:
    return append_optional_schema(output, type, member, value, references);
  case value_kind::indirect:
    return append_schema(output, element_of(type), member, value, references,
                         in_sequence_items);
  case value_kind::vector:
  case value_kind::array:
    return append_sequence_schema(output, type, std::move(keywords), references);
  case value_kind::map:
    return append_map_schema(output, type, std::move(keywords), references);
  case value_kind::variant:
    return append_variant_schema(output, type, std::move(keywords), references);
  case value_kind::transparent:
    return append_transparent_schema(output, type, member, value, references,
                                     in_sequence_items);
  case value_kind::aggregate:
    return append_node(output, {.type = type, .tagged = false}, std::move(keywords),
                       references);
  default:
    // Unreachable: the SupportedValue check admits no other kind.
    throw std::meta::exception(u8"schema generation reached a type "
                               u8"outside SupportedValue",
                               type);
  }
}

// The value of the root's "$defs": each definition's schema under its name.
consteval void append_definitions(std::vector<char>& output,
                                  const schema_references& references) {
  output.push_back('{');
  bool first = true;
  for (const auto node : references.definitions) {
    if (!first) {
      output.push_back(',');
    }
    append_json_string(output, definition_name(node).value());
    output.push_back(':');
    append_object_schema(output, node, {}, references);
    first = false;
  }
  output.push_back('}');
}

consteval std::string_view static_schema(const std::vector<char>& text) {
  return {std::define_static_string(text), text.size()};
}

// What a schema of `type` refers to rather than writes in place.
consteval schema_references references_of(const std::meta::info type) {
  return {.root = root_node(type), .definitions = definitions_of(type)};
}

// "$defs" is one more keyword of the root's schema, whatever shape the root has.
consteval std::string_view make_schema(const std::meta::info type) {
  const auto references = references_of(type);
  schema_keywords keywords{};
  if (!references.definitions.empty()) {
    keywords.push_back(written_keyword("$defs", [&](std::vector<char>& definitions) {
      append_definitions(definitions, references);
    }));
  }
  std::vector<char> output{};
  if (references.root.has_value()) {
    append_object_schema(output, *references.root, std::move(keywords), references);
  } else {
    append_schema(output, type, keywords, {}, references);
  }
  return static_schema(output);
}

template <typename Value> consteval std::string_view checked_schema() {
  constexpr std::string_view problem = supported_diagnostic<Value>();
  static_assert(problem.empty(), problem);
  if constexpr (problem.empty()) {
    return make_schema(^^Value);
  } else {
    return {};
  }
}

template <typename Args> consteval std::string_view checked_input_schema() {
  constexpr std::string_view problem = tool_arguments_diagnostic<Args>();
  static_assert(problem.empty(), problem);
  if constexpr (problem.empty()) {
    return make_schema(^^Args);
  } else {
    return {};
  }
}

// The fields of a reflected object type, as fields_v lists them, in the order
// of keys_v. Nothing is decided here: the key and `required` are the field's
// layout, the description is the annotation the schema reads, and the schema is
// written by the writer that make_schema(^^Type) writes the field with, against
// that schema's own references. So it is the text under the key in the schema
// of Type, and where the field's type can contain itself it is, or holds, a
// "$ref" into that schema. A type that encoding alone accepts has no schema,
// and its fields have none either.
template <typename Type> consteval auto object_fields() {
  constexpr std::string_view problem = keys_diagnostic<Type>();
  static_assert(problem.empty(), problem);
  if constexpr (!problem.empty()) {
    return std::array<FieldDescriptor, 0>{};
  } else {
    constexpr auto layouts = field_layouts_v<Type>;
    const bool has_schema = value_problem(^^Type, value_family::supported).empty();
    const auto references = has_schema ? references_of(^^Type) : schema_references{};
    std::array<FieldDescriptor, layouts.size()> fields{};
    for (std::size_t index = 0; index < layouts.size(); ++index) {
      const field_layout& layout = layouts[index];
      std::vector<char> schema{};
      if (has_schema) {
        append_field_schema(schema, layout, references);
      }
      fields[index] = FieldDescriptor{
          .key = layout.key_view(),
          .description =
              annotated_text(layout.member, ^^description).value_or(std::string_view{}),
          .required = layout.required,
          .schema = has_schema ? static_schema(schema) : std::string_view{},
      };
    }
    return fields;
  }
}

} // namespace scrydantic::detail
