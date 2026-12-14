#include "behaviortree_cpp/utils/thread_safe_signal.h"

#include <atomic>
#include <cstddef>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

using BT::ThreadSafeSignal;

namespace
{
struct ExpectedThreadSafeSignalLayout
{
  std::mutex mutex_;
  std::vector<std::weak_ptr<ThreadSafeSignal<>::Subscription>> subscribers_;
};

static_assert(sizeof(ThreadSafeSignal<>) == sizeof(ExpectedThreadSafeSignalLayout),
              "ThreadSafeSignal layout must stay ABI-compatible with 4.11.x");
static_assert(alignof(ThreadSafeSignal<>) == alignof(ExpectedThreadSafeSignalLayout),
              "ThreadSafeSignal alignment must stay ABI-compatible with 4.11.x");
}  // namespace

TEST(ThreadSafeSignalTest, NotifyWithNoSubscribersIsNoOp)
{
  ThreadSafeSignal<int> signal;
  EXPECT_NO_THROW(signal.notify(42));
}

TEST(ThreadSafeSignalTest, BasicSubscribeNotifyAndUnsubscribe)
{
  ThreadSafeSignal<int, std::string> signal;
  std::vector<std::string> log;

  auto first = signal.subscribe([&](int value, const std::string& tag) {
    log.push_back("first:" + tag + ":" + std::to_string(value));
  });
  auto second = signal.subscribe([&](int value, const std::string& tag) {
    log.push_back("second:" + tag + ":" + std::to_string(value));
  });

  signal.notify(1, "a");
  ASSERT_EQ(log.size(), 2U);
  EXPECT_EQ(log[0], "first:a:1");
  EXPECT_EQ(log[1], "second:a:1");

  first.reset();
  log.clear();
  signal.notify(2, "b");
  ASSERT_EQ(log.size(), 1U);
  EXPECT_EQ(log[0], "second:b:2");

  second.reset();
  log.clear();
  signal.notify(3, "c");
  EXPECT_TRUE(log.empty());
}

TEST(ThreadSafeSignalTest, InlineBoundaryAndHeapFallback)
{
  auto run_with_count = [](std::size_t count) {
    ThreadSafeSignal<int> signal;
    std::vector<ThreadSafeSignal<int>::Subscriber> subs;
    subs.reserve(count);
    int total = 0;
    for(std::size_t idx = 0; idx < count; ++idx)
    {
      subs.push_back(signal.subscribe([&](int value) { total += value; }));
    }
    signal.notify(1);
    EXPECT_EQ(total, static_cast<int>(count));
  };

  // Exactly at the inline snapshot capacity (16) and above it (17, 40).
  run_with_count(16);
  run_with_count(17);
  run_with_count(40);

  // Dropping from heap fallback back down to inline capacity shrinks and notifies.
  ThreadSafeSignal<int> signal;
  std::vector<ThreadSafeSignal<int>::Subscriber> subs;
  constexpr std::size_t kInitialCount = 40;
  constexpr std::size_t kRemainingCount = 5;
  subs.reserve(kInitialCount);
  int total = 0;
  for(std::size_t idx = 0; idx < kInitialCount; ++idx)
  {
    subs.push_back(signal.subscribe([&](int value) { total += value; }));
  }
  subs.resize(kRemainingCount);

  signal.notify(1);
  EXPECT_EQ(total, static_cast<int>(kRemainingCount));

  signal.notify(2);
  EXPECT_EQ(total, static_cast<int>(kRemainingCount) * 3);
}

