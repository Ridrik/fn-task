## v1.6.1 - December 2026
### Added
- `fn::ref`/`fn::cref` can now be constructed directly with `std::reference_wrapper` objects.
### Updated
- Added strong type boolean to the extended implementation template option
- Small code clarity fixes/additions

## v1.6.0 - December 2026
### Added
- Introduced External storage type for fn::Task, as fn::ExternalTask, allowing external buffer to be provided to a non-owning Task. This can be particularly useful for memory pools, homogeneous static buffer allocations, etc...
Example:
```cpp
        std::array<std::byte, 40> data1{};
        std::array<std::byte, 40> data2{};
        auto extTask = fn::buildTask([](int a, std::array<double, 3>) {}, std::array<double, 3>{})
                           .external(data1.data())
                           .build();
        auto extTask2 = fn::buildTask([](int a, std::array<double, 3>) {}, std::array<double, 3>{})
                            .external(data2.data())
                            .build();
        extTask = std::move(
            extTask2);  // Moves payload allocated on data2 to data, no storage 'steal' happen
        extTask2.moveWithStorage(
            std::move(extTask));           // Moves with storage 'steal'. extTask2 now has 'data1'
                                           // storage. extTask becomes invalid
        extTask.transferTo(data2.data());  // Get new storage view
        auto extTask3 = std::move(
            extTask2);  // Move constructor, steals storage. extTask3 now has 'data1' storage.

```

## v1.5.3 - November 2026
### Added
- Added code documentation to factory builder and functions, as well as to `fn::Task` and `fn::NamedTask`
### Updated
- Simplified constructer code and removed obsolete constructors
- Applied correctness on pointer conversion with `std::launder`

## v1.5.2 - November 2026
### Added
- Factory bindFrom() method, allowing to bind all BoundArgs from a certain index on the given callable
- Factory like() method, which takes a `fn::Task` and enforces its type onto the factory for the new task.
- Bind support for std::bind_back/std::bind_front for libc++
### Updated
- Updated alias of `fn::Task` to better simplify different alias and template options.
### Fixed
- Fixed an issue where index binding could freeze clangd parsing given wrong user input.
- Added better assertions for error handling, specially with index binding

## v1.5.1 - November 2026
### Fixed
- Fixed signature deduction and invocation on complex cases that involve references being called with different qualifiers
- Added permissive signature conversion requests during factory build when arguments can be called with multiple possible cv-ref qualifiers.

## v1.5.0 - November 2026
### Added
- Added index binding, extending options to bind from just front/back binding. This allows bound arguments to bind to any localized argument of the inner callable. Use `bintTo` on build factory to bind to specific indices (example below):

```cpp
            auto customBindTask =
                fn::buildTask([](const std::string&, const int&, const std::string&) {}, "hi",
                              "hey")
                    .bindTo<0, 2>()
                    .build();
            customBindTask(3);

```

## v1.4.1 - November 2026
### Added
- byCRef() factory method, taking all lvalue-ref arguments by reference to the constant referenced-to type.
- swap() method, allowing any 2 objects of `fn::Task` or `fn::NamedTask` to be swapped (type - including template - must match).
- Expanded/relaxed signature conversion at factory/build. For instance, this allows the user to request a signature of `int(std::string&)` given a factory-deduced signature of `double(const std::string&)`, since double is convertible to int, and `std::string&` is convertible to `const std::string&`.

## v1.4.0 - November 2026
### Fixed
- Various niche invocation scenarios fixed
### Added
- Added build factories for automatic and smooth property building for `fn::Task` and `fn::NamedTask`:
- Added `fn::ref` and `fn::cref`. They store a reference to an object, like `std::reference_wrapper`, but with the addition of being convertible to an rvalue-reference of the inner type. Prefer them when you want a reference of an object to move it at invocation, or anywhere else where your logic isn't based directly on std::reference_wrapper.

