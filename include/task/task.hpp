#ifndef FN_TASK_HPP
#define FN_TASK_HPP

#include <algorithm>
#include <array>
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstring>
#include <functional>
#include <new>
#include <span>
#include <tuple>
#include <type_traits>
#include <utility>

#include <task/deductors.hpp>
#include <task/function_traits.hpp>
#include <task/payload.hpp>

namespace fn {

enum class Op : std::uint8_t { kDestroy, kClone, kMove, kAssign, kMoveAssign };

template <Alignment alignment, InlineSize size, Triviality t, bool Extended = false,
          typename Signature = void(), ExtStorage ext = ExtStorage{false}>
struct Storage;

template <typename Signature, typename Task = int, InlineSize size = 0U, bool IsConst = false,
          bool LVRef = false, bool RVRef = false, bool IsNoExcept = false>
struct InvokerBuilder;

template <typename Task, InlineSize size, typename Ret, typename... Args, bool IsConst, bool LVRef,
          bool RVRef, bool IsNoExcept>
struct InvokerBuilder<Ret(Args...), Task, size, IsConst, LVRef, RVRef, IsNoExcept> {
    using Type =
        std::conditional_t<IsNoExcept, Ret (*)(void*, Args...) noexcept, Ret (*)(void*, Args...)>;
    using TypeNoBuffer =
        std::conditional_t<IsNoExcept, Ret (*)(Args...) noexcept, Ret (*)(Args...)>;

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

    template <typename F, typename... TestArgs>
    struct UnwrapTester<F, std::tuple<TestArgs...>> {
        static constexpr auto kValid = kInvocableVerifierV<F, TestArgs...>;
    };

    template <typename PayloadType, auto binder, bool Compatible, bool Indirection = false>
    struct InvokeBinder;

    template <typename PayloadType, std::size_t... Is, Binder<Is...> binder, bool Compatible,
              bool Indirection>
    struct InvokeBinder<PayloadType, binder, Compatible, Indirection> {
        static constexpr Ret call(void* s, auto&&... args) noexcept(IsNoExcept) {
            if constexpr (Indirection) {
                if constexpr (Compatible) {
                    return std::forward_like<ApplyQualifiers<PayloadType>>(
                               **std::launder(static_cast<PayloadType**>(s)))
                        .template invokeCompatible<IsCallArg, Is...>(std::forward<Args>(args)...);
                } else {
                    return std::forward_like<ApplyQualifiers<PayloadType>>(
                               **std::launder(static_cast<PayloadType**>(s)))
                        .template invokeCompatible<IgnoreExpansionPolicyOnRefInvocation, Is...>(
                            std::forward<Args>(args)...);
                }
            } else {
                if constexpr (Compatible) {
                    return std::forward_like<ApplyQualifiers<PayloadType>>(
                               *std::launder(static_cast<PayloadType*>(s)))
                        .template invokeCompatible<IsCallArg, Is...>(std::forward<Args>(args)...);
                } else {
                    return std::forward_like<ApplyQualifiers<PayloadType>>(
                               *std::launder(static_cast<PayloadType*>(s)))
                        .template invokeCompatible<IgnoreExpansionPolicyOnRefInvocation, Is...>(
                            std::forward<Args>(args)...);
                }
            }
        }
    };

    template <auto /*binding*/, typename PayloadType, auto F, typename... BoundArgs>
        requires(size == 0)
    FORCE_INLINE static constexpr TypeNoBuffer getInvoker() noexcept {
        static_assert(sizeof...(BoundArgs) == 0);
        if constexpr (std::is_void_v<Ret>) {
            return [](Args... args) noexcept(IsNoExcept) {
                std::invoke(F, std::forward<Args>(args)...);
            };
        } else {
            return [](Args... args) noexcept(IsNoExcept) -> Ret {
                return std::invoke(F, std::forward<Args>(args)...);
            };
        }
    }

    template <auto binder, typename PayloadType, typename F, typename... BoundArgs>
        requires(size > 0 && kIsBinder<binder>)
    FORCE_INLINE static constexpr Type
    getInvoker() noexcept {  // NOLINT(readability-function-cognitive-complexity)
        return [](void* s,   // NOLINT(readability-function-cognitive-complexity)
                  Args... args) noexcept(IsNoExcept) -> Ret {
            if constexpr (sizeof...(BoundArgs) == 0) {
                static_assert(
                    kInvocableVerifierV<Convert<F>,
                                        CallArgTag<decltype(std::forward<Args>(args))>...>,
                    "F is not callable with the provided arguments!");
                return (*std::launder(static_cast<PayloadType*>(s)))
                    .invoke(std::forward<Args>(args)...);
            } else if constexpr (!kIsIndicelessBinder<binder>) {
                using ArgsOrderTuple =
                    rebind_call_and_bound<std::tuple<CallArgTag<Args&&>...>,
                                          std::tuple<Convert<BoundArgs>...>, binder>::type;
                static_assert(UnwrapTester<Convert<F>, ArgsOrderTuple>::kValid,
                              "F is not callable with the provided arguments.");
                static constexpr auto kIndirection = sizeof(PayloadType) > size;
                static constexpr auto kInvokeCompatible = kRefLess;
                return InvokeBinder<PayloadType, binder, kInvokeCompatible, kIndirection>::call(
                    s, std::forward<Args>(args)...);
            } else if constexpr (binder != Binding::kFront &&
                                 kInvocableVerifierV<
                                     Convert<F>, CallArgTag<decltype(std::forward<Args>(args))>...,
                                     Convert<BoundArgs>...>) {
                if constexpr (sizeof(PayloadType) <= size) {
                    if constexpr (kRefLess) {
                        return std::move(*std::launder(static_cast<PayloadType*>(s)))
                            .invokeCompatible(std::forward<Args>(args)...);
                    } else {
                        return std::forward_like<ApplyQualifiers<PayloadType>>(
                                   *std::launder(static_cast<PayloadType*>(s)))
                            .template invokeCompatible<IgnoreExpansionPolicyOnRefInvocation>(
                                std::forward<Args>(args)...);
                    }
                } else {
                    if constexpr (kRefLess) {
                        return std::move(**std::launder(static_cast<PayloadType**>(s)))
                            .invokeCompatible(std::forward<Args>(args)...);
                    } else {
                        return std::forward_like<ApplyQualifiers<PayloadType>>(
                                   **std::launder(static_cast<PayloadType**>(s)))
                            .template invokeCompatible<IgnoreExpansionPolicyOnRefInvocation>(
                                std::forward<Args>(args)...);
                    }
                }
            } else if constexpr (binder != Binding::kBack &&
                                 kInvocableVerifierV<
                                     Convert<F>, Convert<BoundArgs>...,
                                     CallArgTag<decltype(std::forward<Args>(args))>...>) {
                if constexpr (sizeof(PayloadType) <= size) {
                    if constexpr (kRefLess) {
                        return std::move(*std::launder(static_cast<PayloadType*>(s)))
                            .invokeFrontCompatible(std::forward<Args>(args)...);
                    } else {
                        return std::forward_like<ApplyQualifiers<PayloadType>>(
                                   *std::launder(static_cast<PayloadType*>(s)))
                            .template invokeFrontCompatible<IgnoreExpansionPolicyOnRefInvocation>(
                                std::forward<Args>(args)...);
                    }
                } else {
                    if constexpr (kRefLess) {
                        return std::move(**std::launder(static_cast<PayloadType**>(s)))
                            .invokeFrontCompatible(std::forward<Args>(args)...);
                    } else {
                        return std::forward_like<ApplyQualifiers<PayloadType>>(
                                   **std::launder(static_cast<PayloadType**>(s)))
                            .template invokeFrontCompatible<IgnoreExpansionPolicyOnRefInvocation>(
                                std::forward<Args>(args)...);
                    }
                }
            } else if constexpr (is_any_compatible_invocable_b<
                                     IsCallArg, F, BoundArgs...,
                                     CallArgTag<decltype(std::forward<Args>(args))>...> ||
                                 is_any_compatible_invocable_b<
                                     IsCallArg, F,
                                     CallArgTag<decltype(std::forward<Args>(args))>...,
                                     BoundArgs...>) {
                static_assert(AlwaysFalse<F>::value,
                              "F is not callable with the provided arguments since it wouldn't "
                              "preserve signature qualifier, noexcept, or is not rightly ordered");
            } else {
                static_assert(AlwaysFalse<F>::value,
                              "F is not callable with the provided arguments.");
            }
        };
    }

    template <auto binder, typename PayloadType, auto F, typename... BoundArgs>
        requires(size > 0 && kIsBinder<binder>)
    FORCE_INLINE static constexpr Type
    getInvoker() noexcept {  // NOLINT(readability-function-cognitive-complexity)
        return [](void* s,   // NOLINT(readability-function-cognitive-complexity)
                  Args... args) noexcept(IsNoExcept) {
            if constexpr (sizeof...(BoundArgs) == 0) {
                static_assert(std::is_invocable_v<decltype(F), Args...>,
                              "F is not callable with the provided arguments!");
                return F(std::forward<Args>(args)...);
            } else if constexpr (!kIsIndicelessBinder<binder>) {
                using ArgsOrderTuple =
                    rebind_call_and_bound<std::tuple<CallArgTag<Args&&>...>,
                                          std::tuple<Convert<BoundArgs>...>, binder>::type;
                static_assert(UnwrapTester<Convert<decltype(F)>, ArgsOrderTuple>::kValid,
                              "F is not callable with the provided arguments.");
                static constexpr auto kIndirection = sizeof(PayloadType) > size;
                static constexpr auto kInvokeCompatible = kRefLess;
                return InvokeBinder<PayloadType, binder, kInvokeCompatible, kIndirection>::call(
                    s, std::forward<Args>(args)...);
            } else if constexpr (binder != Binding::kFront &&
                                 kInvocableVerifierV<Convert<decltype(F)>, Args...,
                                                     Convert<BoundArgs>...>) {
                if constexpr (sizeof(PayloadType) <= size) {
                    if constexpr (kRefLess) {
                        return std::move(*std::launder(static_cast<PayloadType*>(s)))
                            .invokeCompatible(std::forward<Args>(args)...);
                    } else {
                        return std::forward_like<ApplyQualifiers<PayloadType>>(
                                   *std::launder(static_cast<PayloadType*>(s)))
                            .template invokeCompatible<IgnoreExpansionPolicyOnRefInvocation>(
                                std::forward<Args>(args)...);
                    }
                } else {
                    if constexpr (kRefLess) {
                        return std::move(**std::launder(static_cast<PayloadType**>(s)))
                            .invokeCompatible(std::forward<Args>(args)...);
                    } else {
                        return std::forward_like<ApplyQualifiers<PayloadType>>(
                                   **std::launder(static_cast<PayloadType**>(s)))
                            .template invokeCompatible<IgnoreExpansionPolicyOnRefInvocation>(
                                std::forward<Args>(args)...);
                    }
                }
            } else if constexpr (binder != Binding::kBack &&
                                 kInvocableVerifierV<Convert<decltype(F)>, Convert<BoundArgs>...,
                                                     Args...>) {
                if constexpr (sizeof(PayloadType) <= size) {
                    if constexpr (kRefLess) {
                        return std::move(*std::launder(static_cast<PayloadType*>(s)))
                            .invokeFrontCompatible(std::forward<Args>(args)...);
                    } else {
                        return std::forward_like<ApplyQualifiers<PayloadType>>(
                                   *std::launder(static_cast<PayloadType*>(s)))
                            .template invokeFrontCompatible<IgnoreExpansionPolicyOnRefInvocation>(
                                std::forward<Args>(args)...);
                    }
                } else {
                    if constexpr (kRefLess) {
                        return std::move(**std::launder(static_cast<PayloadType**>(s)))
                            .invokeFrontCompatible(std::forward<Args>(args)...);
                    } else {
                        return std::forward_like<ApplyQualifiers<PayloadType>>(
                                   **std::launder(static_cast<PayloadType**>(s)))
                            .template invokeFrontCompatible<IgnoreExpansionPolicyOnRefInvocation>(
                                std::forward<Args>(args)...);
                    }
                }
            } else if constexpr (is_any_compatible_invocable_b<
                                     IsCallArg, std::unwrap_reference_t<decltype(F)>,
                                     std::unwrap_reference_t<BoundArgs>..., Args...> ||
                                 is_any_compatible_invocable_b<
                                     IsCallArg, std::unwrap_reference_t<decltype(F)>, Args...,
                                     std::unwrap_reference_t<BoundArgs>...>) {
                static_assert(AlwaysFalse<decltype(F)>::value,
                              "F is not callable with the provided arguments since it wouldn't "
                              "preserve signature qualifier or noexcept");
            } else {
                static_assert(AlwaysFalse<decltype(F)>::value,
                              "F is not callable with the provided arguments.");
            }
        };
    }

