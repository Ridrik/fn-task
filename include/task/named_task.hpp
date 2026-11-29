#ifndef TASK_NAMED_TASK_HPP
#define TASK_NAMED_TASK_HPP

#include <algorithm>
#include <cstddef>
#include <tuple>
#include <type_traits>
#include <utility>

#include "deductors.hpp"
#include "function_traits.hpp"
#include "payload.hpp"

namespace fn {

template <auto binder, typename Task, typename Payload, typename BaseSignature,
          bool IsConst = false, bool LVRef = false, bool RVRef = false, bool IsNoExcept = false>
struct NamedTaskInvoker;

template <std::size_t... Is, Binder<Is...> binder, typename Task, typename F, typename... BoundArgs,
          typename Ret, typename... Args, bool IsConst, bool LVRef, bool RVRef, bool IsNoExcept>
struct NamedTaskInvoker<binder, Task, PayloadImpl<F, BoundArgs...>, Ret(Args...), IsConst, LVRef,
                        RVRef, IsNoExcept> {
    template <typename T>
    using ApplyQualifiers = std::conditional_t<
        LVRef, std::conditional_t<IsConst, const T, T>&,
        std::conditional_t<RVRef,
                           std::remove_reference_t<std::conditional_t<IsConst, const T, T>>&&,
                           std::conditional_t<IsConst, const T, T>>>;

    template <typename T>
    using Convert = ApplyQualifiers<T>;

    static constexpr bool kRefLess = !LVRef && !RVRef;

    template <typename Ft, typename... Argst>
    static constexpr bool kInvocableVerifierV =
        kRefLess
            ? (IsNoExcept  // NOLINT
                   ? is_any_compatible_nothrow_invocable_b<IsCallArg, Ft, Argst...>
                   : is_any_compatible_invocable_b<IsCallArg, Ft, Argst...>)
            : (IsNoExcept
                   ? is_any_compatible_nothrow_invocable_b<IgnoreExpansionPolicyOnRefInvocation, Ft,
                                                           Argst...>
                   : is_any_compatible_invocable_b<IgnoreExpansionPolicyOnRefInvocation, Ft,
                                                   Argst...>);

    template <typename, typename>
    struct UnwrapTester;

    template <typename f, typename... TestArgs>
    struct UnwrapTester<f, std::tuple<TestArgs...>> {
        static constexpr auto kValid = kInvocableVerifierV<F, TestArgs...>;
    };

    FORCE_INLINE Ret operator()(Args... args) const noexcept(IsNoExcept) {
        if constexpr (!kIsIndicelessBinder<binder>) {
            using ArgsOrderTuple =
                rebind_call_and_bound<std::tuple<Args...>, std::tuple<Convert<BoundArgs>...>,
                                      binder>::type;
            static_assert(UnwrapTester<Convert<F>, ArgsOrderTuple>::kValid,
                          "F is not callable with the provided arguments.");
            static constexpr auto kInvokeCompatible = kRefLess;
            if constexpr (kInvokeCompatible) {
                return std::move((static_cast<const Task&>(*this)).payload_)
                    .template invokeCompatible<IsCallArg, Is...>(std::forward<Args>(args)...);
            } else {
                return std::move((static_cast<const Task&>(*this)).payload_)
                    .template invokeCompatible<IgnoreExpansionPolicyOnRefInvocation, Is...>(
                        std::forward<Args>(args)...);
            }
        } else if constexpr (binder != Binding::kFront &&
                             kInvocableVerifierV<Convert<F>,
                                                 CallArgTag<decltype(std::forward<Args>(args))>...,
                                                 Convert<BoundArgs>...>) {
            if constexpr (kRefLess) {
                return std::move((static_cast<const Task&>(*this)).payload_)
                    .invokeCompatible(std::forward<Args>(args)...);
            } else {
                return std::forward_like<ApplyQualifiers<Task>>(
                           (static_cast<const Task&>(*this)).payload_)
                    .template invokeCompatible<IgnoreExpansionPolicyOnRefInvocation>(
                        std::forward<Args>(args)...);
            }
        } else if constexpr (binder != Binding::kBack &&
                             kInvocableVerifierV<
                                 Convert<F>, Convert<BoundArgs>...,
                                 CallArgTag<decltype(std::forward<Args>(args))>...>) {
            if constexpr (kRefLess) {
                return std::move((static_cast<const Task&>(*this)).payload_)
                    .invokeFrontCompatible(std::forward<Args>(args)...);
            } else {
                return std::forward_like<ApplyQualifiers<Task>>(
                           (static_cast<const Task&>(*this)).payload_)
                    .template invokeFrontCompatible<IgnoreExpansionPolicyOnRefInvocation>(
                        std::forward<Args>(args)...);
            }
        } else {
            static_assert(AlwaysFalse<F>::value,
                          "Given callable is not invocable with the provided arguments");
        }
    }
};

template <std::size_t... Is, Binder<Is...> binder, typename Task, typename Payload,
          typename Signature>
    requires(!IsBaseSignature<Signature>)
struct NamedTaskInvoker<binder, Task, Payload, Signature>
    : NamedTaskInvoker<binder, Task, Payload, typename FunctionTraits<Signature>::base_signature,
                       FunctionTraits<Signature>::kIsConst, FunctionTraits<Signature>::kIsLValueRef,
                       FunctionTraits<Signature>::kIsRValueRef,
                       FunctionTraits<Signature>::kIsNoExcept> {};

template <typename S, auto binder, typename F, typename... BoundArgs>
struct NamedTask;

/**
 * @brief Typed, Bound and deferred Callable. Signature  supports constness, reference qualifiers
 * and noexcept specifier.
 *
 */
template <typename S, std::size_t... Is, Binder<Is...> binder, typename FHolder,
          typename... BoundArgs>
    requires((kIsFunctionTag<FHolder> ||
              FunctionTraits<std::remove_reference_t<
                  std::unwrap_reference_t<UnwrapBoundRefWrapT<FHolder>>>>::kValid) &&
             FunctionTraits<S>::kValid)
struct NamedTask<S, binder, FHolder, BoundArgs...>
    : NamedTaskInvoker<binder, NamedTask<S, binder, FHolder, BoundArgs...>,
                       PayloadImpl<GetCallableT<FHolder>, BoundArgs...>, S> {
   private:
    template <auto, typename, typename, typename, bool, bool, bool, bool>
    friend struct NamedTaskInvoker;

    template <typename, auto, typename, typename...>
    friend struct NamedTask;

    using CallableImpl = GetCallableT<FHolder>;
    using PayloadType = GetPayloadT<FHolder, BoundArgs...>;
    static constexpr auto kIsAutoF = kIsFunctionTag<FHolder>;
    mutable PayloadType payload_{};

   public:
    using Signature = S;
    using CallableHolder = FHolder;
    static constexpr auto kBinder = binder;

    /**
     * @brief Yields the size, in bytes, of the NamedTask
     */
    [[nodiscard]] static constexpr auto getSize() noexcept -> std::size_t {
        return sizeof(NamedTask);
    }

    /**
     * @brief Yields the size, in bytes, of the Payload containing the callable and bound data
     */
    [[nodiscard]] static constexpr auto getPayloadSize() noexcept -> std::size_t {
        return sizeof(PayloadType);
    }

    /*
     * @brief Checks for matching signature
     */
    template <typename Sig>
    [[nodiscard]] static constexpr auto matchesSignature() noexcept -> bool {
        return std::is_same_v<Signature, Sig>;
    }

    /*
     * @brief Yields a reference to the indexed Bound argument
     */
    template <std::size_t I>
    constexpr decltype(auto) getBoundArg(this auto&& self) noexcept {
        static_assert(I < sizeof...(BoundArgs), "Exceeds number of captured arguments");
        return PayloadTupleGetter<I, BoundArgs...>::get(self.payload_.args);
    }

    /*
     * @brief Swaps the given NamedTasks, transferring the payload between them.
     */
    void swap(NamedTask& other) noexcept {
        auto tmp = NamedTask{std::move(other)};
        other = std::move(*this);
        (*this) = std::move(tmp);
    }

    NamedTask(const NamedTask&) = default;
    NamedTask& operator=(const NamedTask&) = default;
    NamedTask(NamedTask&&) = default;
    NamedTask& operator=(NamedTask&&) = default;
    ~NamedTask() = default;

    template <typename SigOther, typename OtherF>
        requires(std::is_convertible_v<OtherF, FHolder> &&
                 IsSignatureCompatible<SigOther, Signature>::value)
    NamedTask(const NamedTask<SigOther, binder, OtherF, BoundArgs...>& other)
        : payload_{other.payload_} {}

    template <typename SigOther, auto OtherF>
        requires(std::is_convertible_v<decltype(OtherF), FHolder> &&
                 IsSignatureCompatible<SigOther, Signature>::value)
    NamedTask(const NamedTask<SigOther, binder, FunctionTag<OtherF>, BoundArgs...>& other)
        : payload_{.f = static_cast<FunctionTraits<decltype(OtherF)>::func_ptr>(OtherF),
                   .args = other.payload_.args} {}

    template <typename SigOther, typename OtherF>
        requires(std::is_convertible_v<OtherF, FHolder> &&
                 IsSignatureCompatible<SigOther, Signature>::value)
    NamedTask& operator=(const NamedTask<SigOther, binder, OtherF, BoundArgs...>& other) {
        this->payload_ = other.payload_;
        return *this;
    }

    template <typename SigOther, auto OtherF>
        requires(std::is_convertible_v<decltype(OtherF), FHolder> &&
                 IsSignatureCompatible<SigOther, Signature>::value)
    NamedTask& operator=(
        const NamedTask<SigOther, binder, FunctionTag<OtherF>, BoundArgs...>& other) {
        this->payload_ = {.f = static_cast<FunctionTraits<decltype(OtherF)>::func_ptr>(OtherF),
                          .args = other.payload_.args};
        return *this;
    }
    template <typename SigOther, typename OtherF>
        requires(std::is_convertible_v<OtherF, FHolder> &&
                 IsSignatureCompatible<SigOther, Signature>::value)
    NamedTask(NamedTask<SigOther, binder, OtherF, BoundArgs...>&& other)
        : payload_{std::move(other).payload_} {}

    template <typename SigOther, auto OtherF>
        requires(std::is_convertible_v<decltype(OtherF), FHolder> &&
                 IsSignatureCompatible<SigOther, Signature>::value)
    NamedTask(NamedTask<SigOther, binder, FunctionTag<OtherF>, BoundArgs...>&& other)
        : payload_{.f = static_cast<decltype(OtherF)*>(OtherF),
                   .args = std::move(other).payload_.args} {}

    template <typename SigOther, typename OtherF>
        requires(std::is_convertible_v<OtherF, FHolder> &&
                 IsSignatureCompatible<SigOther, Signature>::value)
    NamedTask& operator=(NamedTask<SigOther, binder, OtherF, BoundArgs...>&& other) {
        this->payload_ = std::move(other).payload_;
        return *this;
    }

    template <typename SigOther, auto OtherF>
        requires(std::is_convertible_v<decltype(OtherF), FHolder> &&
                 IsSignatureCompatible<SigOther, Signature>::value)
    NamedTask& operator=(NamedTask<SigOther, binder, FunctionTag<OtherF>, BoundArgs...>&& other) {
        this->payload_ = {.f = static_cast<decltype(OtherF)*>(OtherF),
                          .args = std::move(other).payload_.args};
        return *this;
    }

    NamedTask(auto&&... args)
        requires kIsAutoF
        : payload_{.args = {std::forward<decltype(args)>(args)...}} {}

    NamedTask(auto&& f, auto&&... args)  // NOLINT
        requires(!kIsAutoF &&
                 (sizeof...(args) > 0 || !IsNamedTask<std::decay_t<decltype(f)>>::value ||
                  (IsSignatureCompatible<typename std::decay_t<decltype(f)>::Signature,
                                         Signature>::value &&
                   !std::is_convertible_v<typename std::decay_t<decltype(f)>::CallableImpl,
                                          CallableImpl>)))
        : payload_{.f = std::forward<decltype(f)>(f),
                   .args = {std::forward<decltype(args)>(args)...}} {}
};

template <typename F, typename... BoundArgs>
    requires(sizeof...(BoundArgs) > 0 || !IsNamedTask<std::decay_t<F>>::value)
NamedTask(F&&, BoundArgs&&...)
    -> NamedTask<typename TaskTypeDeductor<DeductorSettings<void>{}, std::decay_t<F>,
                                           std::decay_t<BoundArgs>...>::Signature,
                 Binder<>{}, std::decay_t<F>, std::decay_t<BoundArgs>...>;

/**
 * @brief Converts a given callable into a raw function pointer
 *
 * @return Function pointer
 */
template <typename F>
    requires(
        requires {
            typename FunctionTraits<
                std::remove_reference_t<std::unwrap_reference_t<UnwrapBoundRefWrapT<F>>>>::func_ptr;
        } &&
        std::is_convertible_v<F, typename FunctionTraits<std::remove_reference_t<
                                     std::unwrap_reference_t<UnwrapBoundRefWrapT<F>>>>::func_ptr>)
FORCE_INLINE auto toFuncPtr(F&& f) {
    return typename FunctionTraits<
        std::remove_reference_t<std::unwrap_reference_t<UnwrapBoundRefWrapT<F>>>>::func_ptr{
        std::forward<F>(f)};
}

/**
 * @brief Converts a given constant callable into a raw function pointer
 *
 * @return Function pointer
 */
template <auto F>
    requires(
        requires {
            typename FunctionTraits<std::decay_t<std::unwrap_reference_t<decltype(F)>>>::func_ptr;
        } &&
        std::is_convertible_v<
            decltype(F),
            typename FunctionTraits<std::decay_t<std::unwrap_reference_t<decltype(F)>>>::func_ptr>)
FORCE_INLINE auto toFuncPtr() {
    return static_cast<
        typename FunctionTraits<std::decay_t<std::unwrap_reference_t<decltype(F)>>>::func_ptr>(F);
}

/**
 * @brief Creates a blueprint for a fn::NamedTask, storing a callable and possible Bound arguments
 * in-transit (as references), and deducting the type of fn::Task.
 *
 * @warning This function must always be used in a single chain expression that ends with build()
 * method, which creates the fn::NamedTask. Without it, returning into a named variable will render
 * it invalid for post calls.
 *
 * @return NamedTask Builder
 */
template <auto settings = NamedDeductorSettings<void>{}, typename F, typename... BoundArgs>
    requires(IsNamedDeductorSettings<settings>::value)
FORCE_INLINE constexpr auto buildNamedTask(F&& f, BoundArgs&&... args) {
    return TaskBuilder<settings, F, BoundArgs...>{std::forward<F>(f),
                                                  std::forward<BoundArgs>(args)...};
}

/**
 * @brief Creates a blueprint for a fn::NamedTask, storing a constant callable and possible Bound
 * arguments in-transit (as references), and deducting the type of fn::Task.
 *
 * @warning This function must always be used in a single chain expression that ends with build()
 * method, which creates the fn::NamedTask. Without it, returning into a named variable will render
 * it invalid for post calls.
 *
 * @return NamedTask Builder
 */
template <auto F, auto settings = NamedDeductorSettings<void>{}, typename... BoundArgs>
FORCE_INLINE constexpr auto buildNamedTask(BoundArgs&&... args) {
    return TaskBuilder<settings, FunctionTag<F>, BoundArgs...>{std::forward<BoundArgs>(args)...};
}

/**
 * @brief Creates a fn::NamedTask, taking a callable and optional bound arguments. The type and
 * binding can be deduced automatically (bind back is attempted before bind front), as well as
 * overriding by the template settings
 *
 * @note While settings can be given here, consider buildNamedTask() for better and smooth control
 * over all options.
 *
 * @return fn::NamedTask
 */
template <auto settings = NamedDeductorSettings<void>{}, typename F, typename... BoundArgs>
    requires(IsNamedDeductorSettings<settings>::value)
FORCE_INLINE auto makeNamedTask(F&& f, BoundArgs&&... args) {
    return buildNamedTask(std::forward<F>(f), std::forward<BoundArgs>(args)...).build();
}

/**
 * @brief Creates a fn::NamedTask, taking a constant callable and optional bound arguments. The type
 * and binding can be deduced automatically (bind back is attempted before bind front), as well as
 * overriding by the template settings
 *
 * @note While settings can be given here, consider buildNamedTask() for better and smooth control
 * over all options.
 *
 * @return fn::NamedTask
 */
template <auto F, auto settings = NamedDeductorSettings<void>{}, typename... BoundArgs>
FORCE_INLINE constexpr auto makeNamedTask(BoundArgs&&... args) {
    return buildNamedTask<F, settings>(std::forward<BoundArgs>(args)...).build();
}

template <typename T>
concept ErasableToPointer = requires(T t) { static_cast<void*>(t); };

/**
 * @brief Given a callable and an argument, creates a fn::NamedTask of a function pointer and a
 * void* argument, mimicking a lambda that would take a 'this' pointer, while providing a stable
 * type across Tasks. The type and binding can be deduced automatically (bind back is attempted
 * before bind front), as well as overriding by the template settings
 *
 * @note While settings can be given here, consider buildNamedTask() for better and smooth control
 * over all options.
 *
 * @return fn::NamedTask
 */
template <auto settings = NamedDeductorSettings<>{}, typename F, typename BoundArg>
    requires(
        requires {
            typename FunctionTraits<
                std::remove_reference_t<std::unwrap_reference_t<UnwrapBoundRefWrapT<F>>>>::func_ptr;
        } &&
        std::is_convertible_v<F, typename FunctionTraits<std::remove_reference_t<
                                     std::unwrap_reference_t<UnwrapBoundRefWrapT<F>>>>::func_ptr>)
FORCE_INLINE auto makeThisTask(F&& f, BoundArg&& arg)
    requires ErasableToPointer<decltype(arg)>
{
    using ptr = typename FunctionTraits<
        std::remove_reference_t<std::unwrap_reference_t<UnwrapBoundRefWrapT<F>>>>::func_ptr;
    return buildNamedTask<settings, ptr, void*>(std::forward<F>(f), std::forward<BoundArg>(arg))
        .build();
}

/**
 * @brief Given a constant callable and an argument, creates a fn::NamedTask of a function pointer
 * and a void* argument, mimicking a lambda that would take a 'this' pointer, while providing a
 * stable type across Tasks. The type and binding can be deduced automatically (bind back is
 * attempted before bind front), as well as overriding by the template settings
 *
 * @note While settings can be given here, consider buildNamedTask() for better and smooth control
 * over all options.
 *
 * @return fn::NamedTask
 */
template <auto F, auto settings = NamedDeductorSettings<>{}, typename BoundArg>
    requires(
        requires {
            typename FunctionTraits<std::decay_t<std::unwrap_reference<decltype(F)>>>::func_ptr;
        } &&
        std::is_convertible_v<
            decltype(F),
            typename FunctionTraits<std::decay_t<std::unwrap_reference<decltype(F)>>>::func_ptr>)
FORCE_INLINE auto makeThisTask(BoundArg&& arg)
    requires ErasableToPointer<decltype(arg)>
{
    using ptr = typename FunctionTraits<std::decay_t<std::unwrap_reference<decltype(F)>>>::func_ptr;
    return buildNamedTask<settings, ptr, void*>(static_cast<ptr>(F), std::forward<BoundArg>(arg))
        .build();
}

/**
 * @brief Creates a fn::NamedTask, taking a callable and optional bound arguments which will bind to
 * its front. The type is deduced automatically but can be overriden given custom settings.
 *
 * @note If other settings are desired, consider buildNamedTask() for better and smooth control over
 * all options.
 *
 * @return fn::NamedTask
 */
template <auto settings = NamedDeductorSettings<void>{}>
    requires(IsNamedDeductorSettings<settings>::value)
FORCE_INLINE auto bindFrontNamedTask(auto&& f, auto&&... args)
    requires(sizeof...(args) > 0 || !IsNamedTask<std::decay_t<decltype(f)>>::value)
{
    return buildNamedTask<settings>(std::forward<decltype(f)>(f),
                                    std::forward<decltype(args)>(args)...)
        .bindFront()
        .build();
}

/**
 * @brief Creates a fn::NamedTask, taking a callable and optional bound arguments which will bind to
 * its back. The type is deduced automatically but can be overriden given custom settings.
 *
 * @note If other settings are desired, consider buildNamedTask() for better and smooth control over
 * all options.
 *
 * @return fn::NamedTask
 */
template <auto settings = NamedDeductorSettings<void>{}>
    requires(IsNamedDeductorSettings<settings>::value)
FORCE_INLINE auto bindBackNamedTask(auto&& f, auto&&... args) {
    return buildNamedTask<settings>(std::forward<decltype(f)>(f),
                                    std::forward<decltype(args)>(args)...)
        .bindBack()
        .build();
}

/**
 * @brief Creates a fn::NamedTask, taking a constant callable and optional bound arguments which
 * will bind to its front. The type is deduced automatically but can be overriden given custom
 * settings.
 *
 * @note If other settings are desired, consider buildNamedTask() for better and smooth control over
 * all options.
 *
 * @return fn::NamedTask
 */
template <auto F, auto settings = NamedDeductorSettings<void>{}>
FORCE_INLINE auto bindFrontNamedTask(auto&&... args) {
    return buildNamedTask<F, settings>(std::forward<decltype(args)>(args)...).bindFront().build();
}

/**
 * @brief Creates a fn::NamedTask, taking a constant callable and optional bound arguments which
 * will bind to its back. The type is deduced automatically but can be overriden given custom
 * settings.
 *
 * @note If other settings are desired, consider buildNamedTask() for better and smooth control over
 * all options.
 *
 * @return fn::NamedTask
 */
template <auto F, auto settings = NamedDeductorSettings<void>{}>
FORCE_INLINE auto bindBackNamedTask(auto&&... args) {
    return buildNamedTask<F, settings>(std::forward<decltype(args)>(args)...).bindBack().build();
}

/**
 * @brief Creates a fn::NamedTask, taking a callable and optional bound arguments. The resulting
 * task will store by reference any provided lvalue-referencing argument (otherwise, it is still
 * stored by value). The type and binding can be deduced automatically (bind back is attempted
 * before bind front), as well as overriding by the template settings
 *
 * @note While settings can be given here, consider buildNamedTask() for better and smooth control
 * over all options.
 *
 * @return fn::NamedTask
 */
template <auto settings = NamedDeductorSettings<void>{}, typename F, typename... BoundArgs>
    requires(IsNamedDeductorSettings<settings>::value)
FORCE_INLINE auto makeRefNamedTask(F&& f, BoundArgs&&... args) {
    return buildNamedTask<settings>(std::forward<F>(f), std::forward<BoundArgs>(args)...)
        .byRef()
        .build();
}

/**
 * @brief Creates a fn::NamedTask, taking a callable and optional bound arguments. The resulting
 * task will store by constant reference any provided lvalue-referencing argument (otherwise, it is
 * still stored by value). The type and binding can be deduced automatically (bind back is attempted
 * before bind front), as well as overriding by the template settings
 *
 * @note While settings can be given here, consider buildNamedTask() for better and smooth control
 * over all options.
 *
 * @return fn::NamedTask
 */
template <auto settings = NamedDeductorSettings<void>{}, typename F, typename... BoundArgs>
    requires(IsNamedDeductorSettings<settings>::value)
FORCE_INLINE auto makeCRefNamedTask(F&& f, BoundArgs&&... args) {
    return buildNamedTask<settings>(std::forward<F>(f), std::forward<BoundArgs>(args)...)
        .byCRef()
        .build();
}

/**
 * @brief Creates a fn::NamedTask, taking a constant callable and optional bound arguments. The
 * resulting task will store by reference any provided lvalue-referencing argument (otherwise, it is
 * still stored by value). The type and binding can be deduced automatically (bind back is attempted
 * before bind front), as well as overriding by the template settings
 *
 * @note While settings can be given here, consider buildNamedTask() for better and smooth control
 * over all options.
 *
 * @return fn::NamedTask
 */
template <auto F, auto settings = NamedDeductorSettings<void>{}, typename... BoundArgs>
    requires HasFunctionTraits<std::decay_t<std::unwrap_reference<decltype(F)>>>
FORCE_INLINE auto makeRefNamedTask(BoundArgs&&... args) {
    return buildNamedTask<F, settings>(std::forward<decltype(args)>(args)...).byRef().build();
}

/**
 * @brief Creates a fn::NamedTask, taking a constant callable and optional bound arguments. The
 * resulting task will store by constant reference any provided lvalue-referencing argument
 * (otherwise, it is still stored by value). The type and binding can be deduced automatically (bind
 * back is preferred before bind front), as well as overriding by the template settings
 *
 * @note While settings can be given here, consider buildNamedTask() for better and smooth control
 * over all options.
 *
 * @return fn::NamedTask
 */
template <auto F, auto settings = NamedDeductorSettings<void>{}, typename... BoundArgs>
    requires HasFunctionTraits<std::decay_t<std::unwrap_reference<decltype(F)>>>
FORCE_INLINE auto makeCRefNamedTask(BoundArgs&&... args) {
    return buildNamedTask<F, settings>(std::forward<decltype(args)>(args)...).byCRef().build();
}

}  // namespace fn

#endif  // TASK_NAMED_TASK_HPP