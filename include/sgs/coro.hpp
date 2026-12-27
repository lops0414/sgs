#pragma once

// C++20 stackless coroutine Task<T>.
// - Lazy start (initial_suspend = suspend_always)
// - Symmetric transfer on final suspend and on nested co_await
// - RAII: destroying an unfinished Task destroys its coroutine frame (and any
//   nested frames owned by it), which makes early game termination leak-free.

#include <coroutine>
#include <exception>
#include <optional>
#include <utility>

namespace sgs {

namespace detail {

struct FinalAwaiter {
    bool await_ready() const noexcept { return false; }

    template <typename Promise>
    std::coroutine_handle<> await_suspend(std::coroutine_handle<Promise> self) noexcept {
        const std::coroutine_handle<> continuation = self.promise().continuation;
        return continuation ? continuation : std::noop_coroutine();
    }

    void await_resume() const noexcept {}
};

}  // namespace detail

template <typename T>
class Task {
public:
    struct promise_type {
        std::optional<T> value;
        std::exception_ptr exception;
        std::coroutine_handle<> continuation = nullptr;

        Task get_return_object() noexcept {
            return Task(std::coroutine_handle<promise_type>::from_promise(*this));
        }
        std::suspend_always initial_suspend() const noexcept { return {}; }
        detail::FinalAwaiter final_suspend() const noexcept { return {}; }
        void return_value(T v) { value.emplace(std::move(v)); }
        void unhandled_exception() noexcept { exception = std::current_exception(); }
    };

    using handle_type = std::coroutine_handle<promise_type>;

    explicit Task(handle_type handle = nullptr) noexcept : handle_(handle) {}
    Task(Task&& other) noexcept : handle_(other.handle_) { other.handle_ = nullptr; }
    Task& operator=(Task&& other) noexcept {
        if (this != &other) {
            if (handle_) {
                handle_.destroy();
            }
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }
    Task(const Task&) = delete;
    Task& operator=(const Task&) = delete;

    ~Task() {
        if (handle_) {
            handle_.destroy();
        }
    }

    // Starts or resumes the coroutine. Only the root task needs this call;
    // nested tasks are driven by symmetric transfer.
    void resume() {
        if (handle_ && !handle_.done()) {
            handle_.resume();
        }
    }

    bool done() const noexcept { return !handle_ || handle_.done(); }
    bool valid() const noexcept { return handle_ != nullptr; }
    std::exception_ptr exception() const noexcept {
        return handle_ ? handle_.promise().exception : nullptr;
    }

    struct Awaiter {
        handle_type handle;

        bool await_ready() const noexcept { return !handle || handle.done(); }

        std::coroutine_handle<> await_suspend(std::coroutine_handle<> awaiting) noexcept {
            handle.promise().continuation = awaiting;
            // Symmetric transfer directly into the nested coroutine.
            return handle;
        }

        T await_resume() {
            auto& promise = handle.promise();
            if (promise.exception) {
                std::rethrow_exception(promise.exception);
            }
            if (!promise.value.has_value()) {
                return T{};
            }
            return std::move(*promise.value);
        }
    };

    Awaiter operator co_await() const noexcept { return Awaiter{handle_}; }

private:
    handle_type handle_ = nullptr;
};

template <>
class Task<void> {
public:
    struct promise_type {
        std::exception_ptr exception;
        std::coroutine_handle<> continuation = nullptr;

        Task get_return_object() noexcept {
            return Task(std::coroutine_handle<promise_type>::from_promise(*this));
        }
        std::suspend_always initial_suspend() const noexcept { return {}; }
        detail::FinalAwaiter final_suspend() const noexcept { return {}; }
        void return_void() const noexcept {}
        void unhandled_exception() noexcept { exception = std::current_exception(); }
    };

    using handle_type = std::coroutine_handle<promise_type>;

    explicit Task(handle_type handle = nullptr) noexcept : handle_(handle) {}
    Task(Task&& other) noexcept : handle_(other.handle_) { other.handle_ = nullptr; }
    Task& operator=(Task&& other) noexcept {
        if (this != &other) {
            if (handle_) {
                handle_.destroy();
            }
            handle_ = other.handle_;
            other.handle_ = nullptr;
        }
        return *this;
    }
    Task(const Task&) = delete;
    Task& operator=(const Task&) = delete;

    ~Task() {
        if (handle_) {
            handle_.destroy();
        }
    }

    void resume() {
        if (handle_ && !handle_.done()) {
            handle_.resume();
        }
    }

    bool done() const noexcept { return !handle_ || handle_.done(); }
    bool valid() const noexcept { return handle_ != nullptr; }
    std::exception_ptr exception() const noexcept {
        return handle_ ? handle_.promise().exception : nullptr;
    }

    struct Awaiter {
        handle_type handle;

        bool await_ready() const noexcept { return !handle || handle.done(); }

        std::coroutine_handle<> await_suspend(std::coroutine_handle<> awaiting) noexcept {
            handle.promise().continuation = awaiting;
            return handle;
        }

        void await_resume() const {
            auto& promise = handle.promise();
            if (promise.exception) {
                std::rethrow_exception(promise.exception);
            }
        }
    };

    Awaiter operator co_await() const noexcept { return Awaiter{handle_}; }

private:
    handle_type handle_ = nullptr;
};

}  // namespace sgs