    /*
     * fn::Task invoker. Behaviour is undefined if no data has been constructed
     */
    FORCE_INLINE Ret operator()(Args... args) const noexcept(IsNoExcept) {
        if constexpr (size == 0) {
            return static_cast<const Task&>(*this).storage_.invoker(std::forward<Args>(args)...);
        } else {
            return static_cast<const Task&>(*this).storage_.invoker(
                static_cast<void*>(static_cast<const Task&>(*this).storage_.getData()),
                std::forward<Args>(args)...);
        }
    }

    /*
     * fn::Task invoker with validity check. Throws if no data has been constructed.
     */
    FORCE_INLINE Ret invoke(Args... args) const {
        if ((static_cast<const Task&>(*this)).storage_.invoker == nullptr) {
            throw std::bad_function_call();
        }
        if constexpr (size == 0) {
            return static_cast<const Task&>(*this).storage_.invoker(std::forward<Args>(args)...);
        } else {
            return static_cast<const Task&>(*this).storage_.invoker(
                static_cast<void*>(static_cast<const Task&>(*this).storage_.getData()),
                std::forward<Args>(args)...);
        }
    }
};

template <typename Task, InlineSize size, typename Signature>
    requires(!IsBaseSignature<Signature>)
struct InvokerBuilder<Signature, Task, size>
    : InvokerBuilder<typename FunctionTraits<Signature>::base_signature, Task, size,
                     FunctionTraits<Signature>::kIsConst, FunctionTraits<Signature>::kIsLValueRef,
                     FunctionTraits<Signature>::kIsRValueRef,
                     FunctionTraits<Signature>::kIsNoExcept> {};

template <InlineSize size, Alignment alignment, ExtStorage ext>
struct DataHolder {
    using type = std::array<std::byte, size>;
};

template <InlineSize size, Alignment alignment>
struct DataHolder<size, alignment, ExtStorage{true}> {
    using type = void*;
};

template <Alignment alignment, InlineSize size, bool Extended, typename Signature, ExtStorage ext>
    requires(size > 0)
struct Storage<alignment, size, Triviality::kTrivial, Extended, Signature, ext> {
    static constexpr std::size_t kAlignment =
        ext == ExtStorage{true} ? alignof(void*) : alignment.bytes;
    alignas(kAlignment) mutable DataHolder<size, alignment, ext>::type data;
    static constexpr auto kIsDataExternal = ext == ExtStorage{true};
    InvokerBuilder<Signature>::Type invoker{nullptr};

    [[nodiscard]] constexpr void* getData() const noexcept {
        if constexpr (kIsDataExternal) {
            return data;
        } else {
            return static_cast<void*>(data.data());
        }
    }

    template <typename Payload, HeapPolicy /*hp*/ = HeapPolicy::kDisallow,
              Copyability /*cp*/ = Copyability::kCopyable>
    constexpr void doConstruct() noexcept {}

    [[nodiscard]] constexpr bool operator==(std::nullptr_t) const noexcept {
        return std::all_of(data.begin(), data.end(), [](auto v) { return v == std::byte{0}; });
    }
};

template <Alignment alignment, Triviality t, typename Signature, bool Extended, ExtStorage ext>
struct Storage<alignment, 0U, t, Extended, Signature, ext> {
    InvokerBuilder<Signature>::TypeNoBuffer invoker{nullptr};

    [[nodiscard]] constexpr void* getData() const noexcept {
        return nullptr;
    }

    template <Op op, InlineSize sizeSrc, typename SigOther, bool ExtendedOther, ExtStorage extOther,
              bool moveExtSt = false>
        requires(t == Triviality::kNonTrivial)
    constexpr void doConstructFromNonTrivial(
        Storage<alignment, sizeSrc, Triviality::kNonTrivial, ExtendedOther, SigOther, extOther>&&
        /*other*/) noexcept {  // NOLINT
        static_assert(op == Op::kMove || op == Op::kMoveAssign);
        static_assert(sizeSrc == 0);
    }

    template <Op op, InlineSize sizeSrc, typename SigOther, bool ExtendedOther, ExtStorage extOther,
              bool moveExtSt = false>
        requires(t == Triviality::kNonTrivial)
    constexpr void doConstructFromNonTrivial(
        const Storage<alignment, 0U, Triviality::kNonTrivial, ExtendedOther, SigOther,
                      extOther>& /*other*/) {
        static_assert(op == Op::kClone || op == Op::kAssign);
    }

    template <std::size_t U, Op op, HeapPolicy hp = HeapPolicy::kDisallow,
              Copyability cp = Copyability::kCopyable, ExtStorage extSrc, bool moveExtSt = false>
        requires(t == Triviality::kNonTrivial)
    constexpr void doConstructFromTrivial(const auto& /*unused*/) noexcept {}

    template <typename Payload, HeapPolicy /*hp*/ = HeapPolicy::kDisallow,
              Copyability /*cp*/ = Copyability::kCopyable>
    constexpr void doConstruct() noexcept {}

    [[nodiscard]] constexpr bool operator==(std::nullptr_t) const noexcept {
        return true;
    }
};

template <Alignment alignment, InlineSize size, typename Signature, ExtStorage ext>
    requires(size > 0)
struct Storage<alignment, size, Triviality::kNonTrivial, false, Signature, ext> {
    static constexpr std::size_t kAlignment =
        ext == ExtStorage{true} ? alignof(void*) : alignment.bytes;
    alignas(kAlignment) mutable DataHolder<size, alignment, ext>::type data;
    static constexpr auto kIsDataExternal = ext == ExtStorage{true};
    InvokerBuilder<Signature>::Type invoker{nullptr};
    void (*manager)(Op op, void* src, void* dst){nullptr};

    [[nodiscard]] constexpr void* getData() const noexcept {
        if constexpr (kIsDataExternal) {
            return data;
        } else {
            return static_cast<void*>(data.data());
        }
    }

    constexpr void doDelete() noexcept {
        if (manager != nullptr) {
            manager(Op::kDestroy, nullptr, getData());
            manager = nullptr;
        }
    }

    template <Op op, InlineSize sizeSrc, typename SigOther, ExtStorage extOther,
              bool moveExtSt = false>
    constexpr void doConstructFromNonTrivial(
        Storage<alignment, sizeSrc, Triviality::kNonTrivial, false, SigOther, extOther>&&
            other) noexcept {  // NOLINT
        static_assert(op == Op::kMove || op == Op::kMoveAssign);
        static_assert(op == Op::kMoveAssign || ext == ExtStorage{false} ||
                      extOther == ExtStorage{true});
        static_assert(size >= sizeSrc);
        static_assert(!moveExtSt || (ext == ExtStorage{true} && extOther == ExtStorage{true}));
        if constexpr (op == Op::kMoveAssign) {
            doDelete();
        }
        manager = other.manager;
        if constexpr (moveExtSt) {
            data = other.getData();
            other.data = nullptr;
        } else {
            if (manager != nullptr) {
                assert(getData() != nullptr && "fn::Task: illegal nullptr copy attempt");
                manager(op, other.getData(), getData());
            }
        }
        other.manager = nullptr;
    }

    template <Op op, InlineSize sizeSrc, typename SigOther, ExtStorage extOther,
              bool moveExtSt = false>
    constexpr void doConstructFromNonTrivial(
        const Storage<alignment, sizeSrc, Triviality::kNonTrivial, false, SigOther, extOther>&
            other) {
        static_assert(op == Op::kClone || op == Op::kAssign);
        static_assert(op == Op::kAssign || ext == ExtStorage{false});
        static_assert(size >= sizeSrc);
        static_assert(!moveExtSt);
        if constexpr (op == Op::kAssign) {
            doDelete();
        }
        manager = other.manager;
        if (manager != nullptr) {
            assert(getData() != nullptr && "fn::Task: illegal nullptr copy attempt");
            manager(op, other.getData(), getData());
        }
    }

