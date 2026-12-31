#pragma once
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <functional>
#include <list>
#include <mutex>

// The time of the simulator. It stands still while any task works, and jumps to the end of the shortest wait when all of
// them wait. So waits cost nothing, and the same steps always give the same pictures. Every wait of a task goes through
// here: delay(), notifications, semaphores and mutexes.
class SimClock {
  struct Waiter {
    std::function<bool()> take;  // true once what it waits for is there, which it then has
    int64_t until;
    bool done = false, late = false;
    std::condition_variable wake;
  };

  std::mutex mutex_;
  std::list<Waiter*> waiters_;
  std::atomic<int64_t> now_{0};
  int working_ = 1;  // tasks that do not wait; the main one is the first
  uint64_t moves_ = 0;

  void resume(const std::list<Waiter*>::iterator at, const bool late) {
    Waiter* const waiter = *at;
    waiters_.erase(at);
    waiter->done = true;
    waiter->late = late;
    ++working_;
    ++moves_;
    waiter->wake.notify_one();
  }

  // To the end of the shortest wait. One task goes on at a time, so that their order is always the same.
  void jump() {
    auto first = waiters_.end();
    for (auto it = waiters_.begin(); it != waiters_.end(); ++it) {
      if ((*it)->until != FOREVER && (first == waiters_.end() || (*it)->until < (*first)->until)) first = it;
    }
    if (first == waiters_.end()) return;
    if (now_ < (*first)->until) now_ = (*first)->until;
    resume(first, true);
  }

 public:
  static constexpr int64_t FOREVER = INT64_MAX;
  std::atomic<bool> stopped{false};  // while the program waits for a command

  static SimClock& get() {
    static SimClock clock;
    return clock;
  }

  // Asking takes a moment, so that a loop that waits by asking comes to an end.
  int64_t micros() { return ++now_; }

  // False when it took too long.
  bool wait(std::function<bool()> take, const int64_t us) {
    std::unique_lock lock(mutex_);
    if (take()) return true;
    if (us <= 0) return false;
    Waiter waiter{std::move(take), us == FOREVER ? FOREVER : now_ + us};
    waiters_.push_back(&waiter);
    if (--working_ == 0) jump();
    while (!waiter.done) {
      const uint64_t before = moves_;
      // A task can also be stuck on a lock of the C++ library that a waiting one holds. Then time has to go on.
      if (waiter.wake.wait_for(lock, std::chrono::milliseconds(500)) == std::cv_status::timeout && !waiter.done &&
          before == moves_ && !stopped) {
        jump();
      }
    }
    return !waiter.late;
  }

  // Changes something that tasks wait for, and wakes those that have it now.
  template <typename Change>
  auto change(Change&& what) {
    const std::lock_guard lock(mutex_);
    const auto result = what();
    for (auto it = waiters_.begin(); it != waiters_.end();) {
      const auto at = it++;
      if ((*at)->take()) resume(at, false);
    }
    return result;
  }

  void taskStarts() {
    const std::lock_guard lock(mutex_);
    ++working_;
  }
  void taskEnds() {
    const std::lock_guard lock(mutex_);
    if (--working_ == 0) jump();
  }
};
