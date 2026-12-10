# Tests are labelled by what they cover, so `ctest -L <label>` runs one group:
# json (the C++23 core), reflection (codec, schemas, tool binding), fuzz (the
# corpus replay), multi-tu, compile-fail, and example.

include(FetchContent)
FetchContent_Declare(
  Catch2
  GIT_REPOSITORY https://github.com/catchorg/Catch2.git
  GIT_TAG 317ac1ed4c0bb6e6b91eafc817e05c488feffcb3
  SYSTEM
  EXCLUDE_FROM_ALL
)
FetchContent_MakeAvailable(Catch2)
foreach(SCRYDANTIC_CATCH_TARGET IN ITEMS Catch2 Catch2WithMain)
  target_compile_features("${SCRYDANTIC_CATCH_TARGET}" PRIVATE cxx_std_23)
endforeach()
list(APPEND CMAKE_MODULE_PATH "${catch2_SOURCE_DIR}/extras")
include(Catch)

# Every public header must compile on its own, so each one becomes a lone
# translation unit that includes nothing else, on an object target of its own
# per library: the JSON core's headers as C++23, the rest as C++26.
file(MAKE_DIRECTORY "${PROJECT_BINARY_DIR}/generated/header_checks")
function(scrydantic_add_header_checks TARGET LIBRARY)
  add_library("${TARGET}" OBJECT)
  # Keep one translation unit per header even in a unity build.
  set_target_properties("${TARGET}" PROPERTIES UNITY_BUILD OFF)
  target_link_libraries("${TARGET}" PRIVATE "${LIBRARY}" scrydantic_project_options)
  foreach(SCRYDANTIC_HEADER IN LISTS ARGN)
    string(REGEX REPLACE "^include/" "" SCRYDANTIC_HEADER_INCLUDE "${SCRYDANTIC_HEADER}")
    string(MAKE_C_IDENTIFIER "${SCRYDANTIC_HEADER_INCLUDE}" SCRYDANTIC_HEADER_ID)
    set(
      SCRYDANTIC_HEADER_CHECK_SOURCE
      "${PROJECT_BINARY_DIR}/generated/header_checks/${SCRYDANTIC_HEADER_ID}.cpp"
    )
    file(
      GENERATE
      OUTPUT "${SCRYDANTIC_HEADER_CHECK_SOURCE}"
      CONTENT "#include <${SCRYDANTIC_HEADER_INCLUDE}>\n"
    )
    target_sources("${TARGET}" PRIVATE "${SCRYDANTIC_HEADER_CHECK_SOURCE}")
  endforeach()
endfunction()

scrydantic_add_header_checks(
  scrydantic_json_header_checks scrydantic::json ${SCRYDANTIC_JSON_PUBLIC_HEADERS}
)
# The JSON core's headers stay C++23 without reflection, as its sources are.
set_target_properties(
  scrydantic_json_header_checks
  PROPERTIES CXX_STANDARD 23 CXX_STANDARD_REQUIRED ON CXX_EXTENSIONS OFF
)
target_compile_options(scrydantic_json_header_checks PRIVATE -Werror=c++26-extensions)
scrydantic_add_header_checks(
  scrydantic_header_checks scrydantic::scrydantic ${SCRYDANTIC_PUBLIC_HEADERS}
)

# The JSON core's own tests, compiled as C++23 like the core itself. They reach
# the document type behind JsonView through the private src/ headers. The
# version test is here too, because version.hpp is one of the core's headers.
add_executable(
  scrydantic_json_tests
  json/json_compact_tests.cpp
  json/json_entry_point_tests.cpp
  json/json_document_tests.cpp
  json/json_error_tests.cpp
  json/json_fixture_tests.cpp
  json/json_rejection_tests.cpp
  json/json_view_tests.cpp
  version/version_tests.cpp
)
target_compile_features(scrydantic_json_tests PRIVATE cxx_std_23)
target_include_directories(scrydantic_json_tests PRIVATE "${PROJECT_SOURCE_DIR}/src")
# The JSON golden fixtures are frozen, generated text, checked in as one archive
# (json/json_fixture_tests.cpp describes them) and unpacked at configure time. The corpora supply
# the prefixes the truncation replay walks.
set(
  SCRYDANTIC_JSON_FIXTURE_ARCHIVE
  "${CMAKE_CURRENT_SOURCE_DIR}/fixtures/json/goldens.tar.xz"
)
set(SCRYDANTIC_JSON_FIXTURE_DIR "${PROJECT_BINARY_DIR}/tests/fixtures/json")
file(
  ARCHIVE_EXTRACT
  INPUT "${SCRYDANTIC_JSON_FIXTURE_ARCHIVE}"
  DESTINATION "${SCRYDANTIC_JSON_FIXTURE_DIR}"
)
set_property(
  DIRECTORY
  APPEND
  PROPERTY CMAKE_CONFIGURE_DEPENDS "${SCRYDANTIC_JSON_FIXTURE_ARCHIVE}"
)
target_compile_definitions(
  scrydantic_json_tests
  PRIVATE
    "SCRYDANTIC_JSON_FIXTURE_DIR=\"${SCRYDANTIC_JSON_FIXTURE_DIR}\""
    "SCRYDANTIC_FUZZ_CORPUS_DIR=\"${CMAKE_CURRENT_SOURCE_DIR}/fuzz/corpus\""
    "SCRYDANTIC_EXPECTED_VERSION=\"${PROJECT_VERSION}\""
)
target_link_libraries(
  scrydantic_json_tests
  PRIVATE Catch2::Catch2WithMain scrydantic::json scrydantic_project_options
)
catch_discover_tests(
  scrydantic_json_tests
  TEST_PREFIX "scrydantic.json."
  PROPERTIES LABELS json
)