    template <std::size_t U, Op op, HeapPolicy hp = HeapPolicy::kDisallow,
              Copyability cp = Copyability::kCopyable, ExtStorage extSrc, bool moveExtSt = false>
    constexpr void doConstructFromTrivial(auto& storageSrc) noexcept(U <= size) {  // NOLINT
        static_assert(U <= size || hp == HeapPolicy::kAllow);
        static constexpr auto kIsAssign = op == Op::kAssign || op == Op::kMoveAssign;
        if constexpr (kIsAssign) {
            doDelete();
        }
        manager = [](Op o, void* src, void* dest) {
            if constexpr (U <= size) {
                if (o == Op::kDestroy) {
                    return;
                }
                std::memcpy(dest, src, U);
            } else {
                static_assert(hp == HeapPolicy::kAllow);
                switch (o) {
                    case Op::kDestroy: {
                        auto* srcPtr = *static_cast<void**>(dest);
                        if constexpr (alignment <= alignof(std::max_align_t)) {
                            ::operator delete(srcPtr);
                        } else {
                            ::operator delete(srcPtr, std::align_val_t{std::size_t{alignment}});
                        }
                        return;
                    }
                    case Op::kAssign:
                    case Op::kClone: {
                        if constexpr (cp == Copyability::kCopyable) {
                            if constexpr (alignment <= alignof(std::max_align_t)) {
                                auto* heapPtr = ::operator new(U);
                                void* oldData = *static_cast<void**>(src);
                                std::memcpy(heapPtr, oldData, U);
                                new (dest) void*(heapPtr);
                            } else {
                                auto* heapPtr =
                                    ::operator new(U, std::align_val_t{std::size_t{alignment}});
                                void* oldData = *static_cast<void**>(src);
                                std::memcpy(heapPtr, oldData, U);
                                new (dest) void*(heapPtr);
                            }
                        }
                        return;
                    }
                    case Op::kMoveAssign:
                    case Op::kMove: {
                        void* heapPtr = *static_cast<void**>(src);
                        new (dest) void*(heapPtr);
                        *static_cast<void**>(src) = nullptr;
                        return;
                    }
                }
                std::unreachable();
            }
        };
        static_assert(!moveExtSt || (ext == ExtStorage{true} && extSrc == ExtStorage{true} &&
                                     (op == Op::kMove || op == Op::kMoveAssign)));
        if constexpr (moveExtSt) {
            data = storageSrc.getData();
            storageSrc.data = nullptr;
        } else {
            assert(getData() != nullptr && "fn::Task: illegal nullptr copy attempt");
            if constexpr (U <= size) {
                std::memcpy(getData(), storageSrc.getData(), U);
            } else {
                static_assert(hp == HeapPolicy::kAllow);
                if constexpr (alignment <= alignof(std::max_align_t)) {
                    auto* heapPtr = ::operator new(U);
                    std::memcpy(heapPtr, storageSrc.getData(), U);
                    new (getData()) void*(heapPtr);
                } else {
                    auto* heapPtr = ::operator new(U, std::align_val_t{std::size_t{alignment}});
                    std::memcpy(heapPtr, storageSrc.getData(), U);
                    new (getData()) void*(heapPtr);
                }
            }
        }
    }

    template <typename Payload, HeapPolicy hp = HeapPolicy::kDisallow,
              Copyability cp = Copyability::kCopyable>
    constexpr void doConstruct() noexcept {  // NOLINT
        if constexpr (sizeof(Payload) <= size) {
            manager = [](Op op, void* src, void* dst) -> void {
                using T = Payload;
                switch (op) {
                    case Op::kDestroy:
                        if constexpr (!std::is_trivially_destructible_v<T>) {
                            std::launder(static_cast<T*>(dst))->~T();
                        }
                        return;
                    case Op::kAssign:
                    case Op::kClone:
                        if constexpr (cp == Copyability::kCopyable) {
                            if constexpr (std::is_trivially_copy_constructible_v<T>) {
                                std::memcpy(dst, src, sizeof(T));
                            } else {
                                new (dst) T(*std::launder(static_cast<const T*>(src)));
                            }
                        }
                        return;
                    case Op::kMoveAssign:
                    case Op::kMove:
                        if constexpr (std::is_trivially_move_constructible_v<T>) {
                            std::memcpy(dst, src, sizeof(T));
                        } else {
                            new (dst) T(std::move(*std::launder(static_cast<T*>(src))));
                        }
                        return;
                }
                std::unreachable();
            };
        } else {
            static_assert(hp == HeapPolicy::kAllow && size >= sizeof(void*));
            manager = [](Op op, void* src, void* dst) -> void {
                using T = Payload;
                switch (op) {
                    case Op::kDestroy: {
                        T* srcPtr = *std::launder(static_cast<T**>(dst));
                        if (srcPtr == nullptr) {
                            return;
                        }
                        if constexpr (!std::is_trivially_destructible_v<T>) {
                            srcPtr->~T();
                        }
                        if constexpr (alignment <= alignof(std::max_align_t)) {
                            ::operator delete(srcPtr);
                        } else {
                            ::operator delete(srcPtr, std::align_val_t{std::size_t{alignment}});
                        }
                        return;
                    }
                    case Op::kAssign:
                    case Op::kClone: {
                        if constexpr (cp == Copyability::kCopyable) {
                            if constexpr (alignment <= alignof(std::max_align_t)) {
                                auto* heapPtr = ::operator new(sizeof(T));
                                if constexpr (std::is_trivially_copy_constructible_v<T>) {
                                    std::memcpy(heapPtr, *std::launder(static_cast<const T**>(src)),
                                                sizeof(T));
                                } else {
                                    new (heapPtr) T(**static_cast<const T**>(src));
                                }
                                new (dst) T*(std::launder(static_cast<T*>(heapPtr)));
                            } else {
                                auto* heapPtr = ::operator new(
                                    sizeof(T), std::align_val_t{std::size_t{alignment}});
                                if constexpr (std::is_trivially_copy_constructible_v<T>) {
                                    std::memcpy(heapPtr, *std::launder(static_cast<const T**>(src)),
                                                sizeof(T));
                                } else {
                                    new (heapPtr) T(**std::launder(static_cast<const T**>(src)));
                                }
                                new (dst) T*(std::launder(static_cast<T*>(heapPtr)));
                            }
                        }
                        return;
                    }
                    case Op::kMoveAssign:
                    case Op::kMove: {
                        void* heapPtr = *static_cast<void**>(src);
                        new (dst) void*(heapPtr);
                        *static_cast<void**>(src) = nullptr;
                        return;
                    }
                }
                std::unreachable();
            };
        }
    }

    [[nodiscard]] constexpr bool operator==(std::nullptr_t) const noexcept {
        return manager == nullptr;
    }
};

template <Alignment alignment, InlineSize size, typename Signature>
    requires(size > 0)
struct Storage<alignment, size, Triviality::kNonTrivial, true, Signature, ExtStorage{false}> {
    alignas(alignment.bytes) mutable std::array<std::byte, size> data;
    InvokerBuilder<Signature>::Type invoker{nullptr};
    void (*cloner)(void* dst, const void* src){nullptr};
    void (*mover)(void* dst, void* src){nullptr};
    void (*deleter)(void* data){nullptr};

    [[nodiscard]] void* getData() const noexcept {
        return static_cast<void*>(data.data());
    }

    constexpr void doDelete() noexcept {
        if (deleter != nullptr) {
            deleter(getData());
            deleter = nullptr;
        }
    }

    template <Op op, InlineSize sizeSrc, typename SigOther, ExtStorage extOther,
              bool moveExtSt = false>
    constexpr void doConstructFromNonTrivial(
        Storage<alignment, sizeSrc, Triviality::kNonTrivial, true, SigOther, ExtStorage{false}>&&
            other) noexcept {  // NOLINT
        static_assert(op == Op::kMove || op == Op::kMoveAssign);
        static_assert(size >= sizeSrc);
        static_assert(!moveExtSt);
        if constexpr (op == Op::kMoveAssign) {
            doDelete();
        }
        cloner = other.cloner;
        mover = other.mover;
        deleter = other.deleter;
        if (mover != nullptr) {
            assert(getData() != nullptr && "fn::Task: illegal nullptr copy attempt");
            mover(getData(), other.getData());
        }
        other.cloner = nullptr;
        other.mover = nullptr;
        other.deleter = nullptr;
    }

    template <Op op, InlineSize sizeSrc, typename SigOther, ExtStorage extOther,
              bool moveExtSt = false>
    constexpr void doConstructFromNonTrivial(
        const Storage<alignment, sizeSrc, Triviality::kNonTrivial, true, SigOther,
                      ExtStorage{false}>& other) {
        static_assert(op == Op::kClone || op == Op::kAssign);
        static_assert(size >= sizeSrc);
        static_assert(!moveExtSt);
        if constexpr (op == Op::kAssign) {
            doDelete();
        }
        cloner = other.cloner;
        mover = other.mover;
        deleter = other.deleter;
        if (cloner != nullptr) {
            assert(getData() != nullptr && "fn::Task: illegal nullptr copy attempt");
            cloner(getData(), other.getData());
        }
    }

    template <std::size_t U, Op op, HeapPolicy hp = HeapPolicy::kDisallow,
              Copyability cp = Copyability::kCopyable, ExtStorage extSrc, bool moveExtSt = false>
    constexpr void doConstructFromTrivial(const auto& storageSrc) noexcept {
        static_assert(cp == Copyability::kCopyable);
        static_assert(!moveExtSt);
        static constexpr auto kIsAssign = op == Op::kAssign || op == Op::kMoveAssign;
        if constexpr (kIsAssign) {
            doDelete();
        }
        cloner = [](void* dst, const void* src) { std::memcpy(dst, src, U); };
        mover = [](void* dst, void* src) { std::memcpy(dst, src, U); };
        deleter = nullptr;
        assert(getData() != nullptr && "fn::Task: illegal nullptr copy attempt");
        std::memcpy(getData(), storageSrc.getData(), U);
    }

    template <typename Payload, HeapPolicy hp = HeapPolicy::kDisallow,
              Copyability cp = Copyability::kCopyable>
    constexpr void doConstruct() noexcept {
        static_assert(cp == Copyability::kCopyable);
        using T = Payload;
        cloner = [](void* dst, const void* src) {
            if constexpr (std::is_trivially_copy_constructible_v<T>) {
                std::memcpy(dst, src, sizeof(T));
            } else {
                new (dst) T(*static_cast<const T*>(src));
            };
        };
        mover = [](void* dst, void* src) {
            if constexpr (std::is_trivially_move_constructible_v<T>) {
                std::memcpy(dst, src, sizeof(T));
            } else {
                new (dst) T(std::move(*static_cast<T*>(src)));
            }
        };
        deleter = [](void* data) {
            if constexpr (!std::is_trivially_destructible_v<T>) {
                static_cast<T*>(data)->~T();
            }
        };
    }

    [[nodiscard]] constexpr bool operator==(std::nullptr_t) const noexcept {
        return cloner == nullptr && mover == nullptr && deleter == nullptr;
        std::all_of(data.begin(), data.end(), [](auto v) { return v == std::byte{0}; });
    }
};

/**
 * @brief Type-erased, Bound and deferred Callable. Supports inline-only storage, move-only data,
 * trivial type optimizations, and provides flexibility for Inline storage and Alignment. Signature
 * supports constness, reference qualifiers and noexcept specifier.
 *
 */
template <typename S, Copyability cb, InlineSize size, Triviality t, bool Extended, HeapPolicy hp,
          Alignment align, ExtStorage ext>
struct Task : public InvokerBuilder<S, Task<S, cb, size, t, Extended, hp, align, ext>, size> {
    template <typename, Copyability, InlineSize, Triviality, bool, HeapPolicy, Alignment,
              ExtStorage>
    friend struct Task;

    template <typename, typename, InlineSize, bool, bool, bool, bool>
    friend struct InvokerBuilder;

