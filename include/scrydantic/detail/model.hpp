#pragma once

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <expected>
#include <functional>
#include <map>
#include <memory>
#include <meta>
#include <optional>
#include <scrydantic/annotations.hpp>
#include <scrydantic/detail/json_number.hpp>
#include <scrydantic/detail/json_string.hpp>
#include <scrydantic/json.hpp>
#include <string>
#include <string_view>
#include <unordered_map>
#include <variant>
#include <vector>

// The reflected type model shared by the family checks, the codec, and the schema
// generator. Everything here is a consteval function of std::meta::info, so a
// question such as "which JSON key does this member use" has one answer no matter
// which of those three asks it.
namespace scrydantic::detail {

// The closed set of shapes the codec knows. Leaves come first, so a check can split
// them from the composites with one comparison.
enum class value_kind : std::uint8_t {
  unsupported,
  boolean,
  integer,
  floating,
  string,
  string_view,
  json,
  enumeration,
  optional,
  indirect,
  vector,
  array,
  map,
  variant,
  transparent,
  aggregate,
};

// Strips aliases, references, and cv-qualifiers so reflections compare by identity.
consteval std::meta::info plain_type(const std::meta::info type) {
  return std::meta::dealias(std::meta::remove_cvref(std::meta::dealias(type)));
}

// ^^Template<Args> names a specialization without instantiating it, and GCC's
// class queries answer for the uninstantiated class until something needs it to
// be complete. size_of does, so it runs first; for an incomplete type it throws.
consteval bool is_complete_class(const std::meta::info type) {
  try {
    static_cast<void>(std::meta::size_of(type));
  } catch (const std::meta::exception&) {
    return false;
  }
  return std::meta::is_complete_type(type);
}

consteval bool is_specialization_of(const std::meta::info type,
                                    const std::meta::info template_reflection) {
  return std::meta::has_template_arguments(type) &&
         std::meta::template_of(type) == template_reflection;
}

consteval bool is_character_type(const std::meta::info type) {
  // Each reflection is parenthesized: ^^char && ... would parse as ^^(char&&).
  for (const auto character : {(^^char), (^^signed char), (^^unsigned char),
                               (^^wchar_t), (^^char8_t), (^^char16_t), (^^char32_t)}) {
    if (type == character) {
      return true;
    }
  }
  return false;
}

// Whether `type` is a std::map or a std::unordered_map, whatever its key is.
consteval bool is_map_template(const std::meta::info type) {
  return is_specialization_of(type, ^^std::map) ||
         is_specialization_of(type, ^^std::unordered_map);
}

consteval bool has_annotation(std::meta::info entity, std::meta::info what);

consteval value_kind template_kind_of(const std::meta::info type) {
  if (is_specialization_of(type, ^^std::optional)) {
    return value_kind::optional;
  }
  if (is_specialization_of(type, ^^std::indirect)) {
    return value_kind::indirect;
  }
  if (is_specialization_of(type, ^^std::vector)) {
    return value_kind::vector;
  }
  if (is_specialization_of(type, ^^std::array)) {
    return value_kind::array;
  }
  // A map is the JSON object whose keys are data, and a JSON key is a string.
  // Its comparator, or its hash and equality, and its allocator change nothing
  // about that object, so only the key and mapped types are looked at.
  if (is_map_template(type)) {
    return std::meta::dealias(std::meta::template_arguments_of(type)[0]) ==
                   plain_type(^^std::string)
               ? value_kind::map
               : value_kind::unsupported;
  }
  if (is_specialization_of(type, ^^std::variant)) {
    return value_kind::variant;
  }
  if (std::meta::is_class_type(type) && is_complete_class(type) &&
      std::meta::is_aggregate_type(type)) {
    return has_annotation(type, ^^transparent_t) ? value_kind::transparent
                                                 : value_kind::aggregate;
  }
  return value_kind::unsupported;
}

// Classifies a type by shape alone. Whether the shape is admitted, and for which
// family, is the checker's decision, not this function's.
consteval value_kind kind_of(const std::meta::info reflected) {
  const auto type = plain_type(reflected);
  if (type == (^^bool)) {
    return value_kind::boolean;
  }
  if (std::meta::is_integral_type(type)) {
    return is_character_type(type) || std::meta::size_of(type) > sizeof(std::uint64_t)
               ? value_kind::unsupported
               : value_kind::integer;
  }
  if (type == (^^float) || type == (^^double)) {
    return value_kind::floating;
  }
  if (type == plain_type(^^std::string)) {
    return value_kind::string;
  }
  if (type == plain_type(^^std::string_view)) {
    return value_kind::string_view;
  }
  if (type == (^^scrydantic::Json)) {
    return value_kind::json;
  }
  if (std::meta::is_enum_type(type)) {
    return value_kind::enumeration;
  }
  return template_kind_of(type);
}

consteval std::vector<std::meta::info> data_members_of(const std::meta::info type) {
  return std::meta::nonstatic_data_members_of(type,
                                              std::meta::access_context::unchecked());
}

// The first template argument of an optional, std::indirect, vector, or array.
consteval std::meta::info element_of(const std::meta::info container) {
  return std::meta::template_arguments_of(plain_type(container))[0];
}

consteval std::size_t array_size_of(const std::meta::info array) {
  return std::meta::extract<std::size_t>(
      std::meta::template_arguments_of(plain_type(array))[1]);
}

// The second template argument of a map: the type of the value under each key.
consteval std::meta::info mapped_of(const std::meta::info map) {
  return std::meta::template_arguments_of(plain_type(map))[1];
}

// Whether iterating a map visits its keys in canonical order, which is lexical
// byte order: a std::map ordered by std::less, of std::string or transparent,
// which compares two strings as the JSON core compares two keys. Any other
// comparator may order them otherwise, and a std::unordered_map has no order.
consteval bool iterates_in_key_order(const std::meta::info map) {
  const auto type = plain_type(map);
  if (!is_specialization_of(type, ^^std::map)) {
    return false;
  }
  const auto comparator = std::meta::dealias(std::meta::template_arguments_of(type)[2]);
  // Parenthesized so clang-format, which does not know `^^`, lays them out.
  return comparator == (^^std::less<std::string>) || comparator == (^^std::less<>);
}

// The value a type stands for once every std::indirect around it is seen
// through: the codec and the schemas treat an indirect as the value it owns.
consteval std::meta::info owned_type(const std::meta::info type) {
  auto owned = plain_type(type);
  while (kind_of(owned) == value_kind::indirect) {
    owned = plain_type(element_of(owned));
  }
  return owned;
}

consteval std::vector<std::meta::info> alternatives_of(const std::meta::info variant) {
  return std::meta::template_arguments_of(plain_type(variant));
}

// ---- Annotations -------------------------------------------------------------

// `what` reflects either an annotation type (skip_null_t) or an annotation class
// template (name), whose every specialization matches.
consteval bool annotation_matches(const std::meta::info annotation,
                                  const std::meta::info what) {
  const auto type = plain_type(std::meta::type_of(annotation));
  return std::meta::is_template(what) ? is_specialization_of(type, what) : type == what;
}

consteval std::size_t annotation_count(const std::meta::info entity,
                                       const std::meta::info what) {
  std::size_t count = 0;
  for (const auto annotation : std::meta::annotations_of(entity)) {
    if (annotation_matches(annotation, what)) {
      ++count;
    }
  }
  return count;
}

consteval bool has_annotation(const std::meta::info entity,
                              const std::meta::info what) {
  return annotation_count(entity, what) != 0;
}

// A fixed-string annotation's text, recovered without naming its extent: the
// annotation value becomes the template argument of a variable template that
// points at the text of that very template-parameter object, so the view has
// static storage duration. std::string_view itself is not structural, which is
// why the variable holds a pointer and a size.
struct static_text {
  const char* data{};
  std::size_t size{};
};

template <auto Annotation>
inline constexpr static_text annotation_text_v{Annotation.text,
                                               sizeof(Annotation.text) - 1};

consteval std::string_view annotation_text(const std::meta::info annotation) {
  // Parenthesized so clang-format, which does not know `^^`, lays it out.
  const auto variable = (^^annotation_text_v);
  const auto text = std::meta::extract<static_text>(
      std::meta::substitute(variable, {std::meta::constant_of(annotation)}));
  return {text.data, text.size};
}

consteval std::optional<std::string_view>
annotated_text(const std::meta::info entity,
               const std::meta::info template_reflection) {
  for (const auto annotation : std::meta::annotations_of(entity)) {
    if (annotation_matches(annotation, template_reflection)) {
      return annotation_text(annotation);
    }
  }
  return std::nullopt;
}

// ---- Naming rules ------------------------------------------------------------

// Only the ASCII letters have a case here: an identifier's other bytes are
// digits or parts of a UTF-8 sequence, which no rule changes.
consteval char ascii_upper(const char character) {
  return character >= 'a' && character <= 'z' ? static_cast<char>(character - 'a' + 'A')
                                              : character;
}

consteval char ascii_lower(const char character) {
  return character >= 'A' && character <= 'Z' ? static_cast<char>(character - 'A' + 'a')
                                              : character;
}

// One character of a word as `rule` spells it. camel_case and pascal_case decide
// a word's first character and leave the rest as written; the other two decide
// every character.
consteval char in_case(const naming_rule rule, const char character,
                       const bool starts_word, const bool first_word) {
  switch (rule) {
  case naming_rule::camel_case:
    if (!starts_word) {
      return character;
    }
    return first_word ? ascii_lower(character) : ascii_upper(character);
  case naming_rule::pascal_case:
    return starts_word ? ascii_upper(character) : character;
  case naming_rule::kebab_case:
    return ascii_lower(character);
  case naming_rule::screaming_snake_case:
    return ascii_upper(character);
  }
  return character;
}

// What `rule` puts between two words, or nothing.
consteval std::string_view word_separator(const naming_rule rule) {
  switch (rule) {
  case naming_rule::kebab_case:
    return "-";
  case naming_rule::screaming_snake_case:
    return "_";
  default:
    return {};
  }
}

// `identifier` as `rule` spells it. The identifier's words are what its
// underscores separate, and nothing else is a boundary: splitting at a capital
// or a digit would have to guess where `HTTPServer` or `sha256` divides, and a
// guess is no rule. Leading underscores are not separators, since there is no
// word before them; they are copied, so `_meta` keeps its underscore. Trailing
// underscores separate a word from nothing and vanish, which is what makes
// `default_` the key `default`. The text is built a character at a time, as
// owned_text explains.
consteval std::string renamed(const std::string_view identifier,
                              const naming_rule rule) {
  std::string text{};
  std::size_t at = 0;
  for (; at < identifier.size() && identifier[at] == '_'; ++at) {
    text.push_back('_');
  }
  bool first_word = true;
  bool starts_word = true;
  for (; at < identifier.size(); ++at) {
    if (identifier[at] == '_') {
      starts_word = true;
      continue;
    }
    if (starts_word && !first_word) {
      for (const char character : word_separator(rule)) {
        text.push_back(character);
      }
    }
    text.push_back(in_case(rule, identifier[at], starts_word, first_word));
    starts_word = false;
    first_word = false;
  }
  return text;
}

// The rule a class or an enum states for the names of what it declares.
consteval std::optional<naming_rule> naming_rule_of(const std::meta::info scope) {
  for (const auto annotation : std::meta::annotations_of(scope)) {
    if (annotation_matches(annotation, ^^rename_all)) {
      return std::meta::extract<rename_all>(annotation).rule;
    }
  }
  return std::nullopt;
}

// The identifier of a data member or an enumerator, spelled by the rename_all
// of the class or enum that declares it, if that states one. The rule is read
// from the entity's own parent, so it reaches no further than the declaration
// it is written on: not into a member's type, and not out of a flattened class
// into the object that holds it.
consteval std::string_view declared_name_of(const std::meta::info entity) {
  const auto identifier = std::meta::identifier_of(entity);
  const auto rule = naming_rule_of(std::meta::parent_of(entity));
  if (!rule) {
    return identifier;
  }
  const auto text = renamed(identifier, *rule);
  return {std::define_static_string(text), text.size()};
}

// The JSON key a data member is written under: its name annotation, or else its
// identifier, as its class's rename_all spells it. The schemas, the codec,
// keys_v, issue paths, and the duplicate-key check all read the key here.
consteval std::string_view json_key_of(const std::meta::info member) {
  if (const auto key = annotated_text(member, ^^name)) {
    return *key;
  }
  return declared_name_of(member);
}

// The string an enumerator is in JSON: its name annotation, or else its
// identifier, as its enum's rename_all spells it. The schema's `enum` list,
// encoding, decoding, and the reason an unknown enumerator is rejected with all
// read it here, so they cannot disagree.
consteval std::string_view json_name_of(const std::meta::info enumerator) {
  if (const auto text = annotated_text(enumerator, ^^name)) {
    return *text;
  }
  return declared_name_of(enumerator);
}

consteval std::optional<std::string_view> tag_of(const std::meta::info type) {
  return annotated_text(plain_type(type), ^^tag);
}

// The key under which a tagged variant alternative carries its tag: the one its
// scrydantic::tag_key names, or else "type". The schema's tag property and its
// `required` entry, the encoded object, decoding, the paths of the missing_tag
// and unknown_tag issues, a default written to a schema, and the check that no
// member takes the key all read it here.
consteval std::string_view tag_key_of(const std::meta::info type) {
  return annotated_text(plain_type(type), ^^tag_key).value_or("type");
}

// Whether a tagged alternative is the one that an object without the tag key
// is, which its scrydantic::default_tag says.
consteval bool is_default_tagged(const std::meta::info type) {
  return has_annotation(plain_type(type), ^^default_tag_t);
}

consteval bool ignores_unknown(const std::meta::info type) {
  return has_annotation(plain_type(type), ^^ignore_unknown_t);
}

// Whether `entity` carries an annotation that says something of a class alone:
// what its objects are as variant alternatives, or which members decoding
// reads. The checks ask it of a member and of a function, which are neither.
consteval bool has_class_annotation(const std::meta::info entity) {
  return has_annotation(entity, ^^tag) || has_annotation(entity, ^^tag_key) ||
         has_annotation(entity, ^^default_tag_t) ||
         has_annotation(entity, ^^ignore_unknown_t);
}

// The annotation that a member of a synthesized argument object carries when
// its parameter has a default argument. Such a member is a std::optional of the
// parameter's type that says one thing only, whether the argument was given: it
// is disengaged when the input leaves the member out, and nothing else
// disengages it. To JSON the member is a value of the parameter's own type that
// may be left out. Its schema, its constraints, and its decoding are that
// type's, so `null` is a value only where that type is itself a std::optional,
// and then the member holds an engaged std::optional of a disengaged one.
// Scrydantic alone writes this annotation (synthesized_arguments in tools.hpp).
struct defaulted_argument_t {};

consteval bool is_defaulted_argument(const std::meta::info member) {
  return has_annotation(member, ^^defaulted_argument_t);
}

// The type of the value that a data member holds in JSON: its own type, or for
// a defaulted argument the type inside its std::optional. Whatever asks what a
// member's value is, as opposed to how the member is stored, asks here.
consteval std::meta::info value_type_of(const std::meta::info member) {
  const auto type = std::meta::type_of(member);
  return is_defaulted_argument(member) ? element_of(type) : type;
}

// A defaulted argument is left out while it is disengaged, as a member that
// skip_null covers is.
consteval bool omits_null(const std::meta::info owner, const std::meta::info member) {
  if (is_defaulted_argument(member)) {
    return true;
  }
  if (kind_of(std::meta::type_of(member)) != value_kind::optional) {
    return false;
  }
  if (has_annotation(member, ^^skip_null_t)) {
    return true;
  }
  return !has_annotation(member, ^^emit_null_t) && has_annotation(owner, ^^skip_null_t);
}

// Whether default_on_error is written on `member` or on its declaring class.
consteval bool defaults_on_error(const std::meta::info owner,
                                 const std::meta::info member) {
  return has_annotation(member, ^^default_on_error_t) ||
         has_annotation(owner, ^^default_on_error_t);
}

// Whether a data member or tool parameter is optional on input on its own:
// a non-static data member with a default member initializer or covered by
// skip_null, or a std::optional parameter carrying skip_null.
consteval bool is_optional_on_input(const std::meta::info member) {
  if (std::meta::is_nonstatic_data_member(member)) {
    return std::meta::has_default_member_initializer(member) ||
           omits_null(std::meta::parent_of(member), member);
  }
  return kind_of(value_type_of(member)) == value_kind::optional &&
         has_annotation(member, ^^skip_null_t);
}

// Whether a data member is flattened: its class's fields are fields of the
// object that holds it, and it has no key of its own. The family checks admit
// the annotation on a member of aggregate type alone, and it is asked here of
// that type as well, so that the walks below stay inside aggregates even for a
// class that the checks have not finished with.
consteval bool is_flattened(const std::meta::info member) {
  return has_annotation(member, ^^flatten_t) &&
         kind_of(std::meta::type_of(member)) == value_kind::aggregate;
}

// ---- Variant alternatives ----------------------------------------------------

// The JSON kind of a variant alternative: what a JSON value must be to be read
// as it. A variant's alternatives are told apart by kind alone, so it holds at
// most one of each, but for two cases. An integer and a floating-point
// alternative share the numbers: a JSON integer within the integer
// alternative's range is that alternative, and any other number the
// floating-point one. And aggregates that each carry a scrydantic::tag share
// the objects, told apart by the tag under their tag key. A variant of such
// aggregates alone, the tagged union, is the case where every alternative is
// an object.
//
// `none` is a type that is no alternative: one without a kind of its own, as a
// Json, an optional, a std::indirect, and another variant are, or one that is
// no supported value at all.
enum class alternative_kind : std::uint8_t {
  none,
  null,
  boolean,
  integer,
  number,
  string,
  array,
  object,
};

// The sole data member of a transparent wrapper, or the null reflection when
// the class does not declare exactly one.
consteval std::meta::info transparent_member_of(const std::meta::info type) {
  const auto members = data_members_of(plain_type(type));
  return members.size() == 1U ? members.front() : std::meta::info{};
}

// Sees through any layers of scrydantic::transparent to the underlying type.
// Stops on a malformed or cyclic wrapper so callers never loop infinitely.
consteval std::meta::info unwrap_transparent(const std::meta::info reflected) {
  auto type = plain_type(reflected);
  for (std::size_t depth = 0; depth < 64 && kind_of(type) == value_kind::transparent;
       ++depth) {
    const auto member = transparent_member_of(type);
    if (member == std::meta::info{}) {
      break;
    }
    type = plain_type(std::meta::type_of(member));
  }
  return type;
}

// std::monostate is a variant's way to hold nothing, so as an alternative it is
// null. Elsewhere it is the empty aggregate that kind_of() finds it to be.
consteval alternative_kind alternative_kind_of(const std::meta::info alternative) {
  if (plain_type(alternative) == (^^std::monostate)) {
    return alternative_kind::null;
  }
  const auto type = unwrap_transparent(alternative);
  switch (kind_of(type)) {
  case value_kind::boolean:
    return alternative_kind::boolean;
  case value_kind::integer:
    return alternative_kind::integer;
  case value_kind::floating:
    return alternative_kind::number;
  case value_kind::string:
  case value_kind::string_view:
  case value_kind::enumeration:
    return alternative_kind::string;
  case value_kind::vector:
  case value_kind::array:
    return alternative_kind::array;
  case value_kind::map:
  case value_kind::aggregate:
    return alternative_kind::object;
  default:
    return alternative_kind::none;
  }
}

// Whether an alternative's object carries a tag and is selected by it: an
// aggregate with a scrydantic::tag. An aggregate without one, like a map, is an
// object that its kind alone selects.
consteval bool is_tagged_alternative(const std::meta::info alternative) {
  return kind_of(alternative) == value_kind::aggregate &&
         tag_of(alternative).has_value();
}

// The tagged alternative of `variant` that an object without the tag key is
// read as, or the null reflection when the variant has none. The checks admit
// at most one.
consteval std::meta::info default_alternative_of(const std::meta::info variant) {
  for (const auto alternative : alternatives_of(variant)) {
    if (is_tagged_alternative(alternative) && is_default_tagged(alternative)) {
      return alternative;
    }
  }
  return {};
}

// The first alternative of `variant` that has `kind`, or the null reflection
// when none has. In a variant the checks admit it is the only one, but for the
// tagged aggregates, which are all objects.
consteval std::meta::info alternative_of_kind(const std::meta::info variant,
                                              const alternative_kind kind) {
  for (const auto alternative : alternatives_of(variant)) {
    if (alternative_kind_of(alternative) == kind) {
      return alternative;
    }
  }
  return {};
}

template <typename Variant, alternative_kind Kind>
inline constexpr std::meta::info kind_alternative_v =
    alternative_of_kind(^^Variant, Kind);

template <typename Variant, alternative_kind Kind>
inline constexpr bool has_kind_v =
    kind_alternative_v<Variant, Kind> != std::meta::info{};

// ---- Field layout ------------------------------------------------------------

// One field of an object: a data member whose value the object's JSON carries
// under a key, and where the member is.
struct declared_field {
  std::meta::info member{};
  // The flattened members between the object and the class that declares
  // `member`, outermost first; none for a member of the object's own class.
  std::vector<std::meta::info> path{};
};

consteval void append_declared_fields(std::vector<declared_field>& fields,
                                      const std::meta::info type,
                                      std::vector<std::meta::info>& path) {
  for (const auto member : data_members_of(type)) {
    if (is_flattened(member)) {
      path.push_back(member);
      append_declared_fields(fields, plain_type(std::meta::type_of(member)), path);
      path.pop_back();
    } else {
      fields.push_back({.member = member, .path = path});
    }
  }
}

// The fields of an object of `type`, in declaration order: its class's data
// members, with each flattened member replaced, where it stands, by the fields
// of its own class. This is what "the fields of an object" means to the checks,
// the schemas, the codec, and keys_v alike. A class cannot hold itself by value,
// so the walk ends.
consteval std::vector<declared_field> declared_fields_of(const std::meta::info type) {
  std::vector<declared_field> fields{};
  std::vector<std::meta::info> path{};
  append_declared_fields(fields, plain_type(type), path);
  return fields;
}

// Everything the codec and the schema generator need to know about one field,
// resolved once. It is a structural type so an object's fields can be one
// static array that `template for` walks; string members point at static strings
// because std::string_view is not structural, and the path at a static array.
struct field_layout {
  std::meta::info member{};
  // The flattened members that lead from the object to `member`, as
  // declared_field::path lists them: `depth` of them, in a static array.
  const std::meta::info* path{};
  std::size_t depth{};
  const char* key{};
  std::size_t key_size{};
  // The field's position in declared_fields_of(type), before sorting by key.
  std::size_t declared_index{};
  // Encoding omits the member while it is a disengaged optional, and decoding
  // reads its absence as disengaged.
  bool omit_null{};
  // Decoding rejects an input without the member.
  bool required{};
  // Decoding keeps the member's default (or disengaged for omit_null) when
  // reading its value fails, without reporting an issue.
  bool default_on_error{};

