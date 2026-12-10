#pragma once

#include <concepts>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <string_view>

/// Annotation vocabulary for Scrydantic's reflected codec and reflected tools.
///
/// Every type here is a plain C++23 structural type, so this header needs neither
/// `<meta>` nor a reflection-enabled compiler; only writing a P3394 annotation,
/// `[[= value]]`, requires C++26. Member and function annotations are written
/// before the declaration. Class annotations are written between the class-key and the
/// class name, `struct [[= scrydantic::tag{"text"}]] TextBlock { ... };`, which
/// is the placement that appertains to the class itself.
namespace scrydantic {

namespace detail {

// The payload of every text annotation: a copy of the string literal it was
// written with, so the annotation owns its text and is a structural value. Every
// member is public, as an annotation's type requires.
template <std::size_t Size> struct fixed_text {
  static_assert(Size > 0);

  /// Owned null-terminated text.
  char text[Size]{};

  /// Captures a string literal at compile time.
  /// @param value Null-terminated text.
  consteval fixed_text(const char (&value)[Size]) {
    for (std::size_t index = 0; index < Size; ++index) {
      text[index] = value[index];
    }
  }

  /// Returns the text without its null terminator.
  /// @return Non-owning view into text.
  [[nodiscard]] constexpr std::string_view view() const noexcept {
    return {text, Size - 1};
  }

protected:
  // Copies a view of Size - 1 characters; the terminator stays zero.
  consteval explicit fixed_text(const std::string_view value) {
    for (std::size_t index = 0; index < value.size(); ++index) {
      text[index] = value[index];
    }
  }
};

// The integer types a bound may be written in: those the codec reads as JSON
// integers, which leaves out bool and the character types.
template <typename Type>
concept bound_integer =
    std::integral<Type> && sizeof(Type) <= sizeof(std::uint64_t) &&
    !std::same_as<Type, bool> && !std::same_as<Type, char> &&
    !std::same_as<Type, signed char> && !std::same_as<Type, unsigned char> &&
    !std::same_as<Type, wchar_t> && !std::same_as<Type, char8_t> &&
    !std::same_as<Type, char16_t> && !std::same_as<Type, char32_t>;

template <typename Type>
concept bound_floating = std::same_as<Type, float> || std::same_as<Type, double>;

// How a bound was written.
enum class bound_form : std::uint8_t {
  none,
  integer,
  floating,
};

// One bound of a scrydantic::range or scrydantic::multiple_of, kept exactly as
// it was written: an integer as a sign and a magnitude, which together hold every
// value of every integer type the codec reads, or a floating-point value as a
// double, which holds every float. It converts implicitly from either, so a bound
// is written as a plain literal, `.min = 0` or `.max = 0.5`, and it is a
// structural type, as an annotation's members must be. Default-constructed, it is
// no bound.
struct bound {
  /// How the bound was written, or bound_form::none for no bound.
  bound_form form{};
  /// Whether an integer bound is below zero.
  bool negative{};
  /// The magnitude of an integer bound.
  std::uint64_t magnitude{};
  /// The value of a floating-point bound.
  double floating{};

  /// No bound.
  constexpr bound() noexcept = default;

  /// An integer bound.
  /// @param value Bound value.
  template <bound_integer Integer>
  // NOLINTNEXTLINE(google-explicit-constructor): a bound is written as a literal.
  consteval bound(const Integer value) noexcept : form{bound_form::integer} {
    if constexpr (std::signed_integral<Integer>) {
      negative = value < 0;
      // Through the unsigned type, so that the lowest value's magnitude does not
      // overflow.
      magnitude = negative ? std::uint64_t{0} - static_cast<std::uint64_t>(value)
                           : static_cast<std::uint64_t>(value);
    } else {
      magnitude = value;
    }
  }