    static constexpr std::size_t kSize = size;
    static constexpr auto kTriviality = t;
    static constexpr auto kHeapPolicy = hp;
    static constexpr auto kCopyability = cb;
    static constexpr bool kIsTrivial = t == Triviality::kTrivial;
    static constexpr bool kAllowHeap = hp == HeapPolicy::kAllow;
    static constexpr bool kCopyable = cb == Copyability::kCopyable;
    static constexpr bool kIsExtended = Extended;
    static constexpr std::size_t kAlignment = align;
    static constexpr auto kExternal = ext;
    static constexpr bool kIsExternal = ext == ExtStorage{true};

    static_assert(!kIsTrivial || !kAllowHeap, "Trivial Task should not allow heap usage");
    static_assert(size > 0 || kIsTrivial, "0 buffer size is only allowed on trivial types");
    static_assert(!Extended || !kAllowHeap,
                  "Extended mode with heap under development. Switch one off");
    static_assert(align > 0 && (align & (align - 1)) == 0, "Alignment must be a power of 2");
    static_assert(kCopyable || !Extended, "Move only types under development for Extended option.");
    static_assert(ext == ExtStorage{false} || !Extended,
                  "External storage types do not work with extended pointer usage");

    using Signature = S;
    using traits = FunctionTraits<Signature>;
    static constexpr bool kMutable = !traits::kIsConst;
    using R = traits::return_type;

   private:
    Storage<align, size, t, Extended, Signature, ext> storage_;

    template <Op op, bool moveExtSt = false>
    constexpr void doConvert(auto&& other)  // NOLINT
        requires IsTask<std::remove_cvref_t<decltype(other)>>::value
    {
        using SrcType = std::remove_cvref_t<decltype(other)>;
        using SigOther = SrcType::Signature;
        static constexpr auto kSizeSrc = SrcType::kSize;
        static constexpr auto kExtendedSrc = SrcType::kIsExtended;
        static constexpr auto kExtStSrc = SrcType::kExternal;

        static_assert(std::is_const_v<std::remove_reference_t<decltype(other)>> ||
                          std::is_rvalue_reference_v<decltype(other)>,
                      "T must be const& or rvalue&&");
        constexpr bool kIsMovable = std::is_rvalue_reference_v<decltype(other)>;
        auto& dest = *this;
        static_assert(
            size >= kSizeSrc || (kAllowHeap && SrcType::kIsTrivial && !SrcType::kAllowHeap),
            "Payload too large to move into this storage");
        static_assert(
            !SrcType::kAllowHeap || kAllowHeap,
            "Cannot convert a task with heap storage option into one where it is disabled");
        static_assert(!kIsTrivial || SrcType::kIsTrivial,
                      "Cannot copy/move non-trivial task into trivial one");
        static_assert(SrcType::kCopyable || (op != Op::kClone && op != Op::kAssign));

        static_assert((Extended == kExtendedSrc) || (kIsTrivial && SrcType::kIsTrivial));
        static_assert(op != Op::kDestroy, "Called Task converter with invalid (destroy) flag");
        static_assert((kIsMovable && (op == Op::kMove || op == Op::kMoveAssign)) ||
                      (op == Op::kClone || op == Op::kAssign));
        static_assert(
            ext == ExtStorage{false} || op == Op::kAssign || op == Op::kMoveAssign ||
            (op == Op::kMove && kExtStSrc == ExtStorage{true} && !Extended && !kExtendedSrc));
        dest.storage_.invoker = other.storage_.invoker;
        static constexpr bool kExtToExtMoveStorage =
            moveExtSt ||
            (op == Op::kMove && ext == ExtStorage{true} && kExtStSrc == ExtStorage{true});

        if constexpr (SrcType::kIsTrivial) {
            if constexpr (kIsTrivial) {
                if constexpr (kExtToExtMoveStorage) {
                    dest.storage_.data = other.storage_.getData();
                    other.storage_.data = nullptr;
                } else {
                    if constexpr (kSizeSrc > 0) {
                        std::memcpy(dest.storage_.getData(), other.storage_.getData(), kSizeSrc);
                    }
                }
            } else {
                dest.storage_.template doConstructFromTrivial<kSizeSrc, op, hp, cb, kExtStSrc,
                                                              kExtToExtMoveStorage>(other.storage_);
            }
        } else {
            static_assert(!kIsTrivial);
            dest.storage_.template doConstructFromNonTrivial<op, kSizeSrc, SigOther, kExtStSrc,
                                                             kExtToExtMoveStorage>(
                std::forward_like<decltype(other)>(other.storage_));
        }

        if constexpr (kIsMovable) {
            other.storage_.invoker = nullptr;
        }
    }

    struct Internal {
        [[nodiscard]] constexpr const auto& getInvoker() const noexcept {
            return impl_.storage_.invoker;
        }

        [[nodiscard]] constexpr auto getBuffer() const noexcept {
            if constexpr (size == 0) {
                return std::span<const std::byte>{};
            } else {
                return std::span<const std::byte>{impl_.storage_.data};
            }
        }

        Internal(const Task& i) : impl_{i} {}
        Internal() = delete;
        Internal(const Internal&) = delete;
        Internal& operator=(const Internal&) = delete;
        Internal(Internal&&) = delete;
        Internal& operator=(Internal&&) = delete;
        ~Internal() = default;

       private:
        const Task& impl_;
    };

    template <typename T>
        requires(IsTask<T>::value)
    static constexpr auto kTrivialWontBindToNonTrivial = !kIsTrivial || T::kIsTrivial;

    template <typename T>
        requires(IsTask<T>::value)
    static constexpr auto kInlineOnlyWontBindToHeapAllowed = kAllowHeap || !T::kAllowHeap;

    template <typename T>
    static constexpr auto kExtendedMatching =
        kIsTrivial || T::kIsTrivial || kIsExtended == T::kIsExtended;

    template <typename T>
    static constexpr auto kSignatureMatches =
        IsSignatureCompatible<typename T::Signature, Signature>::value;

    constexpr void initStorage(auto* dataPtr, auto&& f, auto&&... args) {
        using F = decltype(f);
        using PayloadType = PayloadDecayed<F, decltype(args)...>;
        if constexpr (!std::is_empty_v<PayloadType>) {
            static_assert(PayloadNoRvalueRef<PayloadType>::value);
            static_assert(
                !kCopyable || std::is_copy_constructible_v<PayloadType>,
                "Given payload is not copy constructible. Check types or create a unique task");
            static_assert(
                std::is_move_constructible_v<PayloadType> && std::is_destructible_v<PayloadType>,
                "Given payload is not constructible, move constructible or destructible");
            static_assert(
                sizeof(PayloadType) <= size || (kAllowHeap && sizeof(PayloadType*) <= size),
                "Size exceeds buffer. Increase Stack size or activate option to allow heap "
                "storage (template option, or via FlexTask aliases)");
            static_assert(alignof(PayloadType) <= align,
                          "Alignment requirement too high for buffer. Increase template alignment");
            if constexpr (kIsTrivial) {
                static_assert(TrivialUse<PayloadType, cb>::value,
                              "Payload needs to be trivially move & copy constructible, and "
                              "trivially destructible to be allowed within a Trivial Task");
            }
            storage_.template doConstruct<PayloadType, hp, cb>();
            if constexpr (sizeof(PayloadType) <= size) {
                new (dataPtr)
                    PayloadType{std::forward<F>(f), {std::forward<decltype(args)>(args)...}};
            } else {
                static_assert(alignof(void*) <= align,
                              "Alignment requirement too high to store heap pointer. Increase "
                              "template alignment");
                static_assert(kAllowHeap);
                if constexpr (align <= alignof(std::max_align_t)) {
                    void* heapPtr = ::operator new(sizeof(PayloadType));
                    auto* payload =  // NOLINT
                        new (heapPtr) PayloadType{std::forward<F>(f),
                                                  {std::forward<decltype(args)>(args)...}};
                    new (dataPtr) PayloadType*(payload);
                } else {
                    void* heapPtr =
                        ::operator new(sizeof(PayloadType), std::align_val_t{std::size_t{align}});
                    auto* payload =  // NOLINT
                        new (heapPtr) PayloadType{std::forward<F>(f),
                                                  {std::forward<decltype(args)>(args)...}};
                    new (dataPtr) PayloadType*(payload);
                }
            }
        }
    }

    template <auto F>
    constexpr void initStorage(auto* dataPtr, auto&&... args) {
        using PayloadType = PayloadArgsDecayed<F, decltype(args)...>;
        if constexpr (!std::is_empty_v<PayloadType>) {
            static_assert(PayloadNoRvalueRef<PayloadType>::value);
            static_assert(
                !kCopyable || std::is_copy_constructible_v<PayloadType>,
                "Given payload is not copy constructible. Check types or create a unique task");
            static_assert(
                std::is_move_constructible_v<PayloadType> && std::is_destructible_v<PayloadType>,
                "Given payload is not constructible, move constructible or destructible");
            static_assert(
                sizeof(PayloadType) <= size || (kAllowHeap && sizeof(PayloadType*) <= size),
                "Size exceeds buffer. Increase Stack size or activate option to allow heap "
                "storage (template option, or via FlexTask aliases)");
            static_assert(alignof(PayloadType) <= align,
                          "Alignment requirement too high for buffer. Increase template alignment");
            if constexpr (kIsTrivial) {
                static_assert(TrivialUse<PayloadType, cb>::value,
                              "Payload needs to be trivially move & copy constructible, and "
                              "trivially destructible to be allowed within a Trivial Task");
            }
            storage_.template doConstruct<PayloadType, hp, cb>();
            if constexpr (sizeof(PayloadType) <= size) {
                new (dataPtr) PayloadType{{std::forward<decltype(args)>(args)...}};
            } else {
                static_assert(alignof(void*) <= align,
                              "Alignment requirement too high to store heap pointer. Increase "
                              "template alignment");
                static_assert(kAllowHeap);
                if constexpr (align <= alignof(std::max_align_t)) {
                    void* heapPtr = ::operator new(sizeof(PayloadType));
                    auto* payload =  // NOLINT
                        new (heapPtr) PayloadType{{std::forward<decltype(args)>(args)...}};
                    new (dataPtr) PayloadType*(payload);
                } else {
                    void* heapPtr =
                        ::operator new(sizeof(PayloadType), std::align_val_t{std::size_t{align}});
                    auto* payload =  // NOLINT
                        new (heapPtr) PayloadType{{std::forward<decltype(args)>(args)...}};
                    new (dataPtr) PayloadType*(payload);
                }
            }
        }
    }

   public:
    [[nodiscard]] static constexpr auto getBufferSize() noexcept -> std::size_t {
        return size;
    }

    [[nodiscard]] static constexpr auto getSize() noexcept -> std::size_t {
        return sizeof(Task);
    }

    template <typename Sig>
    [[nodiscard]] static constexpr auto matchesSignature() noexcept -> bool {
        return std::is_same_v<Signature, Sig>;
    }

    [[nodiscard]] static constexpr auto isCopyable() noexcept -> bool {
        return kCopyable;
    }

    [[nodiscard]] static constexpr auto isMoveOnly() noexcept -> bool {
        return !kCopyable;
    }