# The JSON fuzz target is a libFuzzer-style LLVMFuzzerTestOneInput entry point
# over the checked-in seed corpus under fuzz/corpus/json. fuzz/replay_main.cpp
# runs every seed through it once, so the corpus is an ordinary regression test
# that a sanitizer build also runs under ASan and UBSan.
add_executable(
  scrydantic_json_fuzz_replay
  fuzz/replay_main.cpp
  fuzz/json_fuzz.cpp
)
target_compile_features(scrydantic_json_fuzz_replay PRIVATE cxx_std_23)
target_include_directories(
  scrydantic_json_fuzz_replay
  PRIVATE "${PROJECT_SOURCE_DIR}/src"
)
target_link_libraries(
  scrydantic_json_fuzz_replay
  PRIVATE scrydantic::json scrydantic_project_options
)
add_test(
  NAME scrydantic.json-fuzz-replay
  COMMAND scrydantic_json_fuzz_replay "${CMAKE_CURRENT_SOURCE_DIR}/fuzz/corpus/json"
)
set_tests_properties(
  scrydantic.json-fuzz-replay
  PROPERTIES TIMEOUT 45 LABELS "json;fuzz"
)

# The reflected codec, schemas, and tool binding, linked against Scrydantic and
# Catch2 alone, and the system's threads, on which one tool set test calls a set
# from several threads at once.
find_package(Threads REQUIRED)
add_executable(
  scrydantic_tests
  codec/codec_boundary_tests.cpp
  codec/codec_tests.cpp
  codec/coercion_tests.cpp
  codec/constraint_tests.cpp
  codec/default_on_error_tests.cpp
  codec/enumerator_name_tests.cpp
  codec/enumerator_title_tests.cpp
  codec/field_metadata_tests.cpp
  codec/flatten_tests.cpp
  codec/json_schema_tests.cpp
  codec/kind_variant_tests.cpp
  codec/map_tests.cpp
  codec/member_validator_tests.cpp
  codec/number_spelling_tests.cpp
  codec/rename_all_tests.cpp
  codec/schema_annotation_tests.cpp
  codec/schema_default_tests.cpp
  codec/schema_keyword_tests.cpp
  codec/tag_key_tests.cpp
  codec/transparent_tests.cpp
  codec/validate_tests.cpp
  codec/validator_tests.cpp
  tools/default_argument_tests.cpp
  tools/function_binding_tests.cpp
  tools/json_tool_tests.cpp
  tools/output_schema_tests.cpp
  tools/parameter_annotation_tests.cpp
  tools/result_validation_tests.cpp
  tools/supplied_parameter_tests.cpp
  tools/throwing_tool_tests.cpp
  tools/tool_binding_tests.cpp
  tools/tool_invoke_ergonomics_tests.cpp
  tools/tool_set_tests.cpp
  tools/view_call_tests.cpp
)
target_link_libraries(
  scrydantic_tests
  PRIVATE
    Catch2::Catch2WithMain
    scrydantic::scrydantic
    scrydantic_project_options
    Threads::Threads
)
catch_discover_tests(
  scrydantic_tests
  TEST_PREFIX "scrydantic."
  PROPERTIES LABELS reflection
)

# Benchmarks of the JSON core, the codec, and bound tool calls. They build with
# the tests when enabled but are not registered with CTest: their numbers mean
# something only from an optimized build (benchmarks/benchmarks.cpp says how).
if(SCRYDANTIC_BUILD_BENCHMARKS)
  add_executable(scrydantic_benchmarks benchmarks/benchmarks.cpp)
  target_link_libraries(
    scrydantic_benchmarks
    PRIVATE Catch2::Catch2WithMain scrydantic::scrydantic scrydantic_project_options
  )
endif()

# A binding must generate code from the declarations its own translation unit
# sees (a namespace's tools, a function's parameter names, annotations, and
# default arguments), however the linker orders the units, so the same program
# is linked in both orders.
foreach(SCRYDANTIC_LINK_ORDER IN ITEMS a_then_b b_then_a)
  if(SCRYDANTIC_LINK_ORDER STREQUAL "a_then_b")
    set(SCRYDANTIC_MULTI_TU_UNITS tools_a.cpp tools_b.cpp)
  else()
    set(SCRYDANTIC_MULTI_TU_UNITS tools_b.cpp tools_a.cpp)
  endif()
  list(TRANSFORM SCRYDANTIC_MULTI_TU_UNITS PREPEND "multi_tu/")
  add_executable(
    scrydantic_multi_tu_${SCRYDANTIC_LINK_ORDER}
    multi_tu/main.cpp
    ${SCRYDANTIC_MULTI_TU_UNITS}
  )
  target_link_libraries(
    scrydantic_multi_tu_${SCRYDANTIC_LINK_ORDER}
    PRIVATE scrydantic::scrydantic scrydantic_project_options
  )
  add_test(
    NAME "scrydantic.multi-tu-${SCRYDANTIC_LINK_ORDER}"
    COMMAND scrydantic_multi_tu_${SCRYDANTIC_LINK_ORDER}
  )
  set_tests_properties(
    "scrydantic.multi-tu-${SCRYDANTIC_LINK_ORDER}"
    PROPERTIES LABELS "reflection;multi-tu"
  )
endforeach()

# Each rejection names the type, member, function, or namespace at fault and the
# reason, with only Scrydantic's headers on the include path.
function(
  scrydantic_add_compile_fail_test
  TEST_NAME
  SOURCE_NAME
  EXPECTED_SUBSTRING
)
  add_test(
    NAME "scrydantic.compile-fail.${TEST_NAME}"
    COMMAND
      "${CMAKE_COMMAND}"
      "-DCXX_COMPILER=${CMAKE_CXX_COMPILER}"
      "-DSOURCE_FILE=${CMAKE_CURRENT_SOURCE_DIR}/compile_fail/${SOURCE_NAME}"
      "-DPROJECT_INCLUDE_DIR=${PROJECT_SOURCE_DIR}/include"
      "-DEXPECTED_SUBSTRING=${EXPECTED_SUBSTRING}"
      -P "${PROJECT_SOURCE_DIR}/cmake/ExpectCompileFailure.cmake"
  )
  set_tests_properties(
    "scrydantic.compile-fail.${TEST_NAME}"
    PROPERTIES LABELS compile-fail
  )
endfunction()