  /// A floating-point bound.
  /// @param value Bound value.
  template <bound_floating Floating>
  // NOLINTNEXTLINE(google-explicit-constructor): a bound is written as a literal.
  consteval bound(const Floating value) noexcept
      : form{bound_form::floating}, floating{value} {}
};

} // namespace detail

template <std::size_t Size> struct description;

/// Builds a description annotation from a string_view naming a text catalog entry.
///
/// The view must have static storage duration, because it is bound as a reference
/// template parameter. Usage:
/// `[[= scrydantic::description_of<catalog::direction>()]]`.
/// @tparam View Annotation text to copy into the annotation payload.
/// @return Annotation equal to the one the literal form would build.
template <const std::string_view& View> [[nodiscard]] consteval auto description_of();

/// Fixed-string payload for Scrydantic's P3394 description annotation.
///
/// Applies to data members, tool parameters, classes, and scoped enums; the
/// text becomes the schema's `description`. On a class or enum it appears on
/// the type's schema wherever it is written, unless a member of that type sets
/// a description of its own.
/// @tparam Size Character-array extent including the null terminator.
template <std::size_t Size> struct description : detail::fixed_text<Size> {
  using detail::fixed_text<Size>::fixed_text;

private:
  struct view_tag {};

  // The copy happens inside the type so a catalog-built annotation is still a
  // description<Size>, which is what the schema generator detects and what the
  // annotation NTTP rules require.
  consteval description(view_tag, const std::string_view value)
      : detail::fixed_text<Size>{value} {}

  template <const std::string_view& View> friend consteval auto description_of();
};

/// Deduces a description extent from a string literal.
/// @param value Annotation text whose extent is deduced.
template <std::size_t Size> description(const char (&value)[Size]) -> description<Size>;

template <const std::string_view& View> [[nodiscard]] consteval auto description_of() {
  using annotation = description<View.size() + 1>;
  return annotation{typename annotation::view_tag{}, View};
}

/// Gives the schema of a data member, a class, a scoped enum, or an enumerator
/// a `title`: a short label for it, which a generated form or document shows in
/// place of its key or raw string value.
///
/// **It is written to the schema only.** Encoding and decoding neither read nor
/// check it. On a data member the text becomes the `title` of the member's
/// schema: `[[= scrydantic::title{"Display name"}]] std::string name;` has the
/// schema `{"title":"Display name","type":"string"}`. On a std::optional member
/// it titles the engaged value, as a constraint bounds it, and through a
/// std::indirect the value it owns. On a class or scoped enum, written between
/// the class-key or `enum class` and the name, it becomes the `title` of the
/// type's schema wherever it is written, and of its entry under `$defs` when a
/// class is recursive. A member of that type that carries a title of its own
/// shows the member's.
///
/// On an enumerator, written after the identifier,
/// `value1 [[= scrydantic::title{"First option"}]]`, it labels that enumerator
/// in the enum's schema. When at least one enumerator of a scoped enum carries
/// a title, the enum's schema writes `"oneOf"` of `{"const":"...","title":"..."}`
/// entries (or `{"const":"..."}` for an untitled enumerator) in place of
/// `"enum"`, keeping `"type":"string"` and any enum-level or member-level
/// keywords. Directly under a sequence's `"items"` (`std::vector`, `std::array`),
/// it writes `"anyOf"` in place of `"oneOf"`. The `"const"` string is the
/// enumerator's JSON name, accounting for scrydantic::name and
/// scrydantic::rename_all; encoding, decoding, and defaults are unchanged.
///
/// Scrydantic never makes a title up from an identifier: a schema has one only
/// where it is written. A title must not be empty, and a member, class, enum,
/// or enumerator has at most one.
/// @tparam Size Character-array extent including the null terminator.
template <std::size_t Size> struct title : detail::fixed_text<Size> {
  static_assert(Size > 1, "scrydantic::title must not be empty");

  using detail::fixed_text<Size>::fixed_text;
};

/// Deduces a title extent from a string literal.
/// @param value Title text whose extent is deduced.
template <std::size_t Size> title(const char (&value)[Size]) -> title<Size>;

/// Adds a keyword of your choosing to the schema of a data member, a class, or
/// a scoped enum, with its value written as JSON: `examples`, a vendor
/// extension under `x-`, or any other keyword that Scrydantic has no annotation
/// for.
///
/// **It is written to the schema only.** Encoding and decoding neither read nor
/// check it: like scrydantic::pattern, it is a statement to whoever reads the
/// schema, and a host that relies on it checks it itself. Usage:
/// `[[= scrydantic::keyword{"examples", R"(["us-west1","eu-north1"])"}]]
/// std::string zone;`, whose schema is
/// `{"examples":["us-west1","eu-north1"],"type":"string"}`.
///
/// The value must be exactly one JSON value, as JsonView::parse() reads one,
/// which the compiler checks. The schema holds it as it was written, less the
/// whitespace between its tokens: the keys of an object in it are not sorted,
/// and its numbers and strings keep their spelling. The keyword itself stands
/// among the schema's other keywords in their sorted order, so a schema whose
/// values are written in canonical form is canonical throughout.
///
/// A member or a class may carry several. Two with one key do not compile, and
/// neither does a key that Scrydantic writes itself in any schema: `type`,
/// `enum`, `const`, `oneOf`, `anyOf`, `items`, `properties`, `required`,
/// `additionalProperties`, `$ref`, `$defs`, `description`, `title`, `default`,
/// and the keywords of the constraint annotations. Those are what the codec
/// promises, and no annotation replaces them.
///
/// A keyword goes where a scrydantic::title goes. On a std::optional member it
/// joins the engaged value's schema, as a constraint does, and through a
/// std::indirect that of the value it owns. On a class, written between the
/// class-key and the class name, it joins the object schema wherever the class
/// is written, and its entry under `$defs` when the class is recursive; where a
/// member of that class's type carries the same key, the member's stands.
/// @tparam KeySize Extent of the key, including the null terminator.
/// @tparam ValueSize Extent of the JSON text, including the null terminator.
template <std::size_t KeySize, std::size_t ValueSize> struct keyword {
  /// The keyword's name.
  detail::fixed_text<KeySize> key;
  /// The keyword's value, as JSON text.
  detail::fixed_text<ValueSize> value;
};

/// Deduces a keyword's extents from two string literals.
/// @param key Keyword name whose extent is deduced.
/// @param value JSON text whose extent is deduced.
template <std::size_t KeySize, std::size_t ValueSize>
keyword(const char (&key)[KeySize], const char (&value)[ValueSize])
    -> keyword<KeySize, ValueSize>;

/// scrydantic::keyword for a value that is a string, given as plain text.
///
/// The text is written as a JSON string, escaped as the encoder escapes one, so
/// `keyword_string{"format", "date-time"}` is
/// `keyword{"format", R"("date-time")"}`, with no JSON to spell. That also lets
/// a function wrap it, so that a library's users write an annotation of its own
/// that takes a plain name:
///
/// ```cpp
/// template <std::size_t Size> consteval auto header(const char (&name)[Size]) {
///   return scrydantic::keyword_string{"x-header", name};
/// }
/// // [[= header("Region")]] std::string region;
/// // {"type":"string","x-header":"Region"}
/// ```
///
/// Everything else about it is scrydantic::keyword's: it is written to the
/// schema only, the same keys are reserved, and it goes to the same schema.
/// @tparam KeySize Extent of the key, including the null terminator.
/// @tparam ValueSize Extent of the text, including the null terminator.
template <std::size_t KeySize, std::size_t ValueSize> struct keyword_string {
  /// The keyword's name.
  detail::fixed_text<KeySize> key;
  /// The keyword's value, as plain text.
  detail::fixed_text<ValueSize> value;
};

/// Deduces a keyword_string's extents from two string literals.
/// @param key Keyword name whose extent is deduced.
/// @param value Text whose extent is deduced.
template <std::size_t KeySize, std::size_t ValueSize>
keyword_string(const char (&key)[KeySize], const char (&value)[ValueSize])
    -> keyword_string<KeySize, ValueSize>;

/// Gives a schema a JSON Schema `format`, such as `"date-time"`, `"email"`, or
/// `"uri"`.
///
/// **It is written to the schema only.** Encoding and decoding neither read nor
/// check it; check the value in a `scrydantic::check` validator if the host
/// relies on it. Equivalent to `keyword_string{"format", "..."}`, and collides
/// with one on the same entity. Applies to data members, tool parameters,
/// classes, and scoped enums.
/// @tparam Size Character-array extent including the null terminator.
template <std::size_t Size> struct format : detail::fixed_text<Size> {
  static_assert(Size > 1, "scrydantic::format must not be empty");

  using detail::fixed_text<Size>::fixed_text;
};

/// Deduces a format extent from a string literal.
/// @param value Format text whose extent is deduced.
template <std::size_t Size> format(const char (&value)[Size]) -> format<Size>;

/// Type of the deprecated annotation.
struct deprecated_t {};

/// Marks a member, tool parameter, class, or scoped enum as `"deprecated":true`
/// in its generated JSON Schema.
///
/// **It is written to the schema only.** Encoding and decoding still accept and
/// write the value. Equivalent to `keyword{"deprecated", "true"}`, and collides
/// with one on the same entity.
inline constexpr deprecated_t deprecated{};

/// Overrides the JSON key of one data member, the JSON string of one enumerator,
/// or the name of one tool function.
///
/// On a data member the key replaces the member's identifier in encoding,
/// decoding, generated schemas, and decode-failure paths. Objects are written in
/// lexical order of these final keys, and two members of one class that end with
/// the same key are a compile-time error. On an enumerator, where it is written
/// after the identifier, the name replaces that identifier as the string the
/// enumerator is in JSON: in encoding, in decoding, in a schema's `enum` list
/// (or `const` entry when enumerators carry scrydantic::title), and in the
/// reason an unknown string is rejected with. It is how an enum holds a value
/// that is not a C++ identifier, such as
/// `public_ [[= scrydantic::name{"public"}]]`. Two enumerators of one enum that
/// end with the same name are a compile-time error, and so is any Scrydantic
/// annotation on an enumerator other than scrydantic::name and
/// scrydantic::title. On a function annotated with
/// scrydantic::tool it replaces the function's identifier as the tool name
/// the model sees. Usage: `[[= scrydantic::name{"max_tokens"}]]`.
/// @tparam Size Character-array extent including the null terminator.
template <std::size_t Size> struct name : detail::fixed_text<Size> {
  static_assert(Size > 1, "scrydantic::name must not be empty");

  using detail::fixed_text<Size>::fixed_text;
};

/// Deduces a name extent from a string literal.
/// @param value Key text whose extent is deduced.
template <std::size_t Size> name(const char (&value)[Size]) -> name<Size>;

/// The conventions that scrydantic::rename_all spells keys and enumerator
/// names in. Each is also a name of its own in this namespace, so a rule is
/// written `scrydantic::camel_case`.
enum class naming_rule : std::uint8_t {
  /// `read_only_hint` becomes `readOnlyHint`.
  camel_case,
  /// `read_only_hint` becomes `ReadOnlyHint`.
  pascal_case,
  /// `read_only_hint` becomes `read-only-hint`.
  kebab_case,
  /// `read_only_hint` becomes `READ_ONLY_HINT`.
  screaming_snake_case,
};

using enum naming_rule;

/// Derives the JSON key of every data member a class declares, or the JSON
/// string of every enumerator a scoped enum declares, from its identifier.
///
/// Written between the class-key or `enum class` and the name:
/// `struct [[= scrydantic::rename_all{scrydantic::camel_case}]] Tool {
/// scrydantic::Json input_schema; };` is the object `{"inputSchema":...}`. The
/// derived key is the member's key everywhere its identifier was: in encoding,
/// decoding, generated schemas, decode-failure paths, and keys_v. The identifier
/// is then no key at all, so decoding rejects `input_schema` as an unknown
/// member. A scrydantic::name on a member or an enumerator wins over the rule.
///
/// The rule reads an identifier as words separated by underscores, and never
/// splits a word anywhere else:
/// - camel_case puts the first word's first letter in lower case and every
///   later word's first letter in upper case, and joins the words;
/// - pascal_case puts every word's first letter in upper case, and joins them;
/// - kebab_case puts every letter in lower case, and joins the words with `-`;
/// - screaming_snake_case puts every letter in upper case, and joins the words
///   with `_`.
///
/// What a rule does not mention it leaves alone, which decides the edge cases:
/// - Trailing underscores are dropped, so the member `default_`, named around a
///   keyword, has the key `default`.
/// - Leading underscores are kept, in front of the words: `_meta` is `_meta`
///   under camel_case and `_Meta` under pascal_case. An identifier that is
///   nothing but underscores is kept whole.
/// - Underscores between two words separate them once, however many there are:
///   `a__b` is `aB`.
/// - A digit stays in its word, and has no case: `http2_enabled` is
///   `http2Enabled`, and `sha_256` is `sha256`.
/// - A capital inside a word starts no word. camel_case and pascal_case keep
///   the letters after a word's first as written, so `userID` is `userID` and
///   `UserID`, and `HTTPServer` is `hTTPServer` and `HTTPServer`; kebab_case
///   makes them `userid` and `httpserver`, and screaming_snake_case `USERID`
///   and `HTTPSERVER`.
/// - Only the letters `a` to `z` and `A` to `Z` change case.
///
/// The rule covers what the class or enum itself declares. A member's type
/// states its own rule or has none, so a class's JSON is the same wherever it
/// is used, and a field that reaches an object through a scrydantic::flatten
/// member follows the class that declares it. The keys of a map are data, and
/// a scrydantic::tag is written out, so neither is renamed; nor are a tool's
/// arguments, which keep their parameters' names.
///
/// Two members, or two enumerators, that end with the same string are the
/// compile-time error they are without the rule, and so is a derived key that
/// lands on a variant's tag key. The compiler also rejects two rename_all on one
/// class or enum, and a rename_all on a data member, an enumerator, or a tool
/// function.
struct rename_all {
  /// The convention the keys or names are spelled in.
  naming_rule rule;