    [[nodiscard]] static constexpr auto isTrivial() noexcept -> bool {
        return kIsTrivial;
    }

    [[nodiscard]] static constexpr auto isMutable() noexcept -> bool {
        return kMutable;
    }

    [[nodiscard]] static constexpr auto isExtended() noexcept -> bool {
        return kIsExtended;
    }

    [[nodiscard]] static constexpr auto allowsHeap() noexcept -> bool {
        return kAllowHeap;
    }

    /*
     * @brief Returns whether the Task is invalid for invocation and no initialized payload is
     * present.
     */
    [[nodiscard]] constexpr bool operator==(std::nullptr_t) const noexcept {
        return storage_.invoker == nullptr;
    }

    /*
     * @brief Returns whether the Task has initialized payload and is valid for invocation.
     */
    constexpr explicit operator bool() const noexcept {
        return storage_.invoker != nullptr;
    }

    [[nodiscard]] constexpr bool operator==(const auto& other) const noexcept
        requires(IsTask<std::remove_cvref_t<decltype(other)>>::value)
    = delete;

    [[nodiscard]] constexpr auto internal() const noexcept {
        return Internal{*this};
    }

    Task(auto&& other)
        requires(IsTask<std::remove_cvref_t<decltype(other)>>::value &&
                 (!kTrivialWontBindToNonTrivial<std::remove_cvref_t<decltype(other)>> ||
                  !kInlineOnlyWontBindToHeapAllowed<std::remove_cvref_t<decltype(other)>> ||
                  !kExtendedMatching<std::remove_cvref_t<decltype(other)>> ||
                  !kSignatureMatches<std::remove_cvref_t<decltype(other)>> ||
                  (ext == ExtStorage{true} &&
                   (std::is_lvalue_reference_v<decltype(other)> ||
                    !std::remove_cvref_t<decltype(other)>::kIsExternal))))
    = delete;

    Task(const auto& other)
        requires(IsTask<std::remove_cvref_t<decltype(other)>>::value &&
                 (kCopyable || std::remove_cvref_t<decltype(other)>::kCopyable))
    = delete;

    Task& operator=(auto&& other)
        requires(IsTask<std::remove_cvref_t<decltype(other)>>::value &&
                 (!kTrivialWontBindToNonTrivial<std::remove_cvref_t<decltype(other)>> ||
                  !kInlineOnlyWontBindToHeapAllowed<std::remove_cvref_t<decltype(other)>> ||
                  !kExtendedMatching<std::remove_cvref_t<decltype(other)>> ||
                  !kSignatureMatches<std::remove_cvref_t<decltype(other)>>))
    = delete;

    Task& operator=(const auto& other)
        requires(IsTask<std::remove_cvref_t<decltype(other)>>::value &&
                 (kCopyable || std::remove_cvref_t<decltype(other)>::kCopyable))
    = delete;

    Task(const Task& /*other*/)
        requires(!kCopyable || ext == ExtStorage{true})
    = delete;

    Task& operator=(const Task& /*other*/)
        requires(!kCopyable)
    = delete;  // ("Move-only task cannot be copy-assigned from another")

    template <typename SigOther, InlineSize sizeSrc, Triviality tSrc, bool Ext2, HeapPolicy hpSrc,
              ExtStorage extOther>
    Task(const Task<SigOther, Copyability::kCopyable, sizeSrc, tSrc, Ext2, hpSrc, align, extOther>&
             other) {
        using TaskSrc = std::remove_cvref_t<decltype(other)>;
        static_assert(kTrivialWontBindToNonTrivial<TaskSrc> &&
                      kInlineOnlyWontBindToHeapAllowed<TaskSrc> && kExtendedMatching<TaskSrc> &&
                      kSignatureMatches<TaskSrc> && ext == ExtStorage{false});
        static_assert(kCopyable);
        doConvert<Op::kClone>(other);
    };

    template <typename SigOther, InlineSize sizeSrc, Triviality tSrc, bool Ext2, HeapPolicy hpSrc,
              ExtStorage extSrc>
    Task& operator=(const Task<SigOther, Copyability::kCopyable, sizeSrc, tSrc, Ext2, hpSrc, align,
                               extSrc>& other) {
        using TaskSrc = std::remove_cvref_t<decltype(other)>;
        static_assert(kTrivialWontBindToNonTrivial<TaskSrc> &&
                      kInlineOnlyWontBindToHeapAllowed<TaskSrc> && kExtendedMatching<TaskSrc> &&
                      kSignatureMatches<TaskSrc>);
        static_assert(kCopyable);
        doConvert<Op::kAssign>(other);
        return *this;
    };

    /**
     * @brief Returns whether the Task has valid storage. This should only return false for
     * external-storage Tasks that were moved-constructed or moved via moveWithStorage() into
     * another Task with external storage, and have not yet reclaimed new external storage by being
     * on the receiving end of such move operations, or via transferTo() method.
     *
     * If false, this means the Task is in an invalid state, i.e, not only is it not callable, but
     * also cannot be copy-assigned or move-assigned
     */
    [[nodiscard]] constexpr bool has_storage() const noexcept
        requires(ext == ExtStorage{true})
    {
        return storage_.getData() != nullptr;
    }

    /**
     * @brief Transfers reference of external storage to the new specified address, and move
     * constructs the current payload into it. It follows that after this operation, the previous
     * storage reference is no longer bound by this Task.
     * The operation has no effect if an invalid pointer or a pointer to the same stored address
     * is given.
     * @note The caller is responsible to ensure that the provided pointer points to valid storage
     * with at least the inline size of the current Task.
     */
    Task& transferTo(auto* ptr)
        requires(ext == ExtStorage{true} && StoragePointer<decltype(ptr)> && !Extended)
    {
        if (ptr == nullptr || storage_.getData() == ptr) {
            return *this;
        }
        if (storage_.data != nullptr) {
            if constexpr (kIsTrivial) {
                std::memcpy(ptr, storage_.getData(), size);
            } else {
                if (storage_.manager != nullptr) {
                    storage_.manager(Op::kMove, storage_.getData(), ptr);
                }
            }
        }
        storage_.data = ptr;
        return *this;
    }

    Task(const Task& /*other*/)
        requires(kIsTrivial && kCopyable && ext == ExtStorage{false})
    = default;

    Task(const Task& other)
        requires(!kIsTrivial && kCopyable && ext == ExtStorage{false})
    {
        doConvert<Op::kClone>(other);
    }

    Task& operator=(const Task& /*other*/)
        requires(kIsTrivial && kCopyable && ext == ExtStorage{false})
    = default;

    Task& operator=(const Task& other)
        requires((!kIsTrivial || ext == ExtStorage{true}) && kCopyable)
    {
        if (this == &other) {
            return *this;
        }
        doConvert<Op::kAssign>(other);
        return *this;
    }

    template <typename SigOther, Copyability cbSrc, InlineSize sizeSrc, Triviality tSrc, bool Ext2,
              HeapPolicy hpSrc, ExtStorage extSrc>
    Task(Task<SigOther, cbSrc, sizeSrc, tSrc, Ext2, hpSrc, align, extSrc>&& other) noexcept(
        tSrc == Triviality::kNonTrivial || kIsTrivial || !kAllowHeap || sizeSrc <= size) {
        using TaskSrc = std::remove_cvref_t<decltype(other)>;
        static_assert(kTrivialWontBindToNonTrivial<TaskSrc> &&
                      kInlineOnlyWontBindToHeapAllowed<TaskSrc> && kExtendedMatching<TaskSrc> &&
                      kSignatureMatches<TaskSrc> &&
                      (ext == ExtStorage{false} || extSrc == ExtStorage{true}));
        doConvert<Op::kMove>(std::move(other));
    }

    template <typename SigOther, Copyability cbSrc, InlineSize sizeSrc, Triviality tSrc, bool Ext2,
              HeapPolicy hpSrc, ExtStorage extSrc>
    Task& operator=(Task<SigOther, cbSrc, sizeSrc, tSrc, Ext2, hpSrc, align, extSrc>&&
                        other) noexcept(tSrc == Triviality::kNonTrivial || kIsTrivial ||
                                        !kAllowHeap || sizeSrc <= size) {
        using TaskSrc = std::remove_cvref_t<decltype(other)>;
        static_assert(kTrivialWontBindToNonTrivial<TaskSrc> &&
                      kInlineOnlyWontBindToHeapAllowed<TaskSrc> && kExtendedMatching<TaskSrc> &&
                      kSignatureMatches<TaskSrc>);
        doConvert<Op::kMoveAssign>(std::move(other));
        return *this;
    }

    /**
     * @brief Similar to move constructor in that the storage pointer itself is 'stolen'. The
     * source is left in an invalid state afterwards, and needs to have a new storage reference,
     * either via a similar move, or via transferTo() method.
     */
    template <typename SigOther, Copyability cbSrc, InlineSize sizeSrc, Triviality tSrc, bool Ext2,
              HeapPolicy hpSrc, ExtStorage extSrc>
        requires(ext == ExtStorage{true} && extSrc == ExtStorage{true})
    Task& moveWithStorage(
        Task<SigOther, cbSrc, sizeSrc, tSrc, Ext2, hpSrc, align, extSrc>&& other) {
        using TaskSrc = std::remove_cvref_t<decltype(other)>;
        static_assert(kTrivialWontBindToNonTrivial<TaskSrc> &&
                      kInlineOnlyWontBindToHeapAllowed<TaskSrc> && kExtendedMatching<TaskSrc> &&
                      kSignatureMatches<TaskSrc>);
        static constexpr auto kMoveStoragePtr{true};
        doConvert<Op::kMoveAssign, kMoveStoragePtr>(std::move(other));
        return *this;
    }

    Task(Task&& /*other*/) noexcept
        requires kIsTrivial
    = default;

    Task(Task&& other) noexcept
        requires(!kIsTrivial)
    {
        doConvert<Op::kMove>(std::move(other));
    }

    Task& operator=(Task&& /*other*/) noexcept
        requires(kIsTrivial && ext == ExtStorage{false})
    = default;

    Task& operator=(Task&& other) noexcept
        requires(!kIsTrivial || ext == ExtStorage{true})
    {
        if (this == &other) {
            return *this;
        }
        doConvert<Op::kMoveAssign>(std::move(other));
        return *this;
    }

    /*
     * @brief Swaps the given Tasks, transferring the payload between them.
     */
    void swap(Task& other) noexcept
        requires(ext == ExtStorage{false})
    {
        auto tmp = Task{std::move(other)};
        other = std::move(*this);
        (*this) = std::move(tmp);
    }

    /*
     * @brief Swaps the given Tasks, transferring the payload between them.
     */
    void swap(Task& other) noexcept
        requires(ext == ExtStorage{true})
    {
        auto tmp = Task{std::move(other)};
        other.moveWithStorage(std::move(*this));
        this->moveWithStorage(std::move(tmp));
    }