scrydantic_add_compile_fail_test(
  duplicate-description
  duplicate_description.cpp
  "Arguments::value: a reflected member may have at most one scrydantic::description annotation"
)
scrydantic_add_compile_fail_test(
  unsupported-schema-root
  unsupported_schema_root.cpp
  "does not satisfy scrydantic::SupportedValue: std::basic_string_view<char> is encode-only borrowed text; decoding and schemas take std::string"
)
scrydantic_add_compile_fail_test(
  constrained-json
  constrained_json.cpp
  "Envelope::payload: carries scrydantic::length, which applies to std::string members, not to scrydantic::Json"
)
scrydantic_add_compile_fail_test(
  untagged-variant
  untagged_variant.cpp
  "Arguments::shape: std::variant<Circle, Square> has the alternative Circle without a scrydantic::tag annotation"
)
scrydantic_add_compile_fail_test(
  variant-untagged-aggregates
  variant_untagged_aggregates.cpp
  "has the alternative Item without a scrydantic::tag annotation beside Other, another JSON object; alternatives that are objects are told apart by their tags"
)
scrydantic_add_compile_fail_test(
  variant-string-and-enum
  variant_string_and_enum.cpp
  "and Mode that share the JSON kind string; the kind of a JSON value selects its alternative, and only aggregates that each carry a scrydantic::tag can share one"
)
scrydantic_add_compile_fail_test(
  variant-two-arrays
  variant_two_arrays.cpp
  "has alternatives std::vector<int> and std::array<int, 2> that share the JSON kind array"
)
scrydantic_add_compile_fail_test(
  variant-two-integers
  variant_two_integers.cpp
  "does not satisfy scrydantic::Encodable: Counter::value: std::variant<short int, int> has alternatives short int and int that share the JSON kind integer"
)
scrydantic_add_compile_fail_test(
  variant-map-and-aggregate
  variant_map_and_aggregate.cpp
  "double> that share the JSON kind object"
)
scrydantic_add_compile_fail_test(
  variant-json-alternative
  variant_json_alternative.cpp
  "has the alternative scrydantic::Json, which holds a value of any JSON kind, so no kind selects it; a scrydantic::Json in the variant's place holds what the variant would"
)
scrydantic_add_compile_fail_test(
  variant-optional-alternative
  variant_optional_alternative.cpp
  "has the alternative std::optional<int>, which is null or its value, so it has no one JSON kind; std::monostate is the alternative that is null"
)
scrydantic_add_compile_fail_test(
  variant-nested-variant
  variant_nested_variant.cpp
  "has the alternative std::variant<int, bool>, which is a variant itself, so it has no one JSON kind; list its alternatives in this variant"
)
scrydantic_add_compile_fail_test(
  variant-indirect-alternative
  variant_indirect_alternative.cpp
  "has the alternative std::indirect<Item>, which is a std::indirect, which a variant does not see through; an aggregate alternative can hold it as a member"
)
scrydantic_add_compile_fail_test(
  variant-qualified-alternative
  variant_qualified_alternative.cpp
  "has the alternative const int, which is cv-qualified; an alternative is a plain value type"
)
scrydantic_add_compile_fail_test(
  optional-monostate-variant
  optional_monostate_variant.cpp
  "holds a variant with a std::monostate alternative, so null would be both the empty optional and that alternative; keep one of the two"
)
scrydantic_add_compile_fail_test(
  tags-of-kind-variant
  tags_of_kind_variant.cpp
  "std::variant<int, Circle> has the alternative int, which carries no tag, so it does not have a tag for every alternative"
)
scrydantic_add_compile_fail_test(
  duplicate-key
  duplicate_key.cpp
  "does not satisfy scrydantic::Encodable: Limits has members limit and max_tokens that both map to the JSON key"
)
scrydantic_add_compile_fail_test(
  flattened-duplicate-key
  flattened_duplicate_key.cpp
  "does not satisfy scrydantic::Encodable: Results has members next_cursor and page.next_cursor that both map to the JSON key"
)
scrydantic_add_compile_fail_test(
  flattened-optional
  flattened_optional.cpp
  "Results::page: carries scrydantic::flatten, which applies to members of aggregate type, not to std::optional<Page>"
)
scrydantic_add_compile_fail_test(
  flattened-tag-key
  flattened_tag_key.cpp
  "Post::attachment<Image>.media.type: has the JSON key \"type\", which carries the variant's tag"
)
scrydantic_add_compile_fail_test(
  flattened-description
  flattened_description.cpp
  "Results::page: carries scrydantic::flatten together with scrydantic::name, description, or check; a flattened member has no JSON key or value of its own for them to describe"
)
scrydantic_add_compile_fail_test(
  flattened-class
  flattened_class.cpp
  "does not satisfy scrydantic::SupportedValue: Page carries scrydantic::flatten, which applies to data members"
)
scrydantic_add_compile_fail_test(
  flattened-tool
  flattened_tool.cpp
  "scrydantic::bind<^^page_tools>(): page_tools::turn carries scrydantic::flatten, which applies to data members"
)
scrydantic_add_compile_fail_test(
  flattened-endless-recursion
  flattened_endless_recursion.cpp
  "Link::next.link: Link contains itself through no std::optional, std::vector, or variant alternative after the first, so default-constructing it, as decoding does, never ends"
)
scrydantic_add_compile_fail_test(
  duplicate-enumerator-name
  duplicate_enumerator_name.cpp
  "does not satisfy scrydantic::Encodable: Level has enumerators low and minimum that both map to the JSON string \"low\""
)
scrydantic_add_compile_fail_test(
  two-enumerator-names
  two_enumerator_names.cpp
  "does not satisfy scrydantic::Decodable: Gauge::level: Level::low has more than one scrydantic::name annotation"
)
scrydantic_add_compile_fail_test(
  annotated-enumerator
  annotated_enumerator.cpp
  "does not satisfy scrydantic::SupportedValue: Gauge::level: Level::high carries scrydantic::description, which does not apply to enumerators; an enumerator takes only scrydantic::name and scrydantic::title"
)
scrydantic_add_compile_fail_test(
  duplicate-enumerator-title
  duplicate_enumerator_title.cpp
  "does not satisfy scrydantic::SupportedValue: Gauge::level: Level::high has more than one scrydantic::title annotation"
)
scrydantic_add_compile_fail_test(
  renamed-duplicate-key
  renamed_duplicate_key.cpp
  "does not satisfy scrydantic::Encodable: Limits has members max_tokens and maxTokens that both map to the JSON key \"maxTokens\""
)
scrydantic_add_compile_fail_test(
  renamed-duplicate-enumerator-name
  renamed_duplicate_enumerator_name.cpp
  "does not satisfy scrydantic::Encodable: Level has enumerators Low and low that both map to the JSON string \"low\""
)
scrydantic_add_compile_fail_test(
  renamed-tag-key
  renamed_tag_key.cpp
  "Post::attachment<Image>.type_: has the JSON key \"type\", which carries the variant's tag"
)
scrydantic_add_compile_fail_test(
  member-on-tag-key
  member_on_tag_key.cpp
  "Dialog::request<FormRequest>.mode: has the JSON key \"mode\", which carries the variant's tag"
)
scrydantic_add_compile_fail_test(
  variant-mixed-tag-keys
  variant_mixed_tag_keys.cpp
  "Dialog::request: std::variant<FormRequest, UrlRequest> has alternatives FormRequest and UrlRequest that carry their tags under the keys \"mode\" and \"type\"; the tagged alternatives of one variant name one scrydantic::tag_key"
)
scrydantic_add_compile_fail_test(
  variant-two-default-tags
  variant_two_default_tags.cpp
  "Dialog::request: std::variant<FormRequest, UrlRequest> has alternatives FormRequest and UrlRequest that both carry scrydantic::default_tag; an object without the tag is one alternative"
)
scrydantic_add_compile_fail_test(
  tag-key-without-tag
  tag_key_without_tag.cpp
  "does not satisfy scrydantic::SupportedValue: FormRequest carries scrydantic::tag_key without a scrydantic::tag, whose key it names"
)
scrydantic_add_compile_fail_test(
  default-tag-without-tag
  default_tag_without_tag.cpp
  "Dialog::request<FormRequest>: FormRequest carries scrydantic::default_tag without a scrydantic::tag, which it makes the tag of an object that has none"
)
scrydantic_add_compile_fail_test(
  two-tag-keys
  two_tag_keys.cpp
  "does not satisfy scrydantic::SupportedValue: FormRequest has more than one scrydantic::tag_key annotation"
)
scrydantic_add_compile_fail_test(
  empty-tag-key
  empty_tag_key.cpp
  "scrydantic::tag_key must not be empty"
)
scrydantic_add_compile_fail_test(
  tag-key-member
  tag_key_member.cpp
  "Drawing::shape: carries scrydantic::tag, tag_key, default_tag, or ignore_unknown, which apply to class types"
)
scrydantic_add_compile_fail_test(
  tag-key-tool
  tag_key_tool.cpp
  "scrydantic::bind<^^volume_tools>(): volume_tools::set_volume carries a codec annotation (description, tag, tag_key, default_tag, skip_null, emit_null, or ignore_unknown), which applies to data members or classes"
)
scrydantic_add_compile_fail_test(
  two-rename-all
  two_rename_all.cpp
  "does not satisfy scrydantic::SupportedValue: Limits has more than one scrydantic::rename_all annotation"
)
scrydantic_add_compile_fail_test(
  transparent-on-enum
  transparent_on_enum.cpp
  "does not satisfy scrydantic::SupportedValue: Reading::unit: Unit carries scrydantic::transparent_t, which does not apply to enums; an enum takes only scrydantic::rename_all, description, title, format, deprecated, keyword, and keyword_string"
)
scrydantic_add_compile_fail_test(
  two-rename-all-enum
  two_rename_all_enum.cpp
  "does not satisfy scrydantic::Decodable: Gauge::level: Level has more than one scrydantic::rename_all annotation"
)
scrydantic_add_compile_fail_test(
  rename-all-member
  rename_all_member.cpp
  "Limits::max_tokens: carries scrydantic::rename_all, which applies to classes and enums; scrydantic::name gives one member its key"
)
scrydantic_add_compile_fail_test(
  rename-all-enumerator
  rename_all_enumerator.cpp
  "Gauge::level: Level::high_water carries scrydantic::rename_all, which does not apply to enumerators; an enumerator takes only scrydantic::name and scrydantic::title"
)
scrydantic_add_compile_fail_test(
  rename-all-tool
  rename_all_tool.cpp
  "scrydantic::bind<^^volume_tools>(): volume_tools::set_volume carries scrydantic::rename_all, which applies to classes and enums; a tool's arguments keep the names of its parameters"
)
scrydantic_add_compile_fail_test(
  endless-recursion
  endless_recursion.cpp
  "Node::next: Node contains itself through no std::optional, std::vector, or variant alternative after the first, so default-constructing it, as decoding does, never ends"
)
scrydantic_add_compile_fail_test(
  definition-name-collision
  definition_name_collision.cpp
  "Tallies has the recursive types Tally<long long int> and Tally<long int>, which both map to the schema definition name \"Tally-int64\""
)
scrydantic_add_compile_fail_test(
  local-definition
  local_definition.cpp
  "outline_schema()::Report has the recursive type outline_schema()::Outline, which no schema definition name can spell: outline_schema()::Outline is local to a function; declare it in a namespace"
)
scrydantic_add_compile_fail_test(
  non-ascii-definition
  non_ascii_definition.cpp
  "Sizes has the recursive type Größe, which no schema definition name can spell: Größe has a name that is not ASCII letters, digits, and '_'"
)
scrydantic_add_compile_fail_test(
  unspelled-definition-argument
  unspelled_definition_argument.cpp
  "Pointed has the recursive type Tagged<int*>, which no schema definition name can spell: int* is not a type that a definition name spells"
)
scrydantic_add_compile_fail_test(
  tool-parameter-definitions
  tool_parameter_definitions.cpp
  "tally_tools::compare has, among its parameters, the recursive types Tally<long long int> and Tally<long int>, which both map to the schema definition name \"Tally-int64\""
)
scrydantic_add_compile_fail_test(
  bind-misplaced-tool
  bind_misplaced_tool.cpp
  "scrydantic::bind<^^lamp_tools>(): lamp_tools::brightness carries scrydantic::tool, which applies to functions"
)
scrydantic_add_compile_fail_test(
  bind-member-function
  bind_member_function.cpp
  "scrydantic::bind<^^Lamp::switch_on>(): Lamp::switch_on is a non-static member function, so it needs an object of Lamp"
)
scrydantic_add_compile_fail_test(
  misplaced-context
  misplaced_context.cpp
  "greeting_tools::greet has parameter `session` of type Session; the context is only ever the leading parameter, as const Session&"
)
scrydantic_add_compile_fail_test(
  misapplied-constraint
  misapplied_constraint.cpp
  "Profile::age: carries scrydantic::length, which applies to std::string members, not to int"
)
scrydantic_add_compile_fail_test(
  fixed-size-items
  fixed_size_items.cpp
  "Grid::cells: carries scrydantic::items, which does not apply to std::array<bool, 3>, whose size is fixed"
)
scrydantic_add_compile_fail_test(
  crossed-range
  crossed_range.cpp
  "does not satisfy scrydantic::Decodable: Volume::level: carries a scrydantic::range whose min, 10, exceeds its max, 1"
)
scrydantic_add_compile_fail_test(
  empty-range
  empty_range.cpp
  "Slot::index: carries a scrydantic::range that no value of int satisfies"
)
scrydantic_add_compile_fail_test(
  bound-outside-type
  bound_outside_type.cpp
  "does not satisfy scrydantic::Encodable: Counter::count: carries a scrydantic::range whose min, -1, is outside the range of unsigned int"
)
scrydantic_add_compile_fail_test(
  fractional-bound
  fractional_bound.cpp
  "Rating::stars: carries a scrydantic::range whose max, 1.5, is not an integer"
)
scrydantic_add_compile_fail_test(
  inexact-float-bound
  inexact_float_bound.cpp
  "Gain::value: carries a scrydantic::range whose max, 0.1, is not exactly a float"
)
scrydantic_add_compile_fail_test(
  infinite-bound
  infinite_bound.cpp
  "Reading::value: carries a scrydantic::range whose max, infinity, is not finite"
)
scrydantic_add_compile_fail_test(
  unbounded-range
  unbounded_range.cpp
  "Score::points: carries a scrydantic::range that sets no bound"
)
scrydantic_add_compile_fail_test(
  two-lower-bounds
  two_lower_bounds.cpp
  "Score::points: carries a scrydantic::range that sets both min and exclusive_min"
)
scrydantic_add_compile_fail_test(
  nonpositive-multiple
  nonpositive_multiple.cpp
  "Grid::step: carries a scrydantic::multiple_of whose value, 0, is not positive"
)
scrydantic_add_compile_fail_test(
  decimal-multiple
  decimal_multiple.cpp
  "Price::amount: carries a scrydantic::multiple_of whose value, 0.1, is not exactly that decimal in binary"
)
scrydantic_add_compile_fail_test(
  empty-multiple
  empty_multiple.cpp
  "Grid::step: carries a scrydantic::multiple_of that sets no value"
)
scrydantic_add_compile_fail_test(
  crossed-length
  crossed_length.cpp
  "Account::password: carries a scrydantic::length whose min, 8, exceeds its max, 4"
)
scrydantic_add_compile_fail_test(
  unbounded-items
  unbounded_items.cpp
  "Post::tags: carries a scrydantic::items that sets no bound"
)
scrydantic_add_compile_fail_test(
  duplicate-constraint
  duplicate_constraint.cpp
  "Volume::level: has more than one scrydantic::range annotation"
)
scrydantic_add_compile_fail_test(
  constrained-class
  constrained_class.cpp
  "does not satisfy scrydantic::SupportedValue: Point carries scrydantic::range, which applies to data members"
)
scrydantic_add_compile_fail_test(
  constrained-tool
  constrained_tool.cpp
  "scrydantic::bind<^^volume_tools>(): volume_tools::set_volume carries scrydantic::range, which applies to data members"
)
scrydantic_add_compile_fail_test(
  validator-signature
  validator_signature.cpp
  "Order::quantity: carries scrydantic::check<&checks::positive>, whose validator is std::expected<void, scrydantic::Error>(int); a validator here takes const int& and returns scrydantic::Status"
)
scrydantic_add_compile_fail_test(
  validator-not-function
  validator_not_function.cpp
  "Order::quantity: carries scrydantic::check<42>, whose argument is not a pointer to a function"
)
scrydantic_add_compile_fail_test(
  null-validator
  null_validator.cpp
  "does not satisfy scrydantic::Decodable: Order::quantity: carries a scrydantic::check of a null function pointer"
)
scrydantic_add_compile_fail_test(
  duplicate-validator
  duplicate_validator.cpp
  "Order::quantity: carries scrydantic::check<&checks::positive> twice"
)
scrydantic_add_compile_fail_test(
  class-validator-signature
  class_validator_signature.cpp
  "Range carries scrydantic::check<&checks::ordered>, whose validator is std::expected<void, scrydantic::Error>(const int&); a validator here takes const Range& and returns scrydantic::Status"
)
scrydantic_add_compile_fail_test(
  checked-tool
  checked_tool.cpp
  "scrydantic::bind<^^order_tools>(): order_tools::order carries scrydantic::check, which applies to data members and classes"
)
scrydantic_add_compile_fail_test(
  validator-non-const
  validator_non_const.cpp
  "Range has validator member function ordered, which must be const-qualified"
)
scrydantic_add_compile_fail_test(
  validator-wrong-return
  validator_wrong_return.cpp
  "Range has validator member function ordered, which must return scrydantic::Status"
)
scrydantic_add_compile_fail_test(
  validator-takes-args
  validator_takes_args.cpp
  "Range has validator member function ordered, which must take no parameters"
)
scrydantic_add_compile_fail_test(
  validator-rvalue-ref
  validator_rvalue_ref.cpp
  "Range has validator member function ordered, which must not be &&-qualified"
)
scrydantic_add_compile_fail_test(
  validator-private
  validator_private.cpp
  "Range has validator member function ordered, which is not public"
)
scrydantic_add_compile_fail_test(
  validator-on-member
  validator_on_member.cpp
  "Order::quantity: carries scrydantic::validator, which applies to member functions of a class; use scrydantic::check<&fn> on a data member"
)
scrydantic_add_compile_fail_test(
  validator-on-class
  validator_on_class.cpp
  "Order carries scrydantic::validator, which applies to member functions of a class; use scrydantic::check<&fn> on the class itself"
)
scrydantic_add_compile_fail_test(
  validator-on-tool
  validator_on_tool.cpp
  "scrydantic::bind<^^order_tools>(): order_tools::order carries scrydantic::validator, which applies to validator member functions of a reflected class"
)
scrydantic_add_compile_fail_test(
  duplicate-title
  duplicate_title.cpp
  "Profile::name: has more than one scrydantic::title annotation"
)
scrydantic_add_compile_fail_test(
  empty-title
  empty_title.cpp
  "scrydantic::title must not be empty"
)
scrydantic_add_compile_fail_test(
  titled-tool
  titled_tool.cpp
  "scrydantic::bind<^^volume_tools>(): volume_tools::set_volume carries scrydantic::title, which applies to data members and classes"
)
scrydantic_add_compile_fail_test(
  invalid-keyword-json
  invalid_keyword_json.cpp
  "Query::since: carries a scrydantic::keyword with the key \"format\" whose value is not one JSON value"
)
scrydantic_add_compile_fail_test(
  duplicate-keyword
  duplicate_keyword.cpp
  "Query::since: has more than one keyword annotation with the key \"format\""
)
scrydantic_add_compile_fail_test(
  reserved-keyword
  reserved_keyword.cpp
  "Reading::level: carries a keyword annotation with the key \"type\", which Scrydantic writes itself; an annotation cannot replace a generated keyword"
)
scrydantic_add_compile_fail_test(
  reserved-keyword-one-of
  reserved_keyword_one_of.cpp
  "Reading::level: carries a keyword annotation with the key \"oneOf\", which Scrydantic writes itself; an annotation cannot replace a generated keyword"
)
scrydantic_add_compile_fail_test(
  reserved-keyword-const
  reserved_keyword_const.cpp
  "Reading::level: carries a keyword annotation with the key \"const\", which Scrydantic writes itself; an annotation cannot replace a generated keyword"
)
scrydantic_add_compile_fail_test(
  reserved-class-keyword
  reserved_class_keyword.cpp
  "Reading carries a keyword annotation with the key \"additionalProperties\", which Scrydantic writes itself; an annotation cannot replace a generated keyword"
)
scrydantic_add_compile_fail_test(
  empty-keyword-key
  empty_keyword_key.cpp
  "Reading::level: carries a keyword annotation with an empty key"
)
scrydantic_add_compile_fail_test(
  keyword-on-tool
  keyword_on_tool.cpp
  "scrydantic::bind<^^volume_tools>(): volume_tools::set_volume carries scrydantic::keyword, which applies to data members and classes"
)
scrydantic_add_compile_fail_test(
  empty-format
  empty_format.cpp
  "scrydantic::format must not be empty"
)
scrydantic_add_compile_fail_test(
  duplicate-format
  duplicate_format.cpp
  "Event::when: has more than one keyword annotation with the key \"format\""
)
scrydantic_add_compile_fail_test(
  duplicate-deprecated
  duplicate_deprecated.cpp
  "Event::when: has more than one keyword annotation with the key \"deprecated\""
)
scrydantic_add_compile_fail_test(
  duplicate-class-description
  duplicate_class_description.cpp
  "Address has more than one scrydantic::description annotation"
)
scrydantic_add_compile_fail_test(
  format-on-tool
  format_on_tool.cpp
  "scrydantic::bind<^^volume_tools>(): volume_tools::set_volume carries scrydantic::format, which applies to data members and classes"
)
scrydantic_add_compile_fail_test(
  deprecated-on-tool
  deprecated_on_tool.cpp
  "scrydantic::bind<^^volume_tools>(): volume_tools::set_volume carries scrydantic::deprecated, which applies to data members and classes"
)
scrydantic_add_compile_fail_test(
  transparent-zero-members
  transparent_zero_members.cpp
  "Empty carries scrydantic::transparent, so it must declare exactly one data member"
)
scrydantic_add_compile_fail_test(
  transparent-two-members
  transparent_two_members.cpp
  "Pair carries scrydantic::transparent, so it must declare exactly one data member"
)
scrydantic_add_compile_fail_test(
  transparent-with-tag
  transparent_with_tag.cpp
  "Port carries scrydantic::transparent together with an object annotation"
)
scrydantic_add_compile_fail_test(
  transparent-named-member
  transparent_named_member.cpp
  "Port::value: is the sole member of a scrydantic::transparent wrapper and cannot carry scrydantic::name, flatten, skip_null, or emit_null"
)
scrydantic_add_compile_fail_test(
  transparent-optional-member
  transparent_optional_member.cpp
  "Nickname::value: is a std::optional, which the sole member of a scrydantic::transparent wrapper cannot be"
)
scrydantic_add_compile_fail_test(
  transparent-on-member
  transparent_on_member.cpp
  "Server::port: carries scrydantic::transparent, which applies to class types"
)
scrydantic_add_compile_fail_test(
  transparent-on-tool
  transparent_on_tool.cpp
  "scrydantic::bind<^^port_tools>(): port_tools::open carries scrydantic::transparent, which applies to class types"
)
scrydantic_add_compile_fail_test(
  transparent-tool-arguments
  transparent_tool_arguments.cpp
  "Port is a transparent wrapper, not a JSON object"
)
scrydantic_add_compile_fail_test(
  transparent-keys
  transparent_keys.cpp
  "Port is a transparent wrapper, so it has no JSON object keys"
)
scrydantic_add_compile_fail_test(
  transparent-declaration-order
  transparent_declaration_order.cpp
  "Port is a transparent wrapper, so it has no JSON object keys"
)
scrydantic_add_compile_fail_test(
  transparent-recursive
  transparent_recursive.cpp
  "Loop is a recursive transparent wrapper; only plain aggregates can be recursive"
)
scrydantic_add_compile_fail_test(
  transparent-variant-collision
  transparent_variant_collision.cpp
  "that share the JSON kind integer"
)
scrydantic_add_compile_fail_test(
  emit-null-parameter
  emit_null_parameter.cpp
  "scrydantic::bind<^^listing_tools>(): listing_tools::tagged has parameter `tag`: carries scrydantic::emit_null, which undoes a class's skip_null for one member; a parameter list has no skip_null to undo"
)
scrydantic_add_compile_fail_test(
  parameter-misapplied-constraint
  parameter_misapplied_constraint.cpp
  "scrydantic::bind<^^catalog>(): catalog::search has parameter `limit`: carries scrydantic::length, which applies to std::string members, not to int"
)
scrydantic_add_compile_fail_test(
  parameter-duplicate-constraint
  parameter_duplicate_constraint.cpp
  "scrydantic::bind<^^volume_tools>(): volume_tools::set_volume has parameter `level`: has more than one scrydantic::range annotation"
)
scrydantic_add_compile_fail_test(
  parameter-crossed-range
  parameter_crossed_range.cpp
  "scrydantic::apply<^^volume_tools::set_volume>(): volume_tools::set_volume has parameter `level`: carries a scrydantic::range whose min, 10, exceeds its max, 1"
)
scrydantic_add_compile_fail_test(
  parameter-duplicate-key
  parameter_duplicate_key.cpp
  "scrydantic::bind<^^range_tools>(): range_tools::span has parameter `from` and parameter `until`, which both map to the JSON key \"from\""
)
scrydantic_add_compile_fail_test(
  defaulted-skip-null-parameter
  defaulted_skip_null_parameter.cpp
  "scrydantic::bind<^^listing_tools>(): listing_tools::tagged has parameter `tag`: carries scrydantic::skip_null and has a default argument; each says what an argument left out is, so keep the default argument alone"
)
scrydantic_add_compile_fail_test(
  flattened-parameter
  flattened_parameter.cpp
  "scrydantic::bind<^^catalog>(): catalog::search has parameter `page`: carries scrydantic::flatten, which applies to data members; a parameter is one argument under one key"
)
scrydantic_add_compile_fail_test(
  annotated-argument-object
  annotated_argument_object.cpp
  "scrydantic::bind<^^volume_tools>(): volume_tools::set_volume has parameter `volume` carrying scrydantic::description, which applies to an argument; this parameter is the whole argument object, so annotate the members of Volume"
)
scrydantic_add_compile_fail_test(
  annotated-context-parameter
  annotated_context_parameter.cpp
  "scrydantic::bind<^^greeting_tools>(): greeting_tools::greet has parameter `session` carrying scrydantic::description, which applies to an argument; the call context is the host's to supply"
)
scrydantic_add_compile_fail_test(
  annotated-object-parameter
  annotated_object_parameter.cpp
  "Lamp does not satisfy scrydantic::Toolbox: Lamp::dim has parameter `self` carrying scrydantic::name, which applies to an argument; an explicit object parameter is the object the function is called on"
)
scrydantic_add_compile_fail_test(
  wrapped-function-parameter
  wrapped_function_parameter.cpp
  "routes::add<^^catalog::weigh>(): catalog::weigh has parameter `crate`: int* is not a supported reflected value"
)
scrydantic_add_compile_fail_test(
  unbound-function-arguments
  unbound_function_arguments.cpp
  "scrydantic::apply<^^catalog::weigh>(): catalog::weigh has the unnamed parameter 1; an argument synthesized from a parameter is named after it"
)
scrydantic_add_compile_fail_test(
  apply-without-object
  apply_without_object.cpp
  "scrydantic::apply<^^Lamp::dim>(): Lamp::dim is a non-static member function, so it needs an object of Lamp; pass one, as apply(object, arguments)"
)
scrydantic_add_compile_fail_test(
  apply-private-member
  apply_private_member.cpp
  "scrydantic::apply<^^Lamp::dim>(): Lamp::dim is not a public member function"
)
scrydantic_add_compile_fail_test(
  apply-const-object
  apply_const_object.cpp
  "scrydantic::apply<^^Lamp::dim>(): Lamp::dim is not a const member function, and the object is const"
)
scrydantic_add_compile_fail_test(
  annotated-supplied-parameter
  annotated_supplied_parameter.cpp
  "scrydantic::bind<^^report_tools>(): report_tools::export_report has parameter `db` carrying scrydantic::description, which applies to an argument; the host supplies this parameter, through scrydantic::supplier<Database, Session>"
)
scrydantic_add_compile_fail_test(
  supplied-reference-parameter
  supplied_reference_parameter.cpp
  "scrydantic::bind<^^clock_tools>(): clock_tools::wind has parameter `clock` of type Clock&, which cannot be initialized from the Clock that scrydantic::supplier<Clock, Session>::supply() returns"
)
scrydantic_add_compile_fail_test(
  supplier-signature
  supplier_signature.cpp
  "scrydantic::bind<^^report_tools>(): report_tools::export_report has parameter `db`, which scrydantic::supplier<Database, Session> supplies, but that supplier has no static supply() that takes a const Session&"
)
scrydantic_add_compile_fail_test(
  supplied-after-default
  supplied_after_default.cpp
  "scrydantic::bind<^^clock_tools>(): clock_tools::alarms has parameter `clock`, which the context supplies, after parameter `limit`, which has a default argument; a call that leaves an argument to its default passes nothing after it, so declare the supplied parameter before it"
)
scrydantic_add_compile_fail_test(
  apply-refusing-supplier
  apply_refusing_supplier.cpp
  "scrydantic::apply<^^reports::purge>(): reports::purge has parameter `admin`, which scrydantic::supplier<Admin, Session> may refuse to supply, and apply() returns only what the function returns; call try_apply(), which returns the refusal"
)
scrydantic_add_compile_fail_test(
  unsupplied-parameter
  unsupplied_parameter.cpp
  "scrydantic::bind<^^report_tools>(): report_tools::export_report has parameter `db`: const Database& is not a supported reflected value, and scrydantic::supplier<Database, Session> is not defined, so the context does not supply it"
)
scrydantic_add_compile_fail_test(
  mutable-handler
  mutable_handler.cpp
  "is invocable only when it is not const; a handler is called as const, so its call operator must be const, and state it changes must live outside it, such as behind a pointer it captures"
)
scrydantic_add_compile_fail_test(
  keys-of-non-object
  keys_of_non_object.cpp
  "std::variant<Circle> is not a plain aggregate, so it has no JSON object keys"
)
scrydantic_add_compile_fail_test(
  tags-of-non-variant
  tags_of_non_variant.cpp
  "Circle is not a std::variant, so it has no tags"
)
scrydantic_add_compile_fail_test(
  keys-of-endless-recursion
  keys_of_endless_recursion.cpp
  "does not satisfy scrydantic::Encodable: Node::next: Node contains itself through no std::optional, std::vector, or variant, so every value of it is infinite or cyclic and cannot be JSON"
)
scrydantic_add_compile_fail_test(
  fields-of-non-object
  fields_of_non_object.cpp
  "std::variant<Circle> is not a plain aggregate, so it has no JSON object keys"
)
scrydantic_add_compile_fail_test(
  fields-of-endless-recursion
  fields_of_endless_recursion.cpp
  "does not satisfy scrydantic::Encodable: Node::next: Node contains itself through no std::optional, std::vector, or variant, so every value of it is infinite or cyclic and cannot be JSON"
)
scrydantic_add_compile_fail_test(
  field-members-of-non-object
  field_members_of_non_object.cpp
  "std::vector<Point> is not a plain aggregate, so it has no JSON object keys"
)
scrydantic_add_compile_fail_test(
  declaration-order-of-non-object
  declaration_order_of_non_object.cpp
  "std::variant<Circle> is not a plain aggregate, so it has no JSON object keys"
)
scrydantic_add_compile_fail_test(
  enumerators-of-non-enum
  enumerators_of_non_enum.cpp
  "Palette is not an enum, so it has no enumerator names"
)
scrydantic_add_compile_fail_test(
  enumerators-of-unscoped-enum
  enumerators_of_unscoped_enum.cpp
  "Color does not satisfy scrydantic::Encodable: Color is an unscoped enum; reflected enums are enum class"
)
scrydantic_add_compile_fail_test(
  enumerator-named-non-enum
  enumerator_named_non_enum.cpp
  "Palette is not an enum, so it has no enumerator names"
)
scrydantic_add_compile_fail_test(
  enumerator-named-unscoped-enum
  enumerator_named_unscoped_enum.cpp
  "Color does not satisfy scrydantic::Encodable: Color is an unscoped enum; reflected enums are enum class"
)
scrydantic_add_compile_fail_test(
  enumerator-name-non-enum
  enumerator_name_non_enum.cpp
  "Palette is not an enum, so it has no enumerator names"
)
scrydantic_add_compile_fail_test(
  enumerator-name-unscoped-enum
  enumerator_name_unscoped_enum.cpp
  "Color does not satisfy scrydantic::Encodable: Color is an unscoped enum; reflected enums are enum class"
)
scrydantic_add_compile_fail_test(
  constrained-map
  constrained_map.cpp
  "Labels::values: carries scrydantic::items, which applies to std::vector members, not to std::map<"
)
scrydantic_add_compile_fail_test(
  non-string-map-key
  non_string_map_key.cpp
  "Names::by_id: std::map<int, bool> has a key type other than std::string; a JSON object's keys are strings"
)
scrydantic_add_compile_fail_test(
  multimap-member
  multimap_member.cpp
  "int> can hold one key more than once, which a JSON object cannot; use std::map or std::unordered_map"
)
scrydantic_add_compile_fail_test(
  unordered-multimap-member
  unordered_multimap_member.cpp
  "int> can hold one key more than once, which a JSON object cannot; use std::map or std::unordered_map"
)
scrydantic_add_compile_fail_test(
  map-tool-arguments
  map_tool_arguments.cpp
  "int> is a map, whose keys are data; tool arguments are a plain aggregate, whose members name the arguments"
)
scrydantic_add_compile_fail_test(
  validate-unsupported
  validate_unsupported.cpp
  "Derived does not satisfy scrydantic::Encodable: Derived has a base class"
)
scrydantic_add_compile_fail_test(
  default-on-error-required-member
  default_on_error_required_member.cpp
  "Config::port: is required on input, so scrydantic::default_on_error does not apply to it; give it a default member initializer or apply scrydantic::skip_null to a std::optional"
)
scrydantic_add_compile_fail_test(
  default-on-error-required-optional
  default_on_error_required_optional.cpp
  "Config::port: is required on input, so scrydantic::default_on_error does not apply to it; give it a default member initializer or apply scrydantic::skip_null to a std::optional"
)
scrydantic_add_compile_fail_test(
  default-on-error-emit-null-optional
  default_on_error_emit_null_optional.cpp
  "Config::port: is required on input, so scrydantic::default_on_error does not apply to it; give it a default member initializer or apply scrydantic::skip_null to a std::optional"
)
scrydantic_add_compile_fail_test(
  default-on-error-duplicate-member
  default_on_error_duplicate_member.cpp
  "Config::port: has more than one scrydantic::default_on_error annotation"
)
scrydantic_add_compile_fail_test(
  default-on-error-duplicate-class
  default_on_error_duplicate_class.cpp
  "Config has more than one scrydantic::default_on_error annotation"
)
scrydantic_add_compile_fail_test(
  default-on-error-on-enum
  default_on_error_on_enum.cpp
  "Color carries scrydantic::default_on_error_t, which does not apply to enums"
)
scrydantic_add_compile_fail_test(
  default-on-error-on-flatten
  default_on_error_on_flatten.cpp
  "Results::page: carries scrydantic::flatten together with scrydantic::default_on_error; a flattened member has no JSON key or value of its own; annotate the fields of Page instead"
)
scrydantic_add_compile_fail_test(
  default-on-error-on-transparent
  default_on_error_on_transparent.cpp
  "Port carries scrydantic::transparent together with an object annotation"
)
scrydantic_add_compile_fail_test(
  default-on-error-on-transparent-member
  default_on_error_on_transparent_member.cpp
  "Port::value: is the sole member of a scrydantic::transparent wrapper and cannot carry scrydantic::default_on_error"
)
scrydantic_add_compile_fail_test(
  default-on-error-on-tool
  default_on_error_on_tool.cpp
  "scrydantic::bind<^^search_tools>(): search_tools::find carries scrydantic::default_on_error, which applies to data members and classes"
)
scrydantic_add_compile_fail_test(
  default-on-error-defaulted-parameter
  default_on_error_defaulted_parameter.cpp
  "scrydantic::bind<^^search_tools>(): search_tools::find has parameter `limit`: carries scrydantic::default_on_error and has a default argument"
)
scrydantic_add_compile_fail_test(
  default-on-error-required-parameter
  default_on_error_required_parameter.cpp
  "scrydantic::bind<^^search_tools>(): search_tools::find has parameter `limit`: is required on input, so scrydantic::default_on_error does not apply to it; make it a std::optional with scrydantic::skip_null"
)