  [[nodiscard]] consteval std::string_view key_view() const noexcept {
    return {key, key_size};
  }
};

// Class annotations follow the class that declares the member, so a skip_null
// or default_on_error on a flattened class governs its fields and one on the
// enclosing class does not. A default member initializer gives a value to the
// member it is written on, and so to every field under a flattened member: none
// of them is required.
consteval field_layout field_of(const declared_field& field,
                                const std::size_t declared_index) {
  const auto key = json_key_of(field.member);
  const auto owner = std::meta::parent_of(field.member);
  const bool omit = omits_null(owner, field.member);
  const bool defaulted =
      std::meta::has_default_member_initializer(field.member) ||
      std::ranges::any_of(field.path, [](const std::meta::info flattened) {
        return std::meta::has_default_member_initializer(flattened);
      });
  const bool required = !omit && !defaulted;
  return field_layout{
      .member = field.member,
      .path = std::define_static_array(field.path).data(),
      .depth = field.path.size(),
      .key = std::define_static_string(key),
      .key_size = key.size(),
      .declared_index = declared_index,
      .omit_null = omit,
      .required = required,
      .default_on_error = !required && defaults_on_error(owner, field.member),
  };
}

// An object's fields in lexical order of their final JSON keys, which is the
// canonical order objects are written in.
consteval std::vector<field_layout> fields_of(const std::meta::info type) {
  std::vector<field_layout> fields{};
  const auto declared = declared_fields_of(type);
  for (std::size_t position = 0; position < declared.size(); ++position) {
    fields.push_back(field_of(declared[position], position));
  }
  std::ranges::sort(fields, {},
                    [](const field_layout& field) { return field.key_view(); });
  return fields;
}

template <typename Type>
inline constexpr auto field_layouts_v = std::define_static_array(fields_of(^^Type));

// The object that declares a field of `object`: `object` itself, or the member
// flattened into it, at any depth, that the `Depth` members at `Path` lead to.
template <const std::meta::info* Path, std::size_t Depth, std::size_t At = 0>
[[nodiscard]] constexpr const auto& declaring_object(const auto& object) noexcept {
  if constexpr (At == Depth) {
    return object;
  } else {
    return declaring_object<Path, Depth, At + 1>(object.[:Path[At]:]);
  }
}

// Decoding visits members in declaration order, which is the order it reports
// their issues in, and reads a flattened member's own members where it stands.
// This is an array of member reflections rather than a second array of
// field_layout: GCC 16 rejects a define_static_array of consteval-only class
// elements whose value equals one it already made, which the two orders of a
// one-member class would be.
template <typename Type>
inline constexpr auto declared_members_v =
    std::define_static_array(data_members_of(plain_type(^^Type)));

template <typename Variant>
inline constexpr auto alternatives_v =
    std::define_static_array(alternatives_of(^^Variant));

template <typename Enum>
inline constexpr auto declared_enumerators_v =
    std::define_static_array(std::meta::enumerators_of(^^Enum));

// The enumerator of Enum whose JSON name is `name`, or empty when none is.
template <typename Enum>
[[nodiscard]] constexpr std::optional<Enum>
find_enumerator(const std::string_view name) noexcept {
  template for (constexpr std::meta::info enumerator : declared_enumerators_v<Enum>) {
    constexpr std::string_view json_name = json_name_of(enumerator);
    if (name == json_name) {
      return [:enumerator:];
    }
  }
  return std::nullopt;
}

// The JSON name of an enumerator of Enum, or empty for an undeclared value,
// since no name is empty. write_enum() keeps a loop of its own only to append
// the name quoted at compile time; both read json_name_of().
template <typename Enum>
[[nodiscard]] constexpr std::string_view
find_enumerator_name(const Enum value) noexcept {
  template for (constexpr std::meta::info enumerator : declared_enumerators_v<Enum>) {
    constexpr std::string_view json_name = json_name_of(enumerator);
    if (value == [:enumerator:]) {
      return json_name;
    }
  }
  return {};
}

// ---- Static text -------------------------------------------------------------

// Copies static text one character at a time. Under AddressSanitizer GCC 16
// cannot constant-fold the null checks std::string's pointer-taking constructor
// and append make on reflected static strings (identifiers, display strings,
// define_static_string arrays), so consteval code never hands them one.
consteval std::string owned_text(const std::string_view text) {
  std::string copy{};
  for (const char character : text) {
    copy.push_back(character);
  }
  return copy;
}

consteval std::string display(const std::meta::info reflection) {
  return owned_text(std::meta::display_string_of(reflection));
}

consteval std::string_view static_string(const std::string& text) {
  return {std::define_static_string(text), text.size()};
}

// `text` as a JSON string literal, escaped once at compile time so encoding it
// appends one static string.
consteval std::string_view quoted(const std::string_view text) {
  std::string literal{};
  append_json_string(literal, text);
  return static_string(literal);
}

// `"key":`, the text that introduces an object member.
consteval std::string_view member_prefix(const std::string_view key) {
  std::string text{};
  append_json_string(text, key);
  text.push_back(':');
  return static_string(text);
}

// `"<tag key>":"<tag>"`, the member a tagged alternative's object gains.
consteval std::string_view tag_member(const std::meta::info alternative) {
  std::string text{};
  append_json_string(text, tag_key_of(alternative));
  text.push_back(':');
  append_json_string(text, *tag_of(alternative));
  return static_string(text);
}

consteval std::string_view joined_names(const std::vector<std::string_view>& names) {
  std::string text{};
  for (const auto entry : names) {
    if (!text.empty()) {
      text.append(", ");
    }
    text += owned_text(entry);
  }
  return static_string(text);
}

// The declared enumerators' JSON names, as the decode diagnostic lists them.
consteval std::string_view enumerator_names(const std::meta::info type) {
  std::vector<std::string_view> names{};
  for (const auto enumerator : std::meta::enumerators_of(plain_type(type))) {
    names.push_back(json_name_of(enumerator));
  }
  return joined_names(names);
}

// The declared tags of a variant's tagged alternatives, in declaration order.
consteval std::string_view tag_names(const std::meta::info variant) {
  std::vector<std::string_view> names{};
  for (const auto alternative : alternatives_of(variant)) {
    if (is_tagged_alternative(alternative)) {
      names.push_back(*tag_of(alternative));
    }
  }
  return joined_names(names);
}

// A kind's name, and the words a reason asks for a value of that kind with.
struct kind_words {
  std::string_view name{};
  std::string_view phrase{};
};

consteval kind_words words_of(const alternative_kind kind) {
  switch (kind) {
  case alternative_kind::null:
    return {.name = "null", .phrase = "null"};
  case alternative_kind::boolean:
    return {.name = "boolean", .phrase = "a boolean"};
  case alternative_kind::integer:
    return {.name = "integer", .phrase = "an integer"};
  case alternative_kind::number:
    return {.name = "number", .phrase = "a number"};
  case alternative_kind::string:
    return {.name = "string", .phrase = "a string"};
  case alternative_kind::array:
    return {.name = "array", .phrase = "an array"};
  case alternative_kind::object:
    return {.name = "object", .phrase = "an object"};
  default:
    return {};
  }
}

// The reason a variant rejects a value of a kind that none of its alternatives
// has: the kinds they have, each once, in alternative order, as `must be an
// integer or a string`. For a tagged union it is `must be an object`.
consteval std::string_view accepted_kinds_reason(const std::meta::info variant) {
  std::vector<alternative_kind> kinds{};
  for (const auto alternative : alternatives_of(variant)) {
    if (const auto kind = alternative_kind_of(alternative);
        !std::ranges::contains(kinds, kind)) {
      kinds.push_back(kind);
    }
  }
  std::string text{"must be "};
  for (std::size_t index = 0; index < kinds.size(); ++index) {
    if (index != 0) {
      text += kinds.size() == 2 ? " or " : index + 1 == kinds.size() ? ", or " : ", ";
    }
    text += words_of(kinds[index]).phrase;
  }
  return static_string(text);
}

// ---- Recursion ---------------------------------------------------------------

// An aggregate as a schema writes it: as a plain value, or as a tagged variant
// alternative, whose object also carries the tag. The two forms have different
// schemas, so whether a form can contain itself is asked of each separately.
struct schema_node {
  std::meta::info type{};
  bool tagged{};

