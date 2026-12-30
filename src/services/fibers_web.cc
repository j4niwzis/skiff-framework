// SPDX-License-Identifier: AGPL-3.0-only
module;
#include <emscripten.h>
#include <emscripten/fiber.h>
export module skiff.platform.fibers;
import std;

export namespace skiff::platform::fibers {
struct forced_unwind {};
class fiber;
namespace detail {
// A stack's bytes, from and to a multiple of 16: what the compiled code takes
// every frame to stand on. Emscripten allocates to 8, so every other fiber ran
// on frames 8 off, where the code reaches a field by or-ing its offset in: the
// C library's write to stderr took its empty buffer for the text, and wrote
// nothing for good -- a login's first log line, the network's thread never
// back from it, the page's own thread drowned in what it was asked to write.
class aligned_stack {
public:
  static constexpr std::size_t kAlign = 16;
  explicit aligned_stack(std::size_t size) : room_(rounded(size) + kAlign - 1), size_(rounded(size)) {
    void *at = room_.data();
    std::size_t left = room_.size();
    data_ = std::align(kAlign, size_, at, left);
  }
  aligned_stack(const aligned_stack &) = delete;
  aligned_stack &operator=(const aligned_stack &) = delete;
  [[nodiscard]] void *data() const { return data_; }
  [[nodiscard]] std::size_t size() const { return size_; }

private:
  static constexpr std::size_t rounded(std::size_t size) { return (size + kAlign - 1) / kAlign * kAlign; }
  std::vector<std::byte> room_;
  std::size_t size_;
  void *data_ = nullptr;
};
struct state {
  emscripten_fiber_t context{};
  aligned_stack stack;
  std::vector<std::byte> saved;
  std::weak_ptr<state> caller;
  bool finished = false, cancel = false;
  explicit state(std::size_t size) : stack(size), saved(size) {}
};
inline thread_local state *active = nullptr;
inline thread_local std::shared_ptr<state> root;
inline void current() {
  if (active) return;
  root = std::make_shared<state>(256 * 1024);
  emscripten_fiber_init_from_current_context(&root->context, root->saved.data(), root->saved.size());
  active = root.get();
}
}

// Emscripten's C entry point is the only erased boundary. Each fiber keeps
// its body's concrete type, and its shared owner destroys that type.
class fiber {
public:
  fiber() = default;
  explicit fiber(std::shared_ptr<detail::state> state) : state_(std::move(state)) {}
  fiber(const fiber &) = delete;
  fiber &operator=(const fiber &) = delete;
  fiber(fiber &&) noexcept = default;
  fiber &operator=(fiber &&other) noexcept {
    if (this != &other) { finish(); state_ = std::move(other.state_); }
    return *this;
  }
  ~fiber() { finish(); }
  fiber resume() && {
    detail::current();
    auto target = std::exchange(state_, {});
    if (!target || target->finished) return {};
    detail::state *from = detail::active;
    // A parent continuation must retain its original caller: swapping back
    // to the loop does not make the loop a child of the suspended fiber.
    if (target.get() != detail::root.get()) {
      target->caller = from == detail::root.get() ? detail::root : from->caller.lock();
    }
    detail::active = target.get();
    emscripten_fiber_swap(&from->context, &target->context);
    detail::active = from;
    if (from->cancel) throw forced_unwind{};
    return target->finished ? fiber{} : fiber(std::move(target));
  }
private:
  void finish() noexcept {
    if (!state_ || state_ == detail::root || state_->finished || state_.use_count() != 1) return;
    state_->cancel = true;
    try { auto stopped = std::move(*this).resume(); } catch (...) { std::terminate(); }
  }
  std::shared_ptr<detail::state> state_;
};

template <class Body> struct entry : detail::state {
  Body body;
  entry(Body value, std::size_t size) : detail::state(size), body(std::move(value)) {
    emscripten_fiber_init(&context, +[](void *opaque) {
      // The C API hands back the same concrete entry pointer.
      auto &self = *static_cast<entry *>(opaque);
      auto caller = self.caller.lock();
      try {
        fiber next = self.body(fiber(caller));
      } catch (const forced_unwind &) {
      }
      // This finished stack is released by its caller, so no owning local
      // may remain on it when we switch away permanently.
      auto *destination = caller.get();
      caller.reset();
      self.finished = true;
      detail::active = destination;
      emscripten_fiber_swap(&self.context, &destination->context);
      std::terminate();
    }, this, stack.data(), stack.size(), saved.data(), saved.size());
  }
};
template <class Body> fiber make(Body body, std::size_t stack) {
  detail::current();
  return fiber(std::make_shared<entry<Body>>(std::move(body), stack));
}
template <class Io> void run(Io &io) {
  // Fetch callbacks are delivered by the worker's JavaScript event loop.
  // A blocking io_context::run would prevent every response from arriving.
  while (!io.stopped()) { io.poll(); emscripten_sleep(1); }
}
}