```cpp

        auto hi = std::string{"hi"};
        auto hey = std::string{"hey"};
        auto task =
            fn::buildTask([](std::string& a, std::string& b) noexcept { a = "Hi There"; }, hi)
                .withSignature<void(std::string&)>()
                .withInlineSize<8>()
                .moveOnly()
                .withAlignment<8>()
                .allowHeap()
                .bindFront()
                .byRef()
                .build();
        task(hey);
        std::cout << "New string is: " << hi << '\n';   // Prints "Hi There"

        // Or, building the print once and applying its type to any task
        constexpr auto kMySettings = fn::getSettings()
                                         .withSignature<void(std::string&)>()
                                         .withInlineSize<8>()
                                         .moveOnly()
                                         .withAlignment<8>()
                                         .allowHeap()
                                         .bindFront()
                                         .byRef();
        auto taskMimic = fn::makeTask<kMySettings>(
            [](std::string& a, std::string& b) noexcept { a = "Hi There"; }, hi);

         // Example of fn::ref
         auto otherTask = fn::buildTask([](int, std::string&&) {}, fn::ref(hi)).build();
            otherTask(3);
        // Error: std::reference_wrapper<std::string> isn't implicitly convertible to std::string&&
        // auto otherTask2 = fn::buildTask([](int, std::string&&) {}, std::ref(hi)).build();

```

## v1.3.0 - November 2026
### Updated
- Better deductors and conversions, including Task to Task, NamedTask to NamedTask, Signature conversions, deduction fixes, etc.

## v1.2.0 - November 2026
### Added
- Added qualifiers on signature, such as 'const', l-value/r-value reference, and noexcept, alongside updated deduction guides when making tasks.
Example:
 ```cpp
    // Gets deducted as void(int) const, since lambdas are usually either const or mutable in
    // qualifications
    auto task = fn::Task{[](int a, double b) {}, 3.0};

    class Wrapper {
       public:
        std::string str;

        std::string operator()(std::size_t& s) && {
            s += str.size();
            return std::move(str);
        }
    };

    // operator itself is &&, while captured argument std::size_t is taken as '&', hence signature
    // is a cv-less std::string()
    auto task2 = fn::makeTask(Wrapper{"Hello World"}, std::size_t{5});
    static_assert(decltype(task2)::matchesSignature<std::string()>());
    std::cout << "Message is " << task2() << '\n';
 ```
- Added reference option for `fn::NamedTask`, behaving similarly to `fn::Task`. See `fn::makeRefNamedTask`.
- Added ability to retrieve bound arguments from `fn::NamedTask`. Fetch it via `fn::NamedTask::getBoundArgs<I>()`.

### Removed
- Removed 'Mutable' template option, given that mutability is implicitly part of the signature with this new update and given the changes above.

## v1.1.3 - March 2026
### Added
- Explicit named task for 'this' pointer as `void*`, via `fn::makeThisTask`. Example:
 ```cpp
 auto task = fn::makeThisTask([](const Payload& payload, void* ptr){
    auto& self = *static_cast<MyModule>(self);
  // Process payload with your module
  }, myModulePtr);
```

## v1.1.2 - March 2026
### Added
- readme example for `fn::NamedTask`
### Fixed
- Fixed issue with static assert on invocation check for `fn::NamedTask`

## v1.1.1 - March 2026
### Fixed
- Fixed an issue related with front invocation, regarding proper forwarding of call arguments within a movable payload, so as to preserve either lvalue or rvalue references.

## v1.1.0 - March 2026
### Added
- `fn::NamedTask`: NamedTask is the opposite of `fn::Task`, being a typed callable. Its type is directly tied to the bound arguments given by the user, being powerful in automatically detecting such construction via its deduction guides. Because of this different nature, the indirection of a type-erased callable is no longer needed, and faster invocation performance may be achieved (see benchmark), at the expense of type-erased flexibility. It can be used, for example, for a common payload Task (as can be the case in pub-sub systems), alongside a `void*` to store typical `this` pointers of each module of yours. since `fn::NamedTask` is a callable itself, it can be naturally transferred to `fn::Task` whenever needed.
- Benchmarks: added initial and limited benchmarks, using `nanobench`, for comparison between `fn::Task`, `fn::NamedTask` and `std::function`, on both pure invocation cases and on "fetch and run" scenario (consumer simulation case).

## v1.0.0 - March 2026
Initial tag release
### Added
- fn::Task. fn::Task is a type-erased callable for c++23+, meant as a flexible alternative to std::function. It supports manual selection of inline stack size, automatic bind_front/bind_back functionality, mutability and heap toggles, as well as move only callables and extensible set of deduction guides.