  bool operator==(const schema_node&) const = default;
};

// Appends the aggregates that a value of `type` holds with no aggregate in
// between: the value itself, or what its containers and alternatives hold.
consteval void append_held_nodes(std::vector<schema_node>& nodes,
                                 const std::meta::info type) {
  const auto plain = plain_type(type);
  switch (kind_of(plain)) {
  case value_kind::optional:
  case value_kind::indirect:
  case value_kind::vector:
  case value_kind::array:
    return append_held_nodes(nodes, element_of(plain));
  case value_kind::map:
    return append_held_nodes(nodes, mapped_of(plain));
  case value_kind::variant:
    // A tagged alternative is its own form of its aggregate. Any other holds
    // what its type does anywhere, but for std::monostate, which is null here
    // and no aggregate.
    for (const auto alternative : alternatives_of(plain)) {
      if (is_tagged_alternative(alternative)) {
        nodes.push_back({.type = plain_type(alternative), .tagged = true});
      } else if (alternative_kind_of(alternative) != alternative_kind::null) {
        append_held_nodes(nodes, alternative);
      }
    }
    return;
  case value_kind::transparent:
    if (const auto member = transparent_member_of(plain); member != std::meta::info{}) {
      return append_held_nodes(nodes, std::meta::type_of(member));
    }
    return;
  case value_kind::aggregate:
    nodes.push_back({.type = plain, .tagged = false});
    return;
  default:
    return;
  }
}

// A flattened member's class is no link: a schema writes its fields among the
// node's own, so the links are what those fields hold.
consteval std::vector<schema_node> links_of(const schema_node node) {
  std::vector<schema_node> links{};
  for (const auto& field : declared_fields_of(node.type)) {
    append_held_nodes(links, std::meta::type_of(field.member));
  }
  return links;
}

// The nodes in `pending` and every node reachable from them through links.
consteval std::vector<schema_node> reachable_from(std::vector<schema_node> pending) {
  std::vector<schema_node> reached{};
  while (!pending.empty()) {
    const auto node = pending.back();
    pending.pop_back();
    if (!std::ranges::contains(reached, node)) {
      reached.push_back(node);
      pending.append_range(links_of(node));
    }
  }
  return reached;
}

consteval bool is_recursive(const schema_node node) {
  return std::ranges::contains(reachable_from(links_of(node)), node);
}

// The node that a schema of `type` is itself, when `type` is an aggregate.
consteval std::optional<schema_node> root_node(const std::meta::info type) {
  const auto owned = owned_type(type);
  if (kind_of(owned) != value_kind::aggregate) {
    return std::nullopt;
  }
  return schema_node{.type = owned, .tagged = false};
}

// ---- Definition names --------------------------------------------------------
//
// A definition's key under $defs, which every "$ref" to it ends with, is spelled
// from reflection, so it neither depends on how the compiler prints a type nor
// shows a model the standard library's internal names:
//
//   definition = class [ "-untagged" ]
//   class      = { scope "." } identifier { "-" argument }
//   scope      = namespace-identifier | "anonymous" | class
//   argument   = type | constant
//   type       = "bool" | "char" | "wchar_t" | "char8_t" | "char16_t" | "char32_t"
//              | ( "int" | "uint" ) width | "float" | "double" | "string"
//              | ( "optional" | "vector" | "indirect" ) "-" type
//              | ( "map" | "unordered_map" ) "-" type "-" type
//              | "array" "-" type "-" constant | "variant" "-" type { "-" type }
//              | class
//   constant   = [ "minus" ] decimal | "true" | "false" | enumerator-identifier
//
// A scope is a namespace, an anonymous namespace, or a class; a class argument
// is an aggregate or an enum; `width` is an integer's width in bits, so a name is
// the same on every platform; a vector or an indirect uses std::allocator; and
// a map, spelled with its key and mapped types, uses its template's defaults.
// Thus recursive::Node<std::string> is "recursive.Node-string", Spin<-1> in an
// anonymous namespace is "anonymous.Spin-minus1", and the plain form of a class
// that carries a tag, whose schema lacks the tag, is "<class>-untagged".
//
// Every identifier must be ASCII letters, digits, and '_', so a name holds only
// [A-Za-z0-9_.-]: a URI fragment and a JSON Pointer carry those unescaped, and
// OpenAPI accepts them as a component name. Percent-encoding other characters
// would leave the $defs key outside that set, so a name refuses them. A class
// local to a function is refused too: its only stable identity is its
// function's whole signature, and a lambda has none. Neither refusal touches a
// type that is not recursive, whose schema is written in place.
//
// A name does not mark where an argument list ends, long and long long have
// one width, a namespace can be named `anonymous`, and a class at global scope
// can be named `string`, so distinct types can still spell one name; the
// SupportedValue check rejects a schema that would define both.

// A definition name, or why there is none.
using name_result = std::expected<std::string, std::string>;

consteval name_result class_name(std::meta::info type);
consteval name_result argument_name(std::meta::info argument);

consteval bool is_name_character(const char character) {
  return (character >= 'a' && character <= 'z') ||
         (character >= 'A' && character <= 'Z') ||
         (character >= '0' && character <= '9') || character == '_';
}

// `first`, `separator`, and `second`, or the first of their failures.
consteval name_result joined(name_result first, const std::string_view separator,
                             const name_result& second) {
  if (!first) {
    return first;
  }
  if (!second) {
    return second;
  }
  first->append(separator);
  first->append(*second);
  return first;
}

consteval std::string with_dot(std::string name) {
  name.push_back('.');
  return name;
}

consteval name_result identifier_name(const std::meta::info entity) {
  if (!std::meta::has_identifier(entity)) {
    return std::unexpected(display(entity) + " has no name");
  }
  std::string name{};
  for (const char character : std::meta::identifier_of(entity)) {
    if (!is_name_character(character)) {
      return std::unexpected(display(entity) +
                             " has a name that is not ASCII letters, digits, and '_'");
    }
    name.push_back(character);
  }
  return name;
}

// The scopes around `entity`, outermost first, each followed by '.'.
consteval name_result scope_prefix(const std::meta::info entity) {
  const auto scope = std::meta::parent_of(entity);
  // Parenthesized so clang-format, which does not know `^^`, lays it out.
  if (scope == (^^::)) {
    return std::string{};
  }
  if (std::meta::is_function(scope)) {
    return std::unexpected(display(entity) +
                           " is local to a function; declare it in a namespace");
  }
  if (!std::meta::is_namespace(scope)) {
    return class_name(scope).transform(with_dot);
  }
  return joined(scope_prefix(scope), "",
                std::meta::has_identifier(scope) ? identifier_name(scope)
                                                 : name_result{"anonymous"})
      .transform(with_dot);
}

consteval name_result class_name(const std::meta::info type) {
  const bool specialization = std::meta::has_template_arguments(type);
  auto name =
      joined(scope_prefix(type), "",
             identifier_name(specialization ? std::meta::template_of(type) : type));
  if (specialization) {
    for (const auto argument : std::meta::template_arguments_of(type)) {
      name = joined(std::move(name), "-", argument_name(argument));
    }
  }
  return name;
}

// `word` followed by the first `count` of `arguments`.
consteval name_result spelled_template(std::string word,
                                       const std::vector<std::meta::info>& arguments,
                                       const std::size_t count) {
  name_result name = std::move(word);
  for (std::size_t index = 0; index < count; ++index) {
    name = joined(std::move(name), "-", argument_name(arguments[index]));
  }
  return name;
}

// The name of a standard container a definition name spells, if `type` is one.
consteval std::optional<name_result> container_name(const std::meta::info type) {
  if (!std::meta::has_template_arguments(type)) {
    return std::nullopt;
  }
  const auto arguments = std::meta::template_arguments_of(type);
  if (is_specialization_of(type, ^^std::optional)) {
    return spelled_template("optional", arguments, 1);
  }
  if (is_specialization_of(type, ^^std::array)) {
    return spelled_template("array", arguments, 2);
  }
  if (is_specialization_of(type, ^^std::variant)) {
    return spelled_template("variant", arguments, arguments.size());
  }
  const bool default_allocator =
      arguments.size() == 2 &&
      std::meta::dealias(arguments[1]) ==
          std::meta::substitute((^^std::allocator), {arguments[0]});
  if (default_allocator && is_specialization_of(type, ^^std::vector)) {
    return spelled_template("vector", arguments, 1);
  }
  if (default_allocator && is_specialization_of(type, ^^std::indirect)) {
    return spelled_template("indirect", arguments, 1);
  }
  // A map whose every argument past the mapped type is its template's default.
  // Parenthesized so clang-format, which does not know `^^`, lays them out.
  for (const auto& [container, word] :
       {std::pair{(^^std::map), "map"},
        std::pair{(^^std::unordered_map), "unordered_map"}}) {
    if (is_specialization_of(type, container) &&
        type == std::meta::dealias(
                    std::meta::substitute(container, {arguments[0], arguments[1]}))) {
      return spelled_template(word, arguments, 2);
    }
  }
  return std::nullopt;
}

// The name of a type that needs no scope, or empty.
consteval std::string leaf_name(const std::meta::info type) {
  for (const auto& [leaf, name] :
       {std::pair{(^^bool), "bool"}, std::pair{(^^char), "char"},
        std::pair{(^^wchar_t), "wchar_t"}, std::pair{(^^char8_t), "char8_t"},
        std::pair{(^^char16_t), "char16_t"}, std::pair{(^^char32_t), "char32_t"},
        std::pair{(^^float), "float"}, std::pair{(^^double), "double"},
        std::pair{plain_type(^^std::string), "string"}}) {
    if (type == leaf) {
      return name;
    }
  }
  if (std::meta::is_integral_type(type)) {
    return (std::meta::is_signed_type(type) ? "int" : "uint") +
           decimal(std::meta::size_of(type) * 8U);
  }
  return {};
}

consteval name_result type_name(const std::meta::info reflected) {
  const auto type = std::meta::dealias(reflected);
  const bool qualified = std::meta::is_reference_type(type) ||
                         std::meta::is_const_type(type) ||
                         std::meta::is_volatile_type(type);
  if (!qualified) {
    if (auto leaf = leaf_name(type); !leaf.empty()) {
      return leaf;
    }
    if (auto container = container_name(type)) {
      return *std::move(container);
    }
    if (std::meta::is_enum_type(type) ||
        (std::meta::is_class_type(type) && is_complete_class(type) &&
         std::meta::is_aggregate_type(type))) {
      return class_name(type);
    }
  }
  return std::unexpected(
      display(type) +
      " is not a type that a definition name spells; an argument type must be "
      "bool, a character or integer type, float, double, std::string, a "
      "std::optional, std::vector, std::indirect, std::array, std::map, "
      "std::unordered_map, or std::variant of such types, an aggregate, or an "
      "enum");
}

// An integral constant, widened so that consteval code can read it without
// naming its type, as annotation_text_v reads an annotation.
template <auto Value>
inline constexpr std::int64_t signed_constant_v = static_cast<std::int64_t>(Value);

template <auto Value>
inline constexpr std::uint64_t unsigned_constant_v = static_cast<std::uint64_t>(Value);

consteval std::string signed_decimal(const std::int64_t value) {
  // The magnitude of the lowest int64 fits a uint64 but not an int64.
  return value < 0 ? "minus" + decimal(static_cast<std::uint64_t>(-(value + 1)) + 1U)
                   : decimal(static_cast<std::uint64_t>(value));
}

// By its identifier, not by json_name_of: a definition name spells the C++
// type, and a scrydantic::name may hold characters a definition name refuses.
consteval name_result enumerator_name(const std::meta::info constant) {
  for (const auto enumerator :
       std::meta::enumerators_of(std::meta::type_of(constant))) {
    if (std::meta::constant_of(enumerator) == constant) {
      return identifier_name(enumerator);
    }
  }
  return std::unexpected(display(constant) + " is not a declared enumerator");
}

consteval name_result constant_name(const std::meta::info constant) {
  const auto type = plain_type(std::meta::type_of(constant));
  if (type == (^^bool)) {
    return std::meta::extract<bool>(constant) ? "true" : "false";
  }
  if (std::meta::is_enum_type(type)) {
    return enumerator_name(constant);
  }
  if (std::meta::is_integral_type(type) &&
      std::meta::size_of(type) <= sizeof(std::uint64_t)) {
    // Parenthesized so clang-format, which does not know `^^`, lays them out.
    return std::meta::is_signed_type(type)
               ? signed_decimal(std::meta::extract<std::int64_t>(
                     std::meta::substitute((^^signed_constant_v), {constant})))
               : decimal(std::meta::extract<std::uint64_t>(
                     std::meta::substitute((^^unsigned_constant_v), {constant})));
  }
  return std::unexpected(display(constant) +
                         " is not a constant that a definition name spells; an "
                         "argument constant must be an integer, a bool, or an "
                         "enumerator");
}

consteval name_result argument_name(const std::meta::info argument) {
  if (std::meta::is_type(argument)) {
    return type_name(argument);
  }
  if (std::meta::is_value(argument)) {
    return constant_name(argument);
  }
  return std::unexpected(display(argument) + " is neither a type nor a constant");
}

consteval name_result definition_name(const schema_node node) {
  auto name = class_name(node.type);
  if (name && !node.tagged && tag_of(node.type).has_value()) {
    name->append("-untagged");
  }
  return name;
}

// The nodes reachable from `start` that can contain themselves, other than
// `root`: a schema is its root, and refers to it as "#".
consteval std::vector<schema_node>
recursive_nodes(std::vector<schema_node> start, const std::optional<schema_node> root) {
  std::vector<schema_node> recursive{};
  for (const auto node : reachable_from(std::move(start))) {
    if (node != root && is_recursive(node)) {
      recursive.push_back(node);
    }
  }
  return recursive;
}

// The nodes that a schema of `type` writes once, under $defs, and refers to
// everywhere else, in the order of their names: each reachable form of an
// aggregate that can contain itself, other than a recursive root. Only a type
// the SupportedValue check admits gets here, so every name exists and differs.
consteval std::vector<schema_node> definitions_of(const std::meta::info type) {
  std::vector<schema_node> start{};
  append_held_nodes(start, type);
  auto definitions = recursive_nodes(std::move(start), root_node(type));
  std::ranges::sort(definitions, {}, [](const schema_node node) {
    return definition_name(node).value();
  });
  return definitions;
}

} // namespace scrydantic::detail