    /*
     * @brief Clears the Task, destructing any payload data and rendering the object invalid for
     * invocation until assigned new data.
     */
    Task& operator=(std::nullptr_t) {
        clear();
        return *this;
    }

    /*
     * @brief Initializes an empty Task
     */
    constexpr Task() = default;

    /*
     * @brief Initializes an empty Task
     */
    constexpr Task(std::nullptr_t) {};

    constexpr ~Task() noexcept
        requires kIsTrivial
    = default;

    constexpr ~Task() noexcept
        requires(!kIsTrivial)
    {
        storage_.doDelete();
    }

    constexpr void clear() noexcept {
        storage_.invoker = nullptr;
        if constexpr (!kIsTrivial) {
            storage_.doDelete();
        }
    }

#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wmissing-field-initializers"

    /**
     * @brief fn::Task constructor. The given constant callable and bound arguments are erased and
     * stored in a generic buffer and invoker pointer. The arguments must match the Signature and
     * respect the Task's constraints. Binding of Bound arguments is follows the given binder
     * object, either via back/front binding of manual index binding.
     */
    template <auto F, Binder binder, typename... BoundArgs>
    constexpr Task(auto* dataPtr, [[maybe_unused]] FunctionTag<F> /*unused*/,
                   BinderTag<binder> /*unused*/, BoundArgs&&... args)
        requires(ext == ExtStorage{true} && StoragePointer<decltype(dataPtr)>)  // NOLINT
        : storage_{.invoker = InvokerBuilder<Signature, std::remove_cv_t<decltype(*this)>, size>::
                       template getInvoker<binder, PayloadArgsDecayed<F, BoundArgs...>, F,
                                           std::decay_t<BoundArgs>...>()} {
        storage_.data = dataPtr;
        initStorage<F>(dataPtr, std::forward<BoundArgs>(args)...);
    }

    /**
     * @brief fn::Task constructor. The given constant callable and bound arguments are erased and
     * stored in a generic buffer and invoker pointer. The arguments must match the Signature and
     * respect the Task's constraints. Binding of Bound arguments is follows the given binder
     * object, either via back/front binding of manual index binding.
     */
    template <auto F, Binder binder, typename... BoundArgs>
        requires(ext == ExtStorage{false})
    constexpr Task([[maybe_unused]] FunctionTag<F> /*unused*/, BinderTag<binder> /*unused*/,
                   BoundArgs&&... args)
        : storage_{.invoker = InvokerBuilder<Signature, std::remove_cv_t<decltype(*this)>, size>::
                       template getInvoker<binder, PayloadArgsDecayed<F, BoundArgs...>, F,
                                           std::decay_t<BoundArgs>...>()} {
        initStorage<F>(storage_.getData(), std::forward<BoundArgs>(args)...);
    }

    /**
     * @brief fn::Task constructor. The given constant callable and bound arguments are erased and
     * stored in a generic buffer and invoker pointer. The arguments must match the Signature and
     * respect the Task's constraints. Binding of Bound arguments is follows the given binder
     * object, either via back/front binding of manual index binding.
     */
    template <auto F, typename... BoundArgs>
        requires(ext == ExtStorage{false})
    constexpr Task([[maybe_unused]] FunctionTag<F> /*unused*/, BoundArgs&&... args)
        : storage_{.invoker = InvokerBuilder<Signature, std::remove_cv_t<decltype(*this)>, size>::
                       template getInvoker<Binder<>{}, PayloadArgsDecayed<F, BoundArgs...>, F,
                                           std::decay_t<BoundArgs>...>()} {
        initStorage<F>(storage_.getData(), std::forward<BoundArgs>(args)...);
    }

    /**
     * @brief fn::Task constructor. The given constant callable and bound arguments are erased and
     * stored in a generic buffer and invoker pointer. The arguments must match the Signature and
     * respect the Task's constraints. Binding of Bound arguments is follows the given binder
     * object, either via back/front binding of manual index binding.
     */
    template <auto F, typename... BoundArgs>
    constexpr Task(auto* dataPtr, [[maybe_unused]] FunctionTag<F> /*unused*/, BoundArgs&&... args)
        requires(ext == ExtStorage{true} && StoragePointer<decltype(dataPtr)>)  //  NOLINT
        : Task{dataPtr, FunctionTag<F>{}, BinderTag<Binder<>{}>{},
               std::forward<BoundArgs>(args)...} {}

    /**
     * @brief fn::Task constructor. The given callable and bound arguments are erased and stored in
     * a generic buffer and invoker pointer. The arguments must match the Signature and respect the
     * Task's constraints. Binding of Bound arguments is follows the given binder object, either via
     * back/front binding of manual index binding.
     */
    template <Binder binder, typename... BoundArgs>
    constexpr Task(auto* dataPtr, BinderTag<binder> /*unused*/, auto&& f,
                   BoundArgs&&... args)  // NOLINT
        requires(ext == ExtStorage{true} && StoragePointer<decltype(dataPtr)> &&
                 !IsFunctionTag<std::remove_cvref_t<decltype(f)>>::value)
        : storage_{
              .invoker = InvokerBuilder<Signature, std::remove_cv_t<decltype(*this)>, size>::
                  template getInvoker<binder, PayloadDecayed<decltype(f), BoundArgs...>,
                                      std::decay_t<decltype(f)>, std::decay_t<BoundArgs>...>()} {
        storage_.data = dataPtr;
        initStorage(dataPtr, std::forward<decltype(f)>(f), std::forward<BoundArgs>(args)...);
    }

    /**
     * @brief fn::Task constructor. The given callable and bound arguments are erased and stored in
     * a generic buffer and invoker pointer. The arguments must match the Signature and respect the
     * Task's constraints. Binding of Bound arguments is follows the given binder object, either via
     * back/front binding of manual index binding.
     */
    template <Binder binder, typename... BoundArgs>
    constexpr Task(BinderTag<binder> /*unused*/, auto&& f,
                   BoundArgs&&... args)  // NOLINT
        requires(ext == ExtStorage{false} &&
                 !IsFunctionTag<std::remove_cvref_t<decltype(f)>>::value &&
                 (sizeof...(BoundArgs) > 0 || !IsTask<std::remove_cvref_t<decltype(f)>>::value))
        : storage_{
              .invoker = InvokerBuilder<Signature, std::remove_cv_t<decltype(*this)>, size>::
                  template getInvoker<binder, PayloadDecayed<decltype(f), BoundArgs...>,
                                      std::decay_t<decltype(f)>, std::decay_t<BoundArgs>...>()} {
        initStorage(storage_.getData(), std::forward<decltype(f)>(f),
                    std::forward<BoundArgs>(args)...);
    }

    /**
     * @brief fn::Task constructor. The given callable and bound arguments are erased and stored in
     * a generic buffer and invoker pointer. The arguments must match the Signature and respect the
     * Task's constraints. Binding of Bound arguments is attempted first at the back of the
     * callable, then at its front
     */
    template <typename... BoundArgs>
    constexpr Task(auto&& f, BoundArgs&&... args)  // NOLINT
        requires(ext == ExtStorage{false} && !kIsBinderTag<std::decay_t<decltype(f)>> &&
                 !IsFunctionTag<std::decay_t<decltype(f)>>::value &&
                 (sizeof...(BoundArgs) > 0 || !IsTask<std::decay_t<decltype(f)>>::value))
        : storage_{
              .invoker = InvokerBuilder<Signature, std::remove_cv_t<decltype(*this)>, size>::
                  template getInvoker<Binder<>{}, PayloadDecayed<decltype(f), BoundArgs...>,
                                      std::decay_t<decltype(f)>, std::decay_t<BoundArgs>...>()} {
        initStorage(storage_.getData(), std::forward<decltype(f)>(f),
                    std::forward<BoundArgs>(args)...);
    }