TEST(ThreadSafeSignalTest, ReentrantNotifyAndSelfUnsubscribe)
{
  auto run_reentrant = [](std::size_t extra_subscribers) {
    ThreadSafeSignal<int> signal;
    int first_count = 0;
    int second_count = 0;
    int extra_count = 0;
    ThreadSafeSignal<int>::Subscriber first;
    ThreadSafeSignal<int>::Subscriber second;
    std::vector<ThreadSafeSignal<int>::Subscriber> extras;
    extras.reserve(extra_subscribers);

    first = signal.subscribe([&](int value) {
      ++first_count;
      EXPECT_EQ(value, 1);
      first.reset();
      second = signal.subscribe([&](int inner_value) {
        ++second_count;
        EXPECT_GE(inner_value, 2);
      });
      signal.notify(2);
    });

    for(std::size_t idx = 0; idx < extra_subscribers; ++idx)
    {
      extras.push_back(signal.subscribe([&](int) { ++extra_count; }));
    }

    signal.notify(1);
    EXPECT_EQ(first_count, 1);
    EXPECT_EQ(second_count, 1);
    EXPECT_EQ(extra_count, static_cast<int>(extra_subscribers) * 2);

    signal.notify(3);
    EXPECT_EQ(first_count, 1);
    EXPECT_EQ(second_count, 2);
    EXPECT_EQ(extra_count, static_cast<int>(extra_subscribers) * 3);
  };

  // Both inline fast path and heap fallback path.
  run_reentrant(0);
  run_reentrant(20);
}

TEST(ThreadSafeSignalTest, CallbackDisconnectsLaterSubscriber)
{
  ThreadSafeSignal<> signal;
  int first_count = 0;
  ThreadSafeSignal<>::Subscriber second;

  auto first = signal.subscribe([&] {
    ++first_count;
    second.reset();
  });
  second = signal.subscribe([] { FAIL() << "Disconnected subscriber must not run"; });

  signal.notify();
  EXPECT_EQ(first_count, 1);

  signal.notify();
  EXPECT_EQ(first_count, 2);
}

TEST(ThreadSafeSignalTest, CallbackExceptionLeavesSignalUsable)
{
  ThreadSafeSignal<> signal;
  int valid_count = 0;

  auto throwing = signal.subscribe([] { throw std::runtime_error("boom"); });
  EXPECT_THROW(signal.notify(), std::runtime_error);

  throwing.reset();
  auto valid = signal.subscribe([&] { ++valid_count; });
  EXPECT_NO_THROW(signal.notify());
  EXPECT_EQ(valid_count, 1);
}

TEST(ThreadSafeSignalTest, ConcurrentSubscribeUnsubscribeAndNotify)
{
  ThreadSafeSignal<int> signal;
  std::atomic<int> persistent_count{ 0 };
  std::atomic<int> churn_count{ 0 };

  auto persistent = signal.subscribe(
      [&](int value) { persistent_count.fetch_add(value, std::memory_order_relaxed); });

  constexpr std::size_t kNotifierThreads = 4;
  constexpr int kNotifyIters = 1000;
  constexpr std::size_t kChurnThreads = 2;
  constexpr int kChurnIters = 500;

  std::atomic<bool> done{ false };
  std::vector<std::thread> notifiers;
  std::vector<std::thread> churners;
  notifiers.reserve(kNotifierThreads);
  churners.reserve(kChurnThreads);

  for(std::size_t idx = 0; idx < kNotifierThreads; ++idx)
  {
    notifiers.emplace_back([&] {
      for(int iter = 0; iter < kNotifyIters; ++iter)
      {
        signal.notify(1);
      }
    });
  }

  for(std::size_t idx = 0; idx < kChurnThreads; ++idx)
  {
    churners.emplace_back([&] {
      for(int iter = 0; iter < kChurnIters && !done.load(std::memory_order_relaxed);
          ++iter)
      {
        auto temp = signal.subscribe(
            [&](int value) { churn_count.fetch_add(value, std::memory_order_relaxed); });
        signal.notify(1);
      }
    });
  }

  for(auto& thread : notifiers)
  {
    thread.join();
  }
  done.store(true, std::memory_order_relaxed);
  for(auto& thread : churners)
  {
    thread.join();
  }

  EXPECT_GE(persistent_count.load(), static_cast<int>(kNotifierThreads) * kNotifyIters);
  EXPECT_GE(churn_count.load(), 0);

  const int before = persistent_count.load();
  signal.notify(1);
  EXPECT_EQ(persistent_count.load(), before + 1);
}
