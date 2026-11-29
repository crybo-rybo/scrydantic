#pragma once

#if !defined(__cpp_impl_reflection)
#error "Scrydantic requires a compiler implementing P2996 (GCC 16.2 or newer)"
#endif

#include <algorithm>
#include <array>
#include <concepts>
#include <cstddef>
#include <expected>
#include <functional>
#include <memory>
#include <meta>
#include <numeric>
#include <scrydantic/annotations.hpp>
#include <scrydantic/bound_tool.hpp>
#include <scrydantic/codec.hpp>
#include <scrydantic/decode_options.hpp>
#include <scrydantic/detail/binding.hpp>
#include <scrydantic/detail/meta.hpp>
#include <scrydantic/detail/tools.hpp>
#include <scrydantic/error.hpp>
#include <scrydantic/json.hpp>
#include <span>
#include <string>
#include <string_view>
#include <type_traits>
#include <utility>
#include <vector>

/// Reflected tools: functions, namespaces, and toolbox classes annotated with
/// scrydantic::tool become tool contracts (name, description, generated input
/// and output schemas) and handlers that decode their arguments strictly, call
/// the C++ function, and check and encode what it returns.
/// <scrydantic/bound_tool.hpp>,
/// which this header includes, declares what a binding produces: BoundTool, its
/// ToolFunction handler, and ToolDescriptor.
///
/// A binding may give its tools a call context: a type of the host's choosing that
/// a tool function or handler receives by const reference as its leading
/// parameter, such as the identity of the call being serviced. `Context` names
/// it; `void`, the default, means the tools take none, and then a leading
/// parameter of any type is an argument the model supplies. A specialization
/// of scrydantic::supplier lets the context supply a parameter of another type
/// too, in any position.
///
/// Tool discovery reads the declarations that precede the call in the calling
/// translation unit: a namespace is open, so the tools bound are the ones declared
/// in it before the call, and a function's name and description, and its
/// parameters' names, annotations, and default arguments, are the ones its
/// declarations so far give it. Two translation units that see different
/// declarations each bind what they see. The `Tools` template parameter of each
/// entry point records that view; leave it defaulted, or, in a library that
/// wraps these entry points, compute the same default on the wrapper with
/// tools_of() or toolbox_tools_of() and forward it.
///
/// The steps a tool binding is made of are here on their own, for a library that
/// binds functions by rules of its own: arguments_t is the argument object of any
/// function, apply() calls the function with one and returns what it returns, and
/// annotated_functions_of() finds the functions that carry the library's
/// annotation. These read a function's parameters from the declarations so far
/// in the same way, and record what they read in their `Binding` template
/// parameter; leave it defaulted, or, on a wrapper, compute the same default
/// with binding_of() and forward it.
namespace scrydantic {

/// Supplies one parameter of a bound function from the binding's call context.
///
/// Specialize it to give the functions of a binding with the context `Context`
/// what they need from the host, one piece at a time, without making the
/// context a bag that every function depends on whole:
///
///     template <> struct scrydantic::supplier<Database, Session> {
///       static const Database& supply(const Session& session) {
///         return session.database();
///       }
///     };
///
///     [[= scrydantic::tool{"Export the report"}]]
///     Report export_report(std::string name, const Database& db);
///
/// A parameter whose type, without reference and cv-qualifiers, has a supplier
/// for the binding's context is filled in by the host, wherever it stands in
/// the parameter list. It is no member of the argument object and appears in no
/// schema, a default argument of its own is never used, and it takes no
/// Scrydantic annotation. The primary template is declared and not defined: a
/// parameter of any other type is an argument, and one that the codec cannot
/// read fails to compile as before. The leading `const Context&` is the one
/// parameter supplied without a supplier, as the context itself. A binding
/// without a context supplies nothing.
///
/// `supply` is a static member function called with the `const Context&` of the
/// call. What it returns initializes the parameter, as an argument would: a
/// reference is passed on as it is, and a value is held until the function
/// returns and passed as an rvalue, so a value fills a parameter taken by
/// value, by const reference, or by rvalue reference, and only a reference
/// fills one taken by non-const lvalue reference. A supplier that cannot fill a
/// parameter of its type is a compile-time error.
///
/// `supply` may instead return a Result of the value, and then a failed Result
/// refuses the call, as a tool that returns one does: the call ends with that
/// Error, unchanged, and the function does not run. A Result holds no reference;
/// one of a `std::reference_wrapper` fills a reference parameter. The suppliers
/// of one call run in the order of their parameters, after a tool's arguments
/// have decoded, and none runs after one that refused.
///
/// Whether a parameter is supplied follows from the specializations that are
/// declared where the function is bound. C++ requires a specialization to be
/// declared before the first use that looks for it, in every translation unit
/// that has one, with no diagnostic required: declare a supplier next to its
/// parameter type or its context type, so that every binding sees it.
/// @tparam Parameter Type of the parameter, without reference and cv-qualifiers.
/// @tparam Context Call context of the binding.
template <typename Parameter, typename Context> struct supplier;

/// Callables accepted for a particular reflected argument aggregate.
///
/// Handlers receive Args by value, optionally preceded by a `const Context&` when
/// `Context` is not void, and may return a supported value, a Result of one,
/// `void`, or Status. A handler must be invocable when const, as the ToolFunction
/// that stores it calls it: a mutable lambda, or a functor whose call operator is
/// not const, is not one. State a handler changes lives outside it, behind a
/// pointer or reference it captures, in an atomic, or in a toolbox bound with
/// bind() instead.
/// @tparam Handler Callable to check.
/// @tparam Args Argument aggregate satisfying ToolArguments.
/// @tparam Context Call context a handler may take first, or void for none.
template <typename Handler, typename Args, typename Context = void>
concept ToolHandlerFor = ToolArguments<Args> &&
                         detail::tool_handler_problem<Handler, Args, Context>().empty();

/// Classes whose `[[= scrydantic::tool{...}]]` member functions bind() binds as
/// tools of one object.
///
/// A toolbox is a complete class that declares at least one tool member function
/// itself; inherited member functions are not considered. Every tool member must
/// be a public, non-deleted, non-`&&`-qualified function with a valid tool
/// signature, `const` when the toolbox is, and the tool names must be distinct.
/// A member with an explicit object parameter is instead called on the toolbox as
/// an lvalue, `const` when the toolbox is, which must initialize that parameter:
/// it may not be an rvalue reference, nor a non-const reference when the toolbox
/// is const, and a by-value parameter needs a toolbox it can copy.
/// Binding reports the first violation with the member's name and the reason.
/// @tparam Type Toolbox class, `const` for a const toolbox.
/// @tparam Context Call context a tool member function may take first, or void.
template <typename Type, typename Context = void>
concept Toolbox = detail::toolbox_problem(^^Type, ^^Context).empty();

/// The functions of a namespace or a class that carry an annotation, in
/// declaration order.
///
/// This is the walk bind() finds tools with, for a library that marks functions
/// with an annotation of its own. It visits the functions the scope declares
/// itself before the point of evaluation, whatever their access; function
/// templates, and the members a class inherits, are not among them. A scope may
/// also hold templates and namespace aliases, which std::meta::annotations_of
/// throws on and which this walk passes over.
/// @param scope Reflection of a namespace or of a complete class.
/// @param annotation Reflection of the annotation's type, or of an annotation
/// class template, which an annotation of any specialization matches.
/// @return Reflections of the functions that carry the annotation.
consteval std::vector<std::meta::info>
annotated_functions_of(const std::meta::info scope, const std::meta::info annotation) {
  return detail::annotated_functions_of(scope, std::meta::is_type(annotation)
                                                   ? std::meta::dealias(annotation)
                                                   : annotation);
}

/// Reflects how arguments_t and apply() bind a function: its parameter list as
/// the declarations that precede the point of evaluation give it.
///
/// This is the default of their `Binding` parameter. A library that wraps them
/// computes the same default on its own entry point and forwards it, so the
/// parameters' names, annotations, and default arguments are the ones its
/// caller's translation unit sees. A function whose parameters cannot form an
/// argument object yields a binding that records why, which arguments_t and
/// apply() report.
/// @param function Reflection of a function, which needs no annotation.
/// @param context Reflection of the call context type, or of `void` for none.
/// @return Reflection of the binding type.
consteval std::meta::info binding_of(const std::meta::info function,
                                     const std::meta::info context) {
  const auto reason = detail::function_problem(function, context);
  if (reason.empty()) {
    return detail::bound_function_of(function, context);
  }
  return std::meta::substitute(^^detail::unbound_function,
                               {
                                   detail::constant_text(detail::call_diagnostic(
                                       "scrydantic::apply", function, reason))});
}

/// The argument object of a function, formed from its parameters as bind() forms
/// a tool's.
///
/// The function needs no scrydantic::tool annotation; what it is named and what
/// becomes of its result are the caller's to decide. Its parameters, without an
/// explicit object parameter, an optional leading `const Context&`, and those
/// that the context supplies through a scrydantic::supplier, are either
/// nothing, which gives an object without members that decodes from `{}`; one
/// plain aggregate, which is the object itself; or any other list of named
/// parameters of supported types, which gives an aggregate with one member per
/// parameter, named after it. The type satisfies ToolArguments, so
/// input_schema_v is its schema, decode() reads it, and keys_v lists its keys.
/// A function that breaks these rules fails to compile with its name and the
/// reason, the text arguments_diagnostic() returns.
///
/// A parameter that becomes a member takes the annotations a data member
/// takes, but for flatten and emit_null, and the member carries them, another
/// library's included: a description, a name, a constraint, or a check on a
/// parameter means what it means on a member. No other parameter takes a
/// Scrydantic annotation.
///
/// The member has the parameter's type, without references and cv-qualifiers,
/// and is required. A parameter with a default argument is the exception: its
/// member is a `std::optional` of that type, which decoding leaves disengaged
/// when the input leaves the member out and engages when the input gives it.
/// The input may leave it out but may not give `null` for it, unless the
/// parameter's own type is a `std::optional`; the schema is the parameter
/// type's, with no `default`, since the value of a default argument cannot be
/// read. Default arguments are the last parameters', and a call can leave out
/// only its last arguments, so an input that gives a later one of these members
/// without an earlier one does not decode. A lone aggregate parameter is the
/// whole object, which is always given, so its default argument is never used.
/// @tparam Function Reflection of a free function, a static member function, or
/// a non-static member function.
/// @tparam Context Call context the function may take first, or void for none.
/// @tparam Binding Leave defaulted: the parameters of `Function` as the
/// declarations before this point give them. See binding_of().
template <std::meta::info Function, typename Context = void,
          typename Binding = typename[:binding_of(Function, ^^Context):]>
using arguments_t = detail::function_arguments_t<Binding>;

/// Calls a function with a decoded argument object and returns exactly what the
/// function returns.
///
/// The arguments are spread over the parameters: nothing, the whole object, or
/// one member per parameter, each moved into its parameter. Nothing is asked of
/// the return type: `void`, a reference, a Result, and a type that Scrydantic
/// cannot encode all pass through as they are.
///
/// A member that stands for a parameter with a default argument is passed while
/// it is engaged. The call ends before the first such member that is
/// disengaged, which leaves that parameter and every one after it to its
/// default argument. decode() produces no object that engages a member after a
/// disengaged one; in one built by hand, such a member is not passed.
/// @tparam Function Reflection of a free function or a static member function.
/// @tparam Context Leave defaulted, or void: this overload has no call context.
/// @tparam Binding Leave defaulted, as for arguments_t, or forward the one the
/// argument object was named with.
/// @param arguments Argument object to consume.
/// @return What the function returned.
template <std::meta::info Function, typename Context = void,
          typename Binding = typename[:binding_of(Function, ^^Context):]>
  requires std::is_void_v<Context>
decltype(auto) apply(arguments_t<Function, Context, Binding>&& arguments) {
  return detail::apply_binding<Binding, Context>(static_cast<void*>(nullptr),
                                                 detail::no_context{}, arguments);
}

/// Calls a function of a binding that has a call context.
///
/// The context goes to a function that takes a leading `const Context&`, and is
/// left out for one that does not, so a wrapper calls both the same way. The
/// parameters that the context supplies through a scrydantic::supplier are
/// filled in from it, each in its place among the arguments. A supplier that
/// returns a Result may refuse, which this return type cannot say, so a
/// function with such a parameter does not compile here: call try_apply().
/// Otherwise this is apply(arguments).
/// @tparam Function Reflection of a free function or a static member function.
/// @tparam Context Call context type, which is not void. It is always named,
/// never deduced from `context`.
/// @tparam Binding Leave defaulted, as for arguments_t, or forward the one the
/// argument object was named with.
/// @param context Call context passed through to the function.
/// @param arguments Argument object to consume.
/// @return What the function returned.
template <std::meta::info Function, typename Context,
          typename Binding = typename[:binding_of(Function, ^^Context):]>
  requires(!std::is_void_v<Context>)
decltype(auto) apply(const std::type_identity_t<Context>& context,
                     arguments_t<Function, Context, Binding>&& arguments) {
  return detail::apply_binding<Binding, Context>(static_cast<void*>(nullptr), context,
                                                 arguments);
}

/// Calls a non-static member function on an object.
///
/// The call is `object.function(...)` with `object` as the lvalue it is, so it
/// must be able to call the function as any member call requires: a `const`
/// object calls a const member function, no lvalue calls a `&&`-qualified one,
/// and an explicit object parameter is initialized from the object, as Toolbox
/// describes. A free or static member function ignores the object, so a wrapper
/// can call every function of a class the same way. A call the object cannot
/// make, or one on a private member, fails to compile with the reason that
/// member_call_diagnostic<Function, Object>() gives. Otherwise this is
/// apply(arguments).
/// @tparam Function Reflection of the function.
/// @tparam Context Leave defaulted, or void: this overload has no call context.
/// @tparam Binding Leave defaulted, as for arguments_t, or forward the one the
/// argument object was named with.
/// @tparam Object Class of the object, `const` for a const object.
/// @param object Object to call the function on.
/// @param arguments Argument object to consume.
/// @return What the function returned.
template <
    std::meta::info Function, typename Context = void,
    typename Binding = typename[:binding_of(Function, (^^Context)):], typename Object>
  requires std::is_void_v<Context>
decltype(auto) apply(Object& object,
                     arguments_t<Function, Context, Binding>&& arguments) {
  return detail::apply_binding<Binding, Context>(std::addressof(object),
                                                 detail::no_context{}, arguments);
}

/// Calls a non-static member function on an object, in a binding that has a
/// call context.
///
/// This is apply(object, arguments) with the context of apply(context,
/// arguments).
/// @tparam Function Reflection of the function.
/// @tparam Context Call context type, which is not void. It is always named,
/// never deduced from `context`.
/// @tparam Binding Leave defaulted, as for arguments_t, or forward the one the
/// argument object was named with.
/// @tparam Object Class of the object, `const` for a const object.
/// @param object Object to call the function on.
/// @param context Call context passed through to the function.
/// @param arguments Argument object to consume.
/// @return What the function returned.
template <
    std::meta::info Function, typename Context,
    typename Binding = typename[:binding_of(Function, (^^Context)):], typename Object>
  requires(!std::is_void_v<Context>)
decltype(auto) apply(Object& object, const std::type_identity_t<Context>& context,
                     arguments_t<Function, Context, Binding>&& arguments) {
  return detail::apply_binding<Binding, Context>(std::addressof(object), context,
                                                 arguments);
}

/// Calls a function as apply(context, arguments) does, and returns a supplier's
/// refusal instead of calling it.
///
/// apply() returns exactly what the function returns, so it has no place for
/// the Error of a supplier that refuses, and does not compile for a function
/// with a parameter whose supplier returns a Result. This returns a Result
/// instead: failed with that Error, unchanged, when a supplier refused, in
/// which case the function was not called, and otherwise holding what the
/// function returned, moved into it. A function that returns `void` gives a
/// Status, one that returns a Result gives a Result of that Result, so the two
/// failures stay apart, and one that returns an lvalue reference gives a Result
/// of a `std::reference_wrapper`, since a Result holds no reference. A function
/// with no supplier that may refuse is called the same way and always succeeds,
/// so a wrapper can call every function through this.
/// @tparam Function Reflection of a free function or a static member function.
/// @tparam Context Call context type, which is not void. It is always named,
/// never deduced from `context`.
/// @tparam Binding Leave defaulted, as for arguments_t, or forward the one the
/// argument object was named with.
/// @param context Call context that the suppliers read and a leading
/// `const Context&` receives.
/// @param arguments Argument object to consume.
/// @return What the function returned, or the Error of the supplier that
/// refused.
template <std::meta::info Function, typename Context,
          typename Binding = typename[:binding_of(Function, ^^Context):]>
  requires(!std::is_void_v<Context>)
[[nodiscard]] auto try_apply(const std::type_identity_t<Context>& context,
                             arguments_t<Function, Context, Binding>&& arguments) {
  return detail::try_apply_binding<Binding, Context>(static_cast<void*>(nullptr),
                                                     context, arguments);
}

/// Calls a non-static member function on an object as apply(object, context,
/// arguments) does, and returns a supplier's refusal instead of calling it.
///
/// This is try_apply(context, arguments) with the object of apply(object,
/// arguments).
/// @tparam Function Reflection of the function.
/// @tparam Context Call context type, which is not void. It is always named,
/// never deduced from `context`.
/// @tparam Binding Leave defaulted, as for arguments_t, or forward the one the
/// argument object was named with.
/// @tparam Object Class of the object, `const` for a const object.
/// @param object Object to call the function on.
/// @param context Call context that the suppliers read and a leading
/// `const Context&` receives.
/// @param arguments Argument object to consume.
/// @return What the function returned, or the Error of the supplier that
/// refused.
template <
    std::meta::info Function, typename Context,
    typename Binding = typename[:binding_of(Function, (^^Context)):], typename Object>
  requires(!std::is_void_v<Context>)
[[nodiscard]] auto try_apply(Object& object,
                             const std::type_identity_t<Context>& context,
                             arguments_t<Function, Context, Binding>&& arguments) {
  return detail::try_apply_binding<Binding, Context>(std::addressof(object), context,
                                                     arguments);
}

/// Reflects the tools bind<^^Entity, Context>() binds: the tool functions a
/// namespace declares before the point of evaluation, or the one function.
///
/// This is the default of bind()'s `Tools` parameter. A library that wraps bind()
/// computes the same default on its own entry point and forwards it, so the tools
/// are the ones its caller's translation unit sees. An entity that cannot be bound
/// yields the empty set, and bind() reports why.
/// @param entity Reflection of a tool function, a static member function, or a
/// namespace.
/// @param context Reflection of the call context type, or of `void` for none.
/// @return Reflection of the tool set type.
consteval std::meta::info tools_of(const std::meta::info entity,
                                   const std::meta::info context) {
  if (!detail::entity_problem(entity, context).empty()) {
    return ^^detail::tool_set<>;
  }
  return detail::tool_set_of(std::meta::is_namespace(entity)
                                 ? annotated_functions_of(entity, ^^tool)
                                 : std::vector{entity},
                             context);
}

/// Reflects the tools bind<Context>(std::shared_ptr<Toolbox>) binds: the tool
/// member functions of the toolbox class, in declaration order.
///
/// This is the default of that bind()'s `Tools` parameter; see tools_of().
/// @param type Reflection of the toolbox type, `const` for a const toolbox.
/// @param context Reflection of the call context type, or of `void` for none.
/// @return Reflection of the tool set type.
consteval std::meta::info toolbox_tools_of(const std::meta::info type,
                                           const std::meta::info context) {
  if (!detail::toolbox_problem(type, context).empty()) {
    return ^^detail::tool_set<>;
  }
  return detail::tool_set_of(annotated_functions_of(detail::plain_type(type), ^^tool),
                             context);
}

/// Binds a callable whose arguments are a reflected aggregate.
///
/// The returned handler decodes its JSON input, a view or text as ToolFunction
/// describes, strictly into `Args`, invokes the callable as const with it,
/// preceded by the context when the callable accepts one, and checks and encodes
/// the typed return. State that calls change therefore lives outside the
/// callable, as ToolHandlerFor describes. The callable may return a supported
/// value, a Result of one, `void`, or Status; the last two answer `{}` on
/// success. The argument schema is input_schema_v<Args>.
///
/// What comes back is the bare handler, which has nowhere to carry a schema. A
/// host that builds a BoundTool around it sets `input_schema` from
/// input_schema_v<Args> and, to publish what the callable returns, `output_schema`
/// from schema_v of that type; bind() does both for an annotated function.
///
/// The template is unconstrained so that a rejected type fails with a diagnostic
/// naming the offending member and the reason; ToolArguments and ToolHandlerFor
/// are the SFINAE-friendly form of the same checks.
/// @tparam Args Complete reflected argument aggregate satisfying ToolArguments.
/// @tparam Context Call context the handler may take first, or void for none.
/// @tparam Handler Move-constructible callable, invocable when const, satisfying
/// ToolHandlerFor<Handler, Args, Context>.
/// @param handler Callable invoked as const with Args moved by value.
/// @param options What argument decoding accepts beyond strict rules; strict by
/// default.
/// @return The type-erased handler.
template <typename Args, typename Context = void, typename Handler>
[[nodiscard]] ToolFunction<Context> bind_handler(Handler&& handler,
                                                 const DecodeOptions& options = {}) {
  constexpr std::string_view arguments_problem =
      detail::tool_arguments_diagnostic<Args>();
  static_assert(arguments_problem.empty(), arguments_problem);
  if constexpr (!arguments_problem.empty()) {
    return {};
  } else {
    constexpr std::string_view handler_problem =
        detail::tool_handler_diagnostic<Handler, Args, Context>();
    static_assert(handler_problem.empty(), handler_problem);
    if constexpr (!handler_problem.empty()) {
      return {};
    } else {
      return detail::make_tool_handler<Args, Context>(std::forward<Handler>(handler),
                                                      options);
    }
  }
}

/// Binds one annotated function, or every annotated function of a namespace.
///
/// `bind<^^forecast>()` binds a function declared with
/// `[[= scrydantic::tool{"description"}]]`; `bind<^^npc_tools>()` binds every
/// function so declared directly in that namespace, in declaration order. A tool
/// is named after the function unless a scrydantic::name annotation overrides it.
/// Its parameters, without an optional leading `const Context&` and those that
/// the context supplies through a scrydantic::supplier, are either nothing
/// (the tool takes `{}`), one plain aggregate (the argument object, as for
/// bind_handler()), or any other list of named parameters of supported types,
/// which is synthesized into an argument object with one member per parameter,
/// annotated as the parameter is, and required unless the parameter has a
/// default argument, which a call that leaves the member out then uses:
/// arguments_t has the rules. It returns what a bind_handler() callable may
/// return: a function that returns `T` or `Result<T>` gives its tool the output
/// schema schema_v<T>, and one that returns `void` or Status gives it none. A
/// function that breaks these rules fails to compile with its name and the
/// reason.
/// @tparam Entity Reflection of a tool function, a static member function, or a
/// namespace.
/// @tparam Context Call context the tools may take first, or void for none.
/// @tparam Tools Leave defaulted: the tools `Entity` holds at the call site, each
/// with the name, description, and parameters seen there.
/// @param options What argument decoding accepts beyond strict rules; strict by
/// default.
/// @return The bound tools, in declaration order.
template <std::meta::info Entity, typename Context = void,
          typename Tools = typename[:tools_of(Entity, ^^Context):]>
[[nodiscard]] std::vector<BoundTool<Context>> bind(const DecodeOptions& options = {}) {
  constexpr std::string_view problem =
      detail::entity_tools_diagnostic<Entity, Context>("scrydantic::bind");
  static_assert(problem.empty(), problem);
  if constexpr (!problem.empty()) {
    return {};
  } else {
    return detail::bound_tools<Context>(Tools{}, std::shared_ptr<void>{}, options);
  }
}

/// Binds a shared toolbox: every tool member function of `Toolbox`, bound to this
/// object.
///
/// The member functions follow the rules of bind<^^function>(). Each handler holds
/// a copy of the pointer, so the toolbox lives while any of them does. A `const`
/// toolbox admits only const member functions. A member function with an
/// explicit object parameter is called on the toolbox, which must initialize
/// that parameter as an lvalue, `const` when the toolbox is.
/// @tparam Context Call context the tools may take first, or void for none.
/// @tparam Toolbox Class satisfying Toolbox<Toolbox, Context>.
/// @tparam Tools Leave defaulted: the tool member functions of `Toolbox` as the
/// call site sees them, since an out-of-class definition can annotate a member
/// in some translation units only.
/// @param toolbox Toolbox to share. A null pointer binds no tools.
/// @param options What argument decoding accepts beyond strict rules; strict by
/// default.
/// @return The bound tools, in declaration order, or none for a null toolbox.
template <typename Context = void, typename Toolbox,
          typename Tools = typename[:toolbox_tools_of(^^Toolbox, ^^Context):]>
[[nodiscard]] std::vector<BoundTool<Context>> bind(std::shared_ptr<Toolbox> toolbox,
                                                   const DecodeOptions& options = {}) {
  constexpr std::string_view problem = detail::toolbox_diagnostic<Toolbox, Context>();
  static_assert(problem.empty(), problem);
  if constexpr (!problem.empty()) {
    return {};
  } else {
    if (toolbox == nullptr) {
      return {};
    }
    return detail::bound_tools<Context>(Tools{}, toolbox, options);
  }
}

/// Describes the tools bind<^^Entity, Context>() would bind, without handlers.
///
/// Each descriptor holds the name, the description, and the input and output
/// schemas that bind() gives the tool. The descriptors are constant expressions,
/// so a host can build a manifest at compile time.
/// @tparam Entity Reflection of a tool function, a static member function, or a
/// namespace.
/// @tparam Context Call context the tools may take first, or void for none.
/// @tparam Tools Leave defaulted, as for bind().
/// @return One descriptor per tool, in declaration order.
template <std::meta::info Entity, typename Context = void,
          typename Tools = typename[:tools_of(Entity, ^^Context):]>
[[nodiscard]] constexpr auto describe() {
  constexpr std::string_view problem =
      detail::entity_tools_diagnostic<Entity, Context>("scrydantic::describe");
  static_assert(problem.empty(), problem);
  return detail::tool_descriptors(Tools{});
}

/// Describes the tools bind<Context>(std::shared_ptr<Toolbox>) would bind,
/// without a toolbox object or handlers.
/// @tparam Toolbox Class satisfying Toolbox<Toolbox, Context>.
/// @tparam Context Call context the tools may take first, or void for none.
/// @tparam Tools Leave defaulted, as for bind().
/// @return One descriptor per tool, in declaration order.
template <typename Toolbox, typename Context = void,
          typename Tools = typename[:toolbox_tools_of(^^Toolbox, ^^Context):]>
[[nodiscard]] constexpr auto describe() {
  constexpr std::string_view problem = detail::toolbox_diagnostic<Toolbox, Context>();
  static_assert(problem.empty(), problem);
  return detail::tool_descriptors(Tools{});
}

/// Bound tools gathered to be called by name, as a host serving a model's tool
/// calls looks them up.
///
/// A set owns its tools and keeps them in the order it was given them, so
/// tools() lists them as they were bound; it also indexes them by name, so find()
/// and invoke() take logarithmic time. Names are unique within a set, which
/// make() enforces, since a model that calls a tool by name could never reach the
/// second of two. The set lends its tools out read-only, so that no caller can
/// rename one under the index, and a tool lent out can still be called, since a
/// handler is const-callable. invoke() calls one by the name the model used and
/// answers a name the set does not hold. Calling changes nothing in the set, so
/// a const set serves calls, and several threads may call one set at once when
/// its tools allow concurrent calls: see ToolFunction. A set is move-only, as its
/// handlers are, and moving it keeps its index. To add or remove tools, take them
/// back with release() and make a new set.
/// @tparam Context Call context every tool's handler receives, or void for none.
template <typename Context = void> class ToolSet {
public:
  /// Builds a set with no tools, in which every name is unknown.
  ToolSet() = default;
  /// Deleted: the handlers are move-only, and spelling it out keeps
  /// std::is_copy_constructible honest, which a vector of them alone does not.
  ToolSet(const ToolSet&) = delete;
  /// Deleted, as the copy constructor is.
  ToolSet& operator=(const ToolSet&) = delete;
  /// Takes the other set's tools and index, leaving it empty.
  ToolSet(ToolSet&&) noexcept = default;
  /// Replaces this set's tools and index with the other set's, leaving it empty.
  /// @return This set.
  ToolSet& operator=(ToolSet&&) noexcept = default;

  /// Gathers tools, typically the concatenated results of bind() calls, into a
  /// set.
  ///
  /// It fails when a tool has no handler, as a BoundTool built by hand without
  /// an `invoke` has none, or when two tools share a name. The Error's `message`
  /// names one such tool, as a JSON string literal, such as `tool "count" has no
  /// handler` or `two tools are named "count"`, and its `model_message` is
  /// empty: the model has not been given the tools yet, and could not act on a
  /// fault of the host's.
  /// @param tools Tools to own, in the order to list them. A failure destroys
  /// them.
  /// @return The set, or the error that names the tool it refused.
  [[nodiscard]] static Result<ToolSet> make(std::vector<BoundTool<Context>> tools) {
    ToolSet set{};
    set.tools_ = std::move(tools);
    const auto unhandled = std::ranges::find_if(
        set.tools_, [](const BoundTool<Context>& tool) { return !tool.invoke; });
    if (unhandled != set.tools_.end()) {
      return std::unexpected(detail::missing_handler_error(unhandled->name));
    }
    set.by_name_.resize(set.tools_.size());
    std::iota(set.by_name_.begin(), set.by_name_.end(), std::size_t{0});
    std::ranges::sort(set.by_name_, {}, set.name_at());
    const auto duplicate = std::ranges::adjacent_find(set.by_name_, {}, set.name_at());
    if (duplicate != set.by_name_.end()) {
      return std::unexpected(detail::duplicate_tool_error(set.tools_[*duplicate].name));
    }
    return set;
  }

  /// Looks a tool up by name, to read its contract or to call it directly.
  /// @param name Exact tool name; there is no prefix or case-insensitive match.
  /// @return The tool named `name`, valid while the set lives and is not moved
  /// from or assigned to, or nullptr when there is none.
  [[nodiscard]] const BoundTool<Context>*
  find(const std::string_view name) const noexcept {
    const auto found = std::ranges::lower_bound(by_name_, name, {}, name_at());
    if (found == by_name_.end() || tools_[*found].name != name) {
      return nullptr;
    }
    return &tools_[*found];
  }

  /// Calls the tool named `name` with `arguments` as JSON text.
  ///
  /// A string literal, `std::string`, or `std::string_view` can be passed as it
  /// is. A name the set does not hold fails with unknown_tool_error(), which
  /// tells the model the names it does, in set order. Any other result, failure
  /// included, is the tool's own.
  /// @tparam Text Any type convertible to `std::string_view`.
  /// @param name Tool name the model called.
  /// @param arguments JSON argument object text the model supplied.
  /// @return What the tool returned, or the unknown-tool error.
  template <std::convertible_to<std::string_view> Text>
  [[nodiscard]] Result<Json> invoke(const std::string_view name,
                                    const Text& arguments) const
    requires std::is_void_v<Context>
  {
    return call(name, std::string_view{arguments});
  }

  /// Calls the tool named `name` with `arguments`.
  ///
  /// A name the set does not hold fails with unknown_tool_error(), which tells the
  /// model the names it does, in set order. Any other result, failure included, is
  /// the tool's own.
  /// @param name Tool name the model called.
  /// @param arguments JSON argument object the model supplied.
  /// @return What the tool returned, or the unknown-tool error.
  [[nodiscard]] Result<Json> invoke(const std::string_view name, Json arguments) const
    requires std::is_void_v<Context>
  {
    return call(name, std::move(arguments));
  }

  /// Calls the tool named `name` with arguments the host has already parsed.
  ///
  /// The view may show any part of a larger document, such as the member of a
  /// request that holds the arguments; the tool decodes it in place, as
  /// ToolFunction describes. Otherwise this is invoke(name, arguments) with the
  /// arguments as text.
  /// @param name Tool name the model called.
  /// @param arguments View of the JSON argument object the model supplied.
  /// @return What the tool returned, or the unknown-tool error.
  [[nodiscard]] Result<Json> invoke(const std::string_view name,
                                    const JsonView& arguments) const
    requires std::is_void_v<Context>
  {
    return call(name, arguments);
  }

  /// Calls the tool named `name` with the call context and `arguments` as JSON text.
  ///
  /// It answers an unknown name as invoke(name, arguments) does for a set
  /// without a context.
  /// @tparam Text Any type convertible to `std::string_view`.
  /// @param name Tool name the model called.
  /// @param context Call context passed through to the tool.
  /// @param arguments JSON argument object text the model supplied.
  /// @return What the tool returned, or the unknown-tool error.
  template <std::convertible_to<std::string_view> Text>
  [[nodiscard]] Result<Json> invoke(const std::string_view name,
                                    const detail::context_argument_t<Context>& context,
                                    const Text& arguments) const
    requires(!std::is_void_v<Context>)
  {
    return call(name, context, std::string_view{arguments});
  }

  /// Calls the tool named `name` with the call context and `arguments`.
  ///
  /// It answers an unknown name as invoke(name, arguments) does for a set
  /// without a context.
  /// @param name Tool name the model called.
  /// @param context Call context passed through to the tool.
  /// @param arguments JSON argument object the model supplied.
  /// @return What the tool returned, or the unknown-tool error.
  [[nodiscard]] Result<Json> invoke(const std::string_view name,
                                    const detail::context_argument_t<Context>& context,
                                    Json arguments) const
    requires(!std::is_void_v<Context>)
  {
    return call(name, context, std::move(arguments));
  }

  /// Calls the tool named `name` with the call context and arguments the host
  /// has already parsed.
  ///
  /// This is invoke(name, context, arguments) with the arguments as the view
  /// that invoke(name, view) takes.
  /// @param name Tool name the model called.
  /// @param context Call context passed through to the tool.
  /// @param arguments View of the JSON argument object the model supplied.
  /// @return What the tool returned, or the unknown-tool error.
  [[nodiscard]] Result<Json> invoke(const std::string_view name,
                                    const detail::context_argument_t<Context>& context,
                                    const JsonView& arguments) const
    requires(!std::is_void_v<Context>)
  {
    return call(name, context, arguments);
  }

  /// Lists the tools, for publishing them to a model, or to call one directly.
  /// @return Every tool, in the order make() was given them.
  [[nodiscard]] std::span<const BoundTool<Context>> tools() const noexcept {
    return tools_;
  }

  /// Gives the tools back, leaving the set empty, so that a host can add to
  /// them or drop some and make() a set again.
  /// @return Every tool, in the order make() was given them.
  [[nodiscard]] std::vector<BoundTool<Context>> release() noexcept {
    by_name_.clear();
    return std::exchange(tools_, {});
  }

private:
  // What every invoke() does. `arguments` are what the tool's handler is called
  // with: the context, when the set has one, and the argument object as text
  // or as a view.
  template <typename... Arguments>
  [[nodiscard]] Result<Json> call(const std::string_view name,
                                  Arguments&&... arguments) const {
    const BoundTool<Context>* const tool = find(name);
    if (tool == nullptr) {
      return std::unexpected(unknown_tool(name));
    }
    return tool->invoke(std::forward<Arguments>(arguments)...);
  }

  // Why the set holds no tool named `name`, listing the ones it does.
  [[nodiscard]] Error unknown_tool(const std::string_view name) const {
    std::vector<std::string_view> names(tools_.size());
    std::ranges::transform(tools_, names.begin(), &BoundTool<Context>::name);
    return unknown_tool_error(name, names);
  }

  // Projects a position in tools_ onto its tool's name, the key by_name_ is
  // sorted by.
  [[nodiscard]] auto name_at() const noexcept {
    return [this](const std::size_t position) noexcept -> std::string_view {
      return tools_[position].name;
    };
  }

  std::vector<BoundTool<Context>> tools_{};
  // Positions in tools_, sorted by name, so that a lookup is a binary search and
  // make() finds a duplicate name next to its twin. Positions rather than views
  // of the names, so the index stays valid when the set moves.
  std::vector<std::size_t> by_name_{};
};

} // namespace scrydantic
