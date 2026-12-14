#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <vector>

namespace BT
{
/** A signal supporting concurrent notification and subscription.
 * Callbacks run outside the subscription lock and may be invoked concurrently.
 * Dropping a subscriber prevents future calls, but does not wait for callbacks
 * already selected for invocation. The owner must synchronize their lifetime
 * with callback targets.
 */
template <typename... CallableArgs>
class ThreadSafeSignal
{
public:
  using CallableFunction = std::function<void(CallableArgs...)>;

  class Subscription
  {
    friend class ThreadSafeSignal;

  public:
    explicit Subscription(CallableFunction func)
      : callback_(std::make_shared<CallableFunction>(std::move(func)))
    {}

  private:
    std::shared_ptr<CallableFunction> callback_;
  };

  using Subscriber = std::shared_ptr<Subscription>;

  [[nodiscard]] Subscriber subscribe(CallableFunction func)
  {
    auto subscriber = std::make_shared<Subscription>(std::move(func));
    const std::scoped_lock lock(mutex_);
    removeExpired();
    subscribers_.emplace_back(subscriber);
    return subscriber;
  }

  void notify(CallableArgs... args)
  {
    constexpr std::size_t kInlineCapacity = 16;
    // Declared outside the lock scope so weak_ptr refcount decrements happen
    // after mutex_ is released.
    std::array<std::weak_ptr<Subscription>, kInlineCapacity> inline_snapshot;
    std::size_t inline_count = 0;

    // Copy-construct the heap fallback via IILE: copy-assigning a vector<weak_ptr>
    // triggers a -Wnull-dereference false positive in GCC 15 at -O2 (issue #1288).
    const auto heap_snapshot = [&]() -> std::vector<std::weak_ptr<Subscription>> {
      const std::scoped_lock lock(mutex_);
      removeExpired();
      if(subscribers_.size() <= kInlineCapacity)
      {
        inline_count = subscribers_.size();
        for(std::size_t idx = 0; idx < inline_count; ++idx)
        {
          inline_snapshot[idx] = subscribers_[idx];
        }
        return {};
      }
      return subscribers_;
    }();

    const auto invoke = [&](const std::weak_ptr<Subscription>& weak_subscriber) {
      if(auto subscriber = weak_subscriber.lock())
      {
        // Keep the callable alive without keeping its subscription alive.
        // A callback can reset its own handle and recursively notify safely.
        auto callback = subscriber->callback_;
        subscriber.reset();
        (*callback)(args...);
      }
    };

    if(inline_count > 0)
    {
      for(std::size_t idx = 0; idx < inline_count; ++idx)
      {
        invoke(inline_snapshot[idx]);
      }
    }
    else
    {
      for(const auto& weak_subscriber : heap_snapshot)
      {
        invoke(weak_subscriber);
      }
    }
  }

private:
  void removeExpired()
  {
    subscribers_.erase(std::remove_if(subscribers_.begin(), subscribers_.end(),
                                      [](const auto& weak_subscriber) {
                                        return weak_subscriber.expired();
                                      }),
                       subscribers_.end());
  }

  std::mutex mutex_;
  std::vector<std::weak_ptr<Subscription>> subscribers_;
};
}  // namespace BT
