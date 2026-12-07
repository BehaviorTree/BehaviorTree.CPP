#include "behaviortree_cpp/utils/thread_safe_signal.h"

#include <atomic>
#include <cstddef>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

using BT::ThreadSafeSignal;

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

TEST(ThreadSafeSignalTest, ReentrantNotifyAndSelfUnsubscribe)
{
  ThreadSafeSignal<int> signal;
  int first_count = 0;
  int second_count = 0;
  ThreadSafeSignal<int>::Subscriber first;
  ThreadSafeSignal<int>::Subscriber second;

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

  signal.notify(1);
  EXPECT_EQ(first_count, 1);
  EXPECT_EQ(second_count, 1);

  signal.notify(3);
  EXPECT_EQ(first_count, 1);
  EXPECT_EQ(second_count, 2);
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

  // Subsequent notification runs cleanly after lazy compaction dropped second.
  signal.notify();
  EXPECT_EQ(first_count, 2);
}

TEST(ThreadSafeSignalTest, AllSubscribersExpiredCompactsAndAllowsResubscribe)
{
  ThreadSafeSignal<int> signal;
  int count = 0;
  constexpr std::size_t kSubscriberCount = 16;
  constexpr int kFreshIncrement = 5;
  {
    std::vector<ThreadSafeSignal<int>::Subscriber> subs;
    subs.reserve(kSubscriberCount);
    for(std::size_t idx = 0; idx < kSubscriberCount; ++idx)
    {
      subs.push_back(signal.subscribe([&](int value) { count += value; }));
    }
    signal.notify(1);
    EXPECT_EQ(count, static_cast<int>(kSubscriberCount));
  }

  // First notify detects expiration and compacts snapshot_ to empty.
  signal.notify(1);
  EXPECT_EQ(count, static_cast<int>(kSubscriberCount));

  // Second notify takes the empty snapshot fast path.
  signal.notify(1);
  EXPECT_EQ(count, static_cast<int>(kSubscriberCount));

  auto fresh = signal.subscribe([&](int value) { count += value; });
  signal.notify(kFreshIncrement);
  EXPECT_EQ(count, static_cast<int>(kSubscriberCount) + kFreshIncrement);
}

TEST(ThreadSafeSignalTest, CompactDoesNotLoseConcurrentSubscription)
{
  ThreadSafeSignal<> signal;
  int live_count = 0;
  int added_count = 0;
  ThreadSafeSignal<>::Subscriber added;

  auto expired = signal.subscribe([] { FAIL() << "Expired subscriber must not run"; });
  auto live = signal.subscribe([&] {
    ++live_count;
    if(added == nullptr)
    {
      // Subscribing while notify() has already observed an expired entry
      // replaces snapshot_. Lazy compaction after the loop must not clobber it.
      added = signal.subscribe([&] { ++added_count; });
    }
  });

  expired.reset();
  signal.notify();
  EXPECT_EQ(live_count, 1);
  EXPECT_EQ(added_count, 0);

  signal.notify();
  EXPECT_EQ(live_count, 2);
  EXPECT_EQ(added_count, 1);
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

  // Verify the signal remains healthy and compacted after concurrent churn.
  const int before = persistent_count.load();
  signal.notify(1);
  EXPECT_EQ(persistent_count.load(), before + 1);
}