  /// States the rule. There is no default: an annotation without one would not
  /// say what it does.
  /// @param chosen Convention to spell the keys or names in.
  consteval explicit rename_all(const naming_rule chosen) noexcept : rule{chosen} {}
};

/// Names a class's discriminator value when it is an alternative of a `std::variant`.
///
/// A reflected `std::variant<A, B, ...>` of aggregates is a tagged union: each
/// alternative is a plain aggregate with exactly one tag, the tags are distinct,
/// and the encoded object carries its alternative's tag under the key `"type"`,
/// or under the key that a scrydantic::tag_key names. An alternative may
/// therefore not declare a member whose final key is that key. The tagged
/// aggregates may stand beside alternatives of other JSON kinds, as in
/// `std::variant<std::string, Circle, Square>`, and a variant's only aggregate
/// needs no tag: without one it is written as the plain object it is. Outside a
/// variant the tag has no effect. Usage:
/// `struct [[= scrydantic::tag{"text"}]] TextBlock { std::string text; };`.
/// @tparam Size Character-array extent including the null terminator.
template <std::size_t Size> struct tag : detail::fixed_text<Size> {
  static_assert(Size > 1, "scrydantic::tag must not be empty");

  using detail::fixed_text<Size>::fixed_text;
};

/// Deduces a tag extent from a string literal.
/// @param value Discriminator text whose extent is deduced.
template <std::size_t Size> tag(const char (&value)[Size]) -> tag<Size>;

/// Names the key that a tagged variant alternative carries its scrydantic::tag
/// under, in place of `"type"`.
///
/// Applies to a class that carries a scrydantic::tag. The key is the one the
/// schema's tag property, the encoded object, decoding, and the paths of the
/// `missing_tag` and `unknown_tag` issues all use, and no member of the
/// alternative may have it as its final key. The tagged alternatives of one
/// variant name the same key, where one that names none names `"type"`; a
/// variant that mixes two keys is a compile-time error that names the two
/// alternatives. The compiler also rejects a tag_key on a class without a tag,
/// and two on one class. Outside a variant the key has no effect, as the tag has
/// none. Usage:
/// `struct [[= scrydantic::tag{"form"}, = scrydantic::tag_key{"mode"}]]
/// FormRequest { std::string message; };`, which a variant writes as
/// `{"message":"...","mode":"form"}`.
/// @tparam Size Character-array extent including the null terminator.
template <std::size_t Size> struct tag_key : detail::fixed_text<Size> {
  static_assert(Size > 1, "scrydantic::tag_key must not be empty");

  using detail::fixed_text<Size>::fixed_text;
};

/// Deduces a tag key extent from a string literal.
/// @param value Key text whose extent is deduced.
template <std::size_t Size> tag_key(const char (&value)[Size]) -> tag_key<Size>;

/// Type of the default_tag annotation.
struct default_tag_t {};

/// Makes a tagged variant alternative the one that an object without the tag is.
///
/// Applies to a class that carries a scrydantic::tag, and to at most one
/// alternative of a variant. Decoding reads an object that lacks the variant's
/// tag key as this alternative, where it would otherwise report `missing_tag`;
/// an object that has the key with a value that is no alternative's tag is
/// still `unknown_tag`. Encoding writes the tag all the same, and the
/// alternative's schema keeps the tag property but does not list it as
/// required. It suits a format that gained its discriminator after the fact,
/// where an object without one is of the kind there was before. Outside a
/// variant it has no effect.
inline constexpr default_tag_t default_tag{};

/// Declares a function as a model-callable tool and supplies its description.
///
/// Applies to namespace-scope functions, static member functions, and member
/// functions of a toolbox class. The tool is named after the function's
/// identifier unless a scrydantic::name annotation on the same function
/// overrides it, and its argument schema is generated from the parameter list.
/// scrydantic::bind<^^function>() binds one such function,
/// scrydantic::bind<^^namespace>() every one declared in a namespace, and
/// scrydantic::bind(toolbox) every one a class declares, bound to that object.
/// Usage: `[[= scrydantic::tool{"Move the NPC one tile"}]] Position
/// step(Direction direction);`.
/// @tparam Size Character-array extent including the null terminator.
template <std::size_t Size> struct tool : detail::fixed_text<Size> {
  static_assert(Size > 1, "scrydantic::tool needs a description for the model");

  using detail::fixed_text<Size>::fixed_text;
};

/// Deduces a tool description extent from a string literal.
/// @param value Description text whose extent is deduced.
template <std::size_t Size> tool(const char (&value)[Size]) -> tool<Size>;

/// Type of the skip_null annotation.
struct skip_null_t {};

/// Omits a disengaged `std::optional` member instead of writing `null`.
///
/// On a class it applies to every `std::optional` data member; on a data member it
/// applies to that member, which must be a `std::optional`. A member it applies to
/// is also optional on input: its absence decodes as a disengaged value, whatever
/// its initializer, so every encoded value decodes to itself, and generated
/// schemas do not list it as required. Without it a disengaged member is written
/// as `null`.
inline constexpr skip_null_t skip_null{};

/// Type of the emit_null annotation.
struct emit_null_t {};

/// Restores `null` output for one `std::optional` data member of a skip_null class.
inline constexpr emit_null_t emit_null{};

/// Type of the ignore_unknown annotation.
struct ignore_unknown_t {};

/// Makes decoding of a class ignore JSON members the class does not declare.
///
/// Applies to class types. The default rejects unknown members. Generated schemas
/// stay closed (`"additionalProperties":false`), because a schema describes what a
/// producer should send, not everything the decoder tolerates.
inline constexpr ignore_unknown_t ignore_unknown{};

/// Type of the default_on_error annotation.
struct default_on_error_t {};

/// Keeps a member's default when decoding its JSON value fails.
///
/// Applies to a data member that is optional on input — one with a default
/// member initializer, or a `std::optional` that scrydantic::skip_null applies
/// to — and to a class, where it covers every member of the class that is
/// optional on input while leaving required members strict.
///
/// When a covered member is present in the JSON input, decoding reads it as
/// usual; if decoding fails for any reason (wrong JSON kind, out-of-range
/// number, failed constraint, failed validator, or any issue inside a nested
/// value), the member keeps its default — or stays disengaged for a skip_null
/// `std::optional` — and no issue is reported. An absent member keeps its
/// default and `null` disengages a `std::optional`, as without the annotation;
/// on any other member `null` fails to decode, so the member keeps its default.
/// Encoding and generated schemas do not change: like scrydantic::ignore_unknown,
/// this says what the decoder tolerates, not what a producer should send.
inline constexpr default_on_error_t default_on_error{};

/// Type of the flatten annotation.
struct flatten_t {};

/// Makes the fields of a data member fields of the object that holds it.
///
/// Applies to a data member whose type is an aggregate. The member has no key
/// of its own: its class's fields are written, read, and described in the schema
/// as fields of the enclosing object, sorted among that object's own keys.
/// `struct ToolList { std::vector<Tool> tools; [[= scrydantic::flatten]] Page
/// page; };` with `struct Page { std::optional<std::string> next_cursor; };`
/// is the object `{"next_cursor":null,"tools":[]}`, and an issue inside it is
/// reported where the JSON has it, at `$.next_cursor`. A flattened class may
/// flatten members of its own.
///
/// Each field keeps what its own class says of it: a skip_null on `Page` governs
/// `next_cursor`, and a scrydantic::check on `Page` runs on the `page` member
/// once its fields have decoded. Unknown members are a matter for the whole JSON
/// object, so the ignore_unknown of the outermost class decides them. A field is
/// required unless it, or a flattened member it is reached through, has a
/// default member initializer, or skip_null applies to it.
///
/// The compiler rejects two fields of one object that end with the same key, a
/// flattened member that is not an aggregate, such as a `std::optional` of one,
/// and a flattened member that carries an annotation describing its own key or
/// value, which it does not have.
inline constexpr flatten_t flatten{};

/// Type of the transparent annotation.
struct transparent_t {};

/// Makes a single-member aggregate represent its sole data member directly in
/// JSON and JSON Schema, with no enclosing object.
///
/// Use it to define reusable constrained or validated domain types once and use
/// them across models and tool parameters with strong C++ type safety:
///
/// ```cpp
/// struct [[= scrydantic::transparent]] Port {
///   [[= scrydantic::range{.min = 1, .max = 65535}]] std::uint16_t value{};
/// };
///
/// struct Server {
///   std::string host;
///   Port port{.value = 8080};
/// };
/// // Encodes as {"host":"localhost","port":8080}
/// // Schema of port: {"default":8080,"maximum":65535,"minimum":1,"type":"integer"}
/// ```
///
/// The class must be a plain aggregate with no base classes and exactly one
/// public data member, which is not a `std::optional`: where the value may be
/// null, hold the wrapper in one, as `std::optional<Port>`. Constraints and
/// validators on that member, as well as class-level `check<&fn>` and
/// `[[= scrydantic::validator]]` member functions on the wrapper, run on decode
/// and `validate()` at the wrapper's path. Schema metadata (`description`,
/// `title`, `format`, `deprecated`, `keyword`) on an outer member overrides the
/// wrapper's own for the same keyword.
inline constexpr transparent_t transparent{};

/// Bounds an integer or floating-point data member, as JSON Schema's `minimum`,
/// `exclusiveMinimum`, `maximum`, and `exclusiveMaximum` do.
///
/// Each field that is set becomes that keyword of the member's schema, and
/// decoding rejects a value outside it in the same words:
/// `[[= scrydantic::range{.min = 0, .max = 150}]] std::int32_t age;` has the
/// schema `{"maximum":150,"minimum":0,"type":"integer"}` and rejects 151 with
/// `$.age must be at most 150`. Where a range sets no lower or no upper bound,
/// the schema omits that bound, except that an unsigned integer member keeps
/// `"minimum":0` when no lower bound is set. Decoding still holds an integer to
/// its type's range, and names the type's limit when a value is past it.
///
/// A range sets at least one bound, and at most one of `min` and
/// `exclusive_min`, and of `max` and `exclusive_max`. Each bound must be exactly a
/// value of the member's type, and some value of that type must lie within the
/// range. The compiler rejects anything else: `.min = -1` cannot bound an
/// unsigned member, and `.max = 0.1` cannot bound a float, because the double 0.1
/// is not a float, so the schema and the check would bound different numbers;
/// write `0.1f`, which the schema spells as the double it is. On a std::optional
/// member the range bounds the engaged value, and through a std::indirect the
/// value it owns. Encoding does not check it, since an encoded value is the
/// program's own.
///
/// On a floating-point member, decoding checks the number twice. It checks the
/// number as the parser read it, an integer exactly and anything else as the
/// double its text rounds to, so it rejects whatever the schema rejects; then it
/// checks the value converted to the member's type, which the host gets.
/// Conversion rounds, so a float member with `.exclusive_max = 2.5f` rejects
/// `2.4999999`, which rounds to 2.5f, with
/// `must be less than 2.5 even once rounded to single precision`. JSON text more
/// precise than a double is rounded by the parser before either check, as it is
/// for any decoder that reads numbers as doubles.
struct range {
  /// Inclusive lower bound, JSON Schema's `minimum`.
  detail::bound min{};
  /// Exclusive lower bound, JSON Schema's `exclusiveMinimum`.
  detail::bound exclusive_min{};
  /// Inclusive upper bound, JSON Schema's `maximum`.
  detail::bound max{};
  /// Exclusive upper bound, JSON Schema's `exclusiveMaximum`.
  detail::bound exclusive_max{};
};

/// Requires an integer or floating-point data member to be a whole multiple of
/// a factor, as JSON Schema's `multipleOf` does.
///
/// Usage: `[[= scrydantic::multiple_of{5}]] std::int32_t step;`, whose schema
/// gains `"multipleOf":5` and whose decoding rejects 7 with
/// `$.step must be a multiple of 5`. The factor must be positive and exactly a
/// value of the member's type. For a floating-point member it must also be a
/// binary fraction whose decimal spelling is its exact value, such as 0.5 or
/// 0.125: JSON Schema tests a decimal multiple and decoding a binary one, and the
/// two agree only for such a factor. The double nearest 0.1 is not one tenth, so
/// `multiple_of{0.1}` is rejected; count tenths in an integer member instead. On
/// a floating-point member decoding checks the number twice, as parsed and as
/// converted, as scrydantic::range explains: a float member with
/// `multiple_of{0.75f}` rejects 33554433, a multiple of 0.75 that rounds to the
/// float 33554432, which is not. On a std::optional member it applies to the
/// engaged value, and through a std::indirect to the value it owns. Encoding does
/// not check it.
struct multiple_of {
  /// The factor.
  detail::bound value{};
};

/// Bounds the length of a std::string data member, counted in Unicode code
/// points as JSON Schema's `minLength` and `maxLength` count it, not in bytes:
/// `"né"` is 2 long, though it is 3 bytes of UTF-8.
///
/// Usage: `[[= scrydantic::length{.min = 1, .max = 64}]] std::string name;`,
/// whose schema gains `"maxLength":64,"minLength":1` and whose decoding rejects
/// `""` with `$.name must have at least 1 character`. A minimum of 0 and a
/// maximum of the largest std::size_t, the defaults, bound nothing and are left
/// out of the schema. A length must bound something, and its minimum may not
/// exceed its maximum. On a std::optional member it applies to the engaged value,
/// and through a std::indirect to the value it owns. Encoding does not check it.
struct length {
  /// The fewest code points, JSON Schema's `minLength`.
  std::size_t min{};
  /// The most code points, JSON Schema's `maxLength`.
  std::size_t max{std::numeric_limits<std::size_t>::max()};
};

/// Bounds the number of elements of a std::vector data member, as JSON Schema's
/// `minItems` and `maxItems` do.
///
/// Usage: `[[= scrydantic::items{.min = 1, .max = 8}]] std::vector<Tag> tags;`.
/// Its defaults and rules are those of scrydantic::length, counting elements,
/// and so are its reasons: `$.tags must have at most 8 items`. It does not apply
/// to a std::array, whose size is already fixed. On a std::optional member it
/// applies to the engaged value, and through a std::indirect to the value it
/// owns. Encoding does not check it.
struct items {
  /// The fewest elements, JSON Schema's `minItems`.
  std::size_t min{};
  /// The most elements, JSON Schema's `maxItems`.
  std::size_t max{std::numeric_limits<std::size_t>::max()};
};

/// Gives a std::string data member's schema a `pattern`, a regular expression
/// that a producer's strings must match.
///
/// **Decoding does not check it.** The pattern is a contract that the schema
/// states for the producer, not a guarantee that decoding gives the host. JSON
/// Schema's patterns are ECMA-262 regular expressions, which std::regex neither
/// matches exactly nor runs at compile time, so a check would be slow and could
/// disagree with the schema. A host that relies on the pattern checks it itself,
/// in a scrydantic::check validator on the same member. Usage:
/// `[[= scrydantic::pattern{"^[a-z]+$"}]] std::string slug;`. On a std::optional
/// member it applies to the engaged value, and through a std::indirect to the
/// value it owns.
/// @tparam Size Character-array extent including the null terminator.
template <std::size_t Size> struct pattern : detail::fixed_text<Size> {
  static_assert(Size > 1, "scrydantic::pattern must not be empty");

  using detail::fixed_text<Size>::fixed_text;
};

/// Deduces a pattern extent from a string literal.
/// @param value Regular expression whose extent is deduced.
template <std::size_t Size> pattern(const char (&value)[Size]) -> pattern<Size>;

/// Type of the check annotation, which names its validator.
/// @tparam Validator Pointer to the validator function.
template <auto Validator> struct check_t {};

/// Runs a validator on a decoded value: a member's, or a whole object's.
///
/// On a data member, `Validator` points to a function that takes the member's
/// type, or for a std::optional member its value type, as `const T&`, and returns
/// scrydantic::Status: `[[= scrydantic::check<&is_known_city>]] std::string city;`.
/// It runs once the member has decoded and met its constraint annotations, and on
/// an optional member only when the member is engaged. On a class, written
/// between the class-key and the class name, the function takes `const Class&`
/// and runs once every member of an object has decoded without an issue. Several
/// checks on one member or class run in declaration order, each only if the ones
/// before it accepted the value, so a validator may rely on those before it. The
/// compiler rejects a validator of any other signature, and one validator named
/// twice. A member that is absent and keeps its default is not checked, and
/// neither is a value being encoded, since both are the program's own.
///
/// A rejection is the Error that the validator returns, which decoding reports as
/// an IssueKind::failed_check issue at the value's path. Decoding uses its two
/// messages and nothing else, and each is one line that follows the path in a
/// sentence, as Scrydantic's own reasons do: `must be a known city`. The model is
/// told the path and the Error's `model_message`, or, when that is empty, only
/// that the value `is not valid`. The Error's `message`, the host's own text,
/// reaches the host alone; when it is empty, the host is told what the model is.
/// rejection() builds such an Error.
///
/// A validator reports a rejection by returning it, never by throwing:
/// Scrydantic treats an exception as an allocation failure, so an exception that
/// leaves a validator leaves the decode too, and fails the call that decoded.
/// @tparam Validator Pointer to the validator function.
template <auto Validator> inline constexpr check_t<Validator> check{};

/// Type of the validator annotation.
struct validator_t {};

/// Marks a public member function of a reflected class as a class validator.
///
/// Use it inside a struct to validate invariants across members without forward
/// declaring the struct and a free function for `scrydantic::check<&fn>`:
///
/// ```cpp
/// struct Interval {
///   std::int32_t low{};
///   std::int32_t high{};
///
///   [[= scrydantic::validator]] scrydantic::Status ordered() const {
///     return low <= high ? scrydantic::Status{}
///                        : scrydantic::fail("must have low at most high");
///   }
/// };
/// ```
///
/// The function must be public, non-deleted, and return `scrydantic::Status`,
/// taking either no parameters on a `const` (non-`&&`) member function, one
/// `this const Class&` explicit object parameter, or one `const Class&`
/// parameter on a `static` member function. It must not be a template, which
/// `this const auto&` makes it: the annotations of a template cannot be read,
/// so the function is skipped with no diagnostic. Several annotated member
/// functions run in declaration order after any `scrydantic::check<&fn>` on the
/// class, stopping at the first rejection, during both `decode()` and
/// `validate()`.
inline constexpr validator_t validator{};

} // namespace scrydantic