    /**
     * @brief fn::Task constructor. The given callable and bound arguments are erased and stored in
     * a generic buffer and invoker pointer. The arguments must match the Signature and respect the
     * Task's constraints. Binding of Bound arguments is attempted first at the back of the
     * callable, then at its front
     */
    template <typename... BoundArgs>
    constexpr Task(auto* dataPtr, auto&& f, BoundArgs&&... args)  // NOLINT
        requires(ext == ExtStorage{true} && StoragePointer<decltype(dataPtr)> &&
                 !kIsBinderTag<std::decay_t<decltype(f)>> &&
                 !IsFunctionTag<std::decay_t<decltype(f)>>::value)
        : Task{dataPtr, BinderTag<Binder<>{}>{}, std::forward<decltype(f)>(f),
               std::forward<decltype(args)>(args)...} {}

#pragma GCC diagnostic pop
};

/** @brief a move-only fn::Task */
template <typename Signature, InlineSize size = kDefaultInlineBytes,
          Triviality t = Triviality::kNonTrivial, HeapPolicy hp = HeapPolicy::kDisallow,
          Alignment alignment = alignof(std::max_align_t)>
using UniqueTask = Task<Signature, Copyability::kNonCopyable, size, t, false, hp, alignment>;

/**
 * @brief A fn::Task that defers the storage of the erased payload to an external destination
 */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          InlineSize size = kDefaultInlineBytes, Triviality t = Triviality::kNonTrivial,
          Alignment alg = alignof(std::max_align_t)>
using ExternalTask =
    Task<Signature, cp, size, t, false, HeapPolicy::kDisallow, alg, ExtStorage{true}>;

/** @brief a fn::Task with 8 bytes of Inline storage */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          Triviality t = Triviality::kNonTrivial, Alignment alg = alignof(std::max_align_t)>
using Task8 = Task<Signature, cp, 8, t, false, HeapPolicy::kDisallow, alg>;
/** @brief a fn::Task with 16 bytes of Inline storage */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          Triviality t = Triviality::kNonTrivial, Alignment alg = alignof(std::max_align_t)>
using Task16 = Task<Signature, cp, 16, t, false, HeapPolicy::kDisallow, alg>;
/** @brief a fn::Task with 32 bytes of Inline storage */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          Triviality t = Triviality::kNonTrivial, Alignment alg = alignof(std::max_align_t)>
using Task32 = Task<Signature, cp, 32, t, false, HeapPolicy::kDisallow, alg>;
/** @brief a fn::Task with 48 bytes of Inline storage */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          Triviality t = Triviality::kNonTrivial, Alignment alg = alignof(std::max_align_t)>
using Task48 = Task<Signature, cp, 48, t, false, HeapPolicy::kDisallow, alg>;
/** @brief a fn::Task with 64 bytes of Inline storage */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          Triviality t = Triviality::kNonTrivial, Alignment alg = alignof(std::max_align_t)>
using Task64 = Task<Signature, cp, 64, t, false, HeapPolicy::kDisallow, alg>;
/** @brief a fn::Task with 128 bytes of Inline storage */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          Triviality t = Triviality::kNonTrivial, Alignment alg = alignof(std::max_align_t)>
using Task128 = Task<Signature, cp, 128, t, false, HeapPolicy::kDisallow, alg>;
/** @brief a fn::Task with 256 bytes of Inline storage */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          Triviality t = Triviality::kNonTrivial, Alignment alg = alignof(std::max_align_t)>
using Task256 = Task<Signature, cp, 256, t, false, HeapPolicy::kDisallow, alg>;

/** @brief a fn::Task with 16 bytes of Inline storage of trivial payloads */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          Alignment alg = alignof(std::max_align_t)>
using TrivialTask16 = Task16<Signature, cp, Triviality::kTrivial, alg>;
/** @brief a fn::Task with 32 bytes of Inline storage of trivial payloads */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          Alignment alg = alignof(std::max_align_t)>
using TrivialTask32 = Task32<Signature, cp, Triviality::kTrivial, alg>;
/** @brief a fn::Task with 48 bytes of Inline storage of trivial payloads */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          Alignment alg = alignof(std::max_align_t)>
using TrivialTask48 = Task48<Signature, cp, Triviality::kTrivial, alg>;
/** @brief a fn::Task with 64 bytes of Inline storage of trivial payloads */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          Alignment alg = alignof(std::max_align_t)>
using TrivialTask64 = Task64<Signature, cp, Triviality::kTrivial, alg>;
/** @brief a fn::Task with 128 bytes of Inline storage of trivial payloads */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          Alignment alg = alignof(std::max_align_t)>
using TrivialTask128 = Task128<Signature, cp, Triviality::kTrivial, alg>;
/** @brief a fn::Task with 256 bytes of Inline storage of trivial payloads */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          Alignment alg = alignof(std::max_align_t)>
using TrivialTask256 = Task256<Signature, cp, Triviality::kTrivial, alg>;

/** @brief a fn::Task with 8 bytes of Inline storage */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          Triviality t = Triviality::kTrivial, Alignment alg = alignof(std::max_align_t)>
using SmallTask = Task8<Signature, cp, t, alg>;

/** @brief a fn::Task of trivial payloads */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          InlineSize size = kDefaultInlineBytes, Alignment alg = alignof(std::max_align_t)>
using TrivialTask =
    Task<Signature, cp, size, Triviality::kTrivial, false, HeapPolicy::kDisallow, alg>;

/** @brief a fn::Task with 8 bytes of Inline storage of trivial payloads */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          Alignment alg = alignof(std::max_align_t)>
using TrivialSmallTask = SmallTask<Signature, cp, Triviality::kTrivial, alg>;

/** @brief a fn::Task with 1 byte of Inline Storage, enough to hold a captureless lambda */
template <typename Signature, Copyability cp = Copyability::kCopyable>
using TrivialTaskCaptureless = TrivialTask<Signature, cp, 1>;

/** @brief a fn::Task with no Inline Storage. Viable to refer to constant-evaluated callables */
template <typename Signature, Copyability cp = Copyability::kCopyable>
using StaticTrivialTask = TrivialTask<Signature, cp, 0>;

/** @brief a fn::Task with heap enabled. Heap allocation is used if payload size exceeds inline
 * size. */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          InlineSize size = kDefaultInlineBytes, Alignment alg = alignof(std::max_align_t)>
using FlexTask = Task<Signature, cp, size, Triviality::kNonTrivial, false, HeapPolicy::kAllow, alg>;

/** @brief a move-only fn::Task with heap enabled. Heap allocation is used if payload size exceeds
 * inline size. */
template <typename Signature, InlineSize size = kDefaultInlineBytes,
          Alignment alg = alignof(std::max_align_t)>
using UniqueFlexTask = FlexTask<Signature, Copyability::kNonCopyable, size, alg>;

/** @brief a fn::Task with heap enabled and 8 bytes of Inline Storage. Heap allocation is used if
 * payload size exceeds inline size. */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          Alignment alg = alignof(std::max_align_t)>
using FlexTask8 = FlexTask<Signature, cp, 8, alg>;
/** @brief a fn::Task with heap enabled and 16 bytes of Inline Storage. Heap allocation is used if
 * payload size exceeds inline size. */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          Alignment alg = alignof(std::max_align_t)>
using FlexTask16 = FlexTask<Signature, cp, kDefaultInlineBytes, alg>;
/** @brief a fn::Task with heap enabled and 32 bytes of Inline Storage. Heap allocation is used if
 * payload size exceeds inline size. */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          Alignment alg = alignof(std::max_align_t)>
using FlexTask32 = FlexTask<Signature, cp, 32, alg>;
/** @brief a fn::Task with heap enabled and 64 bytes of Inline Storage. Heap allocation is used if
 * payload size exceeds inline size. */
template <typename Signature, Copyability cp = Copyability::kCopyable,
          Alignment alg = alignof(std::max_align_t)>
using FlexTask64 = FlexTask<Signature, cp, 64, alg>;

static_assert(TrivialTask<void(), Copyability::kCopyable, 0>::getSize() == sizeof(void*));

template <typename Sig, Copyability cp, InlineSize size, Triviality t, bool Ext, HeapPolicy hp,
          Alignment align>
Task(Task<Sig, cp, size, t, Ext, hp, align>) -> Task<Sig, cp, size, t, Ext, hp, align>;

template <auto F, typename... BoundArgs>
    requires((sizeof...(BoundArgs) > 0 || !IsTask<std::remove_cvref_t<decltype(F)>>::value) &&
             FunctionTraits<decltype(F)>::kValid &&
             TaskTypeDeductor<DeductorSettings<void>{}, FunctionTag<F>,
                              TaskBuilderRefFilterT<RefQualifier::kNone, BoundArgs>...>::kIsValid)
Task(FunctionTag<F>, BoundArgs&&...) -> Task<
    typename TaskTypeDeductor<DeductorSettings<void>{}, FunctionTag<F>,
                              TaskBuilderRefFilterT<RefQualifier::kNone, BoundArgs>...>::Signature,
    TaskTypeDeductor<DeductorSettings<void>{}, FunctionTag<F>,
                     TaskBuilderRefFilterT<RefQualifier::kNone, BoundArgs>...>::kCopyable,
    TaskTypeDeductor<DeductorSettings<void>{}, FunctionTag<F>,
                     TaskBuilderRefFilterT<RefQualifier::kNone, BoundArgs>...>::kPayloadSize,
    TaskTypeDeductor<DeductorSettings<void>{}, FunctionTag<F>,
                     TaskBuilderRefFilterT<RefQualifier::kNone, BoundArgs>...>::kTriviality,
    false, HeapPolicy::kDisallow,
    TaskTypeDeductor<DeductorSettings<void>{}, FunctionTag<F>,
                     TaskBuilderRefFilterT<RefQualifier::kNone, BoundArgs>...>::kAlignment>;

/*
 * @brief Deduction guide for fn::Task. Returns a fn::Task, deducing its type based on the calling
 * arguments.
 *
 */
template <typename F, typename... BoundArgs>
    requires(
        !IsFunctionTag<F>::value &&
        FunctionTraits<std::remove_reference_t<
            std::unwrap_reference_t<TaskBuilderRefFilterT<RefQualifier::kNone, F>>>>::kValid &&
        (sizeof...(BoundArgs) > 0 || !IsTask<std::remove_cvref_t<F>>::value) &&
        TaskTypeDeductor<DeductorSettings<void>{}, TaskBuilderRefFilterT<RefQualifier::kNone, F>,
                         TaskBuilderRefFilterT<RefQualifier::kNone, BoundArgs>...>::kIsValid)
Task(F&&, BoundArgs&&...) -> Task<
    typename TaskTypeDeductor<DeductorSettings<void>{},
                              TaskBuilderRefFilterT<RefQualifier::kNone, F>,
                              TaskBuilderRefFilterT<RefQualifier::kNone, BoundArgs>...>::Signature,
    TaskTypeDeductor<DeductorSettings<void>{}, TaskBuilderRefFilterT<RefQualifier::kNone, F>,
                     TaskBuilderRefFilterT<RefQualifier::kNone, BoundArgs>...>::kCopyable,
    TaskTypeDeductor<DeductorSettings<void>{}, TaskBuilderRefFilterT<RefQualifier::kNone, F>,
                     TaskBuilderRefFilterT<RefQualifier::kNone, BoundArgs>...>::kPayloadSize,
    TaskTypeDeductor<DeductorSettings<void>{}, TaskBuilderRefFilterT<RefQualifier::kNone, F>,
                     TaskBuilderRefFilterT<RefQualifier::kNone, BoundArgs>...>::kTriviality,
    false, HeapPolicy::kDisallow,
    TaskTypeDeductor<DeductorSettings<void>{}, TaskBuilderRefFilterT<RefQualifier::kNone, F>,
                     TaskBuilderRefFilterT<RefQualifier::kNone, BoundArgs>...>::kAlignment>;

/**
 * @brief Creates a blueprint for a fn::Task, storing a callable and possible Bound arguments
 * in-transit (as references), and deducting the type of fn::Task.
 *
 * @warning This function must always be used in a single chain expression that ends with build()
 * method, which creates the fn::Task. Without it, returning into a named variable will render it
 * invalid for post calls.
 *
 * @return Task Builder
 */
template <auto settings = DeductorSettings<void>{}, typename F, typename... BoundArgs>
    requires(IsDeductorSettings<settings>::value &&
             (!IsTask<TaskBuilderRefFilterT<RefQualifier::kNone, F>>::value ||
              sizeof...(BoundArgs) > 0))
FORCE_INLINE constexpr auto buildTask(F&& f, BoundArgs&&... args) {
    return TaskBuilder<settings, F, BoundArgs...>{std::forward<F>(f),
                                                  std::forward<BoundArgs>(args)...};
}

/**
 * @brief Creates a blueprint for a fn::Task from a given fn::Task, and storing it in transit for
 * the post-construction via build() method.
 *
 * @warning This function must always be used in a single chain expression that ends with build()
 * method, which creates the fn::Task. Without it, returning into a named variable will render it
 * invalid for post calls.
 *
 * @return Task Builder
 */
template <auto settings = DeductorSettings<void>{}, typename F, typename... BoundArgs>
    requires(IsDeductorSettings<settings>::value && IsTask<std::decay_t<F>>::value)
FORCE_INLINE constexpr auto buildTask(F&& f) {
    using TaskSrc = std::decay_t<F>;
    static constexpr auto kSettings =
        DeductorSettings<typename TaskSrc::Signature>{settings.binding,
                                                      settings.cb.value_or(TaskSrc::kCopyability),
                                                      settings.size.value_or(TaskSrc::kSize),
                                                      settings.t.value_or(TaskSrc::kTriviality),
                                                      settings.hp.value_or(TaskSrc::kHeapPolicy),
                                                      settings.alg.value_or(TaskSrc::kAlignment),
                                                      settings.ref,
                                                      settings.extSt};
    return TaskBuilder<kSettings, F, BoundArgs...>{std::forward<F>(f)};
}

/**
 * @brief Creates a blueprint for a fn::Task, taking a constant-callable and storing possible Bound
 * arguments in-transit (as references), and deducting the type of fn::Task.
 *
 * @warning This function must always be used in a single chain expression that ends with build()
 * method, which creates the fn::Task. Without it, returning into a named variable will render it
 * invalid for post calls.
 *
 * @return Task Builder
 */
template <auto F, auto settings = DeductorSettings<void>{}, typename... BoundArgs>
FORCE_INLINE constexpr auto buildTask(BoundArgs&&... args) {
    return TaskBuilder<settings, FunctionTag<F>, BoundArgs...>{std::forward<BoundArgs>(args)...};
}

/**
 * @brief Creates a fn::Task, taking a callable and optional bound arguments. The type and binding
 * can be deduced automatically (bind back is attempted before bind front), as well as overriding
 * by the template settings
 *
 * @note While settings can be given here, consider buildTask() for better and smooth control over
 * all options.
 *
 * @return fn::Task
 */
template <auto settings = DeductorSettings<void>{}, typename F, typename... BoundArgs>
    requires IsDeductorSettings<settings>::value
FORCE_INLINE constexpr auto makeTask(F&& f, BoundArgs&&... args) {
    return buildTask<settings>(std::forward<F>(f), std::forward<BoundArgs>(args)...).build();
}

/**
 * @brief Creates a fn::Task, taking a constant callable and optional bound arguments. The type and
 * binding can be deduced automatically  (bind back is attempted before bind front), as well as
 * overriding by the template settings
 *
 * @note While settings can be given here, consider buildTask() for better and smooth control over
 * all options.
 *
 * @return fn::Task
 */
template <auto F, auto settings = DeductorSettings<void>{}, typename... BoundArgs>
FORCE_INLINE constexpr auto makeTask(BoundArgs&&... args) {
    return buildTask<F, settings>(std::forward<BoundArgs>(args)...).build();
}

/**
 * @brief Creates a fn::Task with a given Signature, taking a callable and optional bound arguments.
 * The type and binding are deduced automatically (bind back is attempted before bind front).
 *
 * @note For better control of settings, consider buildTask() instead
 *
 * @return fn::Task
 */
template <typename Signature, typename F, typename... BoundArgs>
FORCE_INLINE constexpr auto makeTask(F&& f, BoundArgs&&... args) {
    return buildTask(std::forward<F>(f), std::forward<BoundArgs>(args)...)
        .template withSignature<Signature>()
        .build();
}

/**
 * @brief Creates a fn::Task with a given Signature, taking a constant callable and optional bound
 * arguments. The type and binding are deduced automatically (bind back is attempted before bind
 * front).
 *
 * @note For better control of settings, consider buildTask() instead
 *
 * @return fn::Task
 */
template <typename Signature, auto F, typename... BoundArgs>
FORCE_INLINE constexpr auto makeTask(BoundArgs&&... args) {
    return buildTask<F>(std::forward<BoundArgs>(args)...)
        .template withSignature<Signature>()
        .build();
}

/**
 * @brief Creates a fn::Task, taking a callable and optional bound arguments which will bind to its
 * front. The type is deduced automatically but can be overriden given custom settings.
 *
 * @note If other settings are desired, consider buildTask() for better and smooth control over all
 * options.
 *
 * @return fn::Task
 */
template <auto settings = DeductorSettings<void>{}>
FORCE_INLINE auto bindFrontTask(auto&& f, auto&&... args)
    requires(sizeof...(args) > 0 || !IsNamedTask<std::decay_t<decltype(f)>>::value)
{
    return buildTask<settings>(std::forward<decltype(f)>(f), std::forward<decltype(args)>(args)...)
        .bindFront()
        .build();
}

/**
 * @brief Creates a fn::Task, taking a callable and optional bound arguments which will bind to its
 * back. The type is deduced automatically but can be overriden given custom settings.
 *
 * @note If other settings are desired, consider buildTask() for better and smooth control over all
 * options.
 *
 * @return fn::Task
 */
template <auto settings = DeductorSettings<void>{}>
FORCE_INLINE auto bindBackTask(auto&& f, auto&&... args)
    requires(sizeof...(args) > 0 || !IsNamedTask<std::decay_t<decltype(f)>>::value)
{
    return buildTask<settings>(std::forward<decltype(f)>(f), std::forward<decltype(args)>(args)...)
        .bindBack()
        .build();
}

/**
 * @brief Creates a fn::Task, taking a constant callable and optional bound arguments which will
 * bind to its front. The type is deduced automatically but can be overriden given custom settings.
 *
 * @note If other settings are desired, consider buildTask() for better and smooth control over all
 * options.
 *
 * @return fn::Task
 */
template <auto F, auto settings = DeductorSettings<void>{}>
FORCE_INLINE auto bindFrontTask(auto&&... args) {
    return buildTask<F, settings>(std::forward<decltype(args)>(args)...).bindFront().build();
}

/**
 * @brief Creates a fn::Task, taking a constant callable and optional bound arguments which will
 * bind to its back. The type is deduced automatically but can be overriden given custom settings.
 *
 * @note If other settings are desired, consider buildTask() for better and smooth control over all
 * options.
 *
 * @return fn::Task
 */
template <auto F, auto settings = DeductorSettings<void>{}>
FORCE_INLINE auto bindBackTask(auto&&... args) {
    return buildTask<F, settings>(std::forward<decltype(args)>(args)...).bindBack().build();
}

/**
 * @brief Creates a fn::Task with heap enabled, taking a callable and optional bound arguments. The
 * type and binding can be deduced automatically (bind back is attempted before bind front), as well
 * as overriding by the template settings
 *
 * @note While settings can be given here, consider buildTask() for better and smooth control over
 * all options.
 *
 * @return fn::Task
 */
template <auto settings = DeductorSettings<void>{}, typename F, typename... BoundArgs>
    requires IsDeductorSettings<settings>::value
FORCE_INLINE constexpr auto makeFlexTask(F&& f, BoundArgs&&... args) {
    return buildTask<settings>(std::forward<F>(f), std::forward<BoundArgs>(args)...)
        .allowHeap()
        .build();
}

/**
 * @brief Creates a fn::Task with heap enabled and with the target signature, taking a callable and
 * optional bound arguments. The type and binding can be deduced automatically (bind back is
 * preferred before bind front), as well as overriding by the template settings
 *
 * @note While settings can be given here, consider buildTask() for better and smooth control over
 * all options.
 *
 * @return fn::Task
 */
template <typename Sig, typename F, typename... BoundArgs>
FORCE_INLINE constexpr auto makeFlexTask(F&& f, BoundArgs&&... args) {
    return buildTask<DeductorSettings<Sig>{}>(std::forward<F>(f),
                                              std::forward<decltype(args)>(args)...)
        .allowHeap()
        .build();
}

/**
 * @brief Creates a fn::Task with heap enabled, taking a constant callable and optional bound
 * arguments. The type and binding can be deduced automatically (bind back is attempted before bind
 * front), as well as overriding by the template settings
 *
 * @note While settings can be given here, consider buildTask() for better and smooth control over
 * all options.
 *
 * @return fn::Task
 */
template <auto F, auto settings = DeductorSettings<void>{}, typename... BoundArgs>
FORCE_INLINE constexpr auto makeFlexTask(BoundArgs&&... args) {
    return buildTask<F, settings>(std::forward<decltype(args)>(args)...).allowHeap().build();
}

/**
 * @brief Creates a fn::Task with heap enabled and with the target signature, taking a static
 * callable and optional bound arguments. The type and binding can be deduced automatically (bind
 * back is preferred before bind front), as well as overriding by the template settings
 *
 * @note While settings can be given here, consider buildTask() for better and smooth control over
 * all options.
 *
 * @return fn::Task
 */
template <typename Sig, auto F, typename... BoundArgs>
FORCE_INLINE constexpr auto makeFlexTask(BoundArgs&&... args) {
    return buildTask<F, DeductorSettings<Sig>{}>(std::forward<decltype(args)>(args)...)
        .allowHeap()
        .build();
}

/**
 * @brief Creates a fn::Task, taking a callable and optional bound arguments. The resulting task
 * will store by reference any provided lvalue-referencing argument (otherwise, it is still stored
 * by value). The type and binding can be deduced automatically (bind back is attempted before bind
 * front), as well as overriding by the template settings
 *
 * @note While settings can be given here, consider buildTask() for better and smooth control over
 * all options.
 *
 * @return fn::Task
 */
template <auto settings = DeductorSettings<void>{}, typename F, typename... BoundArgs>
    requires IsDeductorSettings<settings>::value
FORCE_INLINE constexpr auto makeRefTask(F&& f, BoundArgs&&... args) {
    return buildTask<settings>(std::forward<F>(f), std::forward<BoundArgs>(args)...)
        .byRef()
        .build();
}

/**
 * @brief Creates a fn::Task, taking a callable and optional bound arguments. The resulting task
 * will store by constant reference any provided lvalue-referencing argument (otherwise, it is still
 * stored by value). The type and binding can be deduced automatically (bind back is attempted
 * before bind front), as well as overriding by the template settings
 *
 * @note While settings can be given here, consider buildTask() for better and smooth control over
 * all options.
 *
 * @return fn::Task
 */
template <auto settings = DeductorSettings<void>{}, typename F, typename... BoundArgs>
    requires IsDeductorSettings<settings>::value
FORCE_INLINE constexpr auto makeCRefTask(F&& f, BoundArgs&&... args) {
    return buildTask<settings>(std::forward<F>(f), std::forward<BoundArgs>(args)...)
        .byCRef()
        .build();
}

/**
 * @brief Creates a fn::Task, taking a constant callable and optional bound arguments. The resulting
 * task will store by reference any provided lvalue-referencing argument (otherwise, it is still
 * stored by value). The type and binding can be deduced automatically (bind back is attempted
 * before bind front), as well as overriding by the template settings
 *
 * @note While settings can be given here, consider buildTask() for better and smooth control over
 * all options.
 *
 * @return fn::Task
 */
template <auto F, auto settings = DeductorSettings<void>{}, typename... BoundArgs>
    requires IsDeductorSettings<settings>::value
FORCE_INLINE constexpr auto makeRefTask(BoundArgs&&... args) {
    return buildTask<F, settings>(std::forward<BoundArgs>(args)...).byRef().build();
}

/**
 * @brief Creates a fn::Task, taking a constant callable and optional bound arguments. The resulting
 * task will store by constant reference any provided lvalue-referencing argument (otherwise, it is
 * still stored by value). The type and binding can be deduced automatically (bind back is attempted
 * before bind front), as well as overriding by the template settings
 *
 * @note While settings can be given here, consider buildTask() for better and smooth control over
 * all options.
 *
 * @return fn::Task
 */
template <auto F, auto settings = DeductorSettings<void>{}, typename... BoundArgs>
    requires IsDeductorSettings<settings>::value
FORCE_INLINE constexpr auto makeCRefTask(BoundArgs&&... args) {
    return buildTask<F, settings>(std::forward<BoundArgs>(args)...).byCRef().build();
}

}  // namespace fn

#endif  // FN_TASK_HPP