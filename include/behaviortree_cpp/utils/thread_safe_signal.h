#pragma once

#include <algorithm>
#include <functional>
#include <memory>
#include <mutex>
#include <utility>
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
    // Destroy the replaced snapshot outside mutex_ to avoid heap frees and
    // weak_ptr control-block updates under the lock.
    std::shared_ptr<const SubscriberList> old_snapshot;
    {
      const std::scoped_lock lock(mutex_);
      removeExpired();
      subscribers_.emplace_back(subscriber);
      auto new_snapshot = std::make_shared<const SubscriberList>(subscribers_);
      old_snapshot = std::move(snapshot_);
      snapshot_ = std::move(new_snapshot);
    }
    return subscriber;
  }

  void notify(CallableArgs... args)
  {
    std::shared_ptr<const SubscriberList> snapshot;
    {
      const std::scoped_lock lock(mutex_);
      snapshot = snapshot_;
    }
    if(snapshot == nullptr)
    {
      return;
    }

    bool has_expired = false;
    for(const auto& weak_subscriber : *snapshot)
    {
      if(auto subscriber = weak_subscriber.lock())
      {
        // Keep the callable alive without keeping its subscription alive.
        // A callback can reset its own handle and recursively notify safely.
        auto callback = subscriber->callback_;
        subscriber.reset();
        (*callback)(args...);
      }
      else
      {
        has_expired = true;
      }
    }

    if(has_expired)
    {
      compact(snapshot);
    }
  }

private:
  using SubscriberList = std::vector<std::weak_ptr<Subscription>>;

  void removeExpired()
  {
    subscribers_.erase(std::remove_if(subscribers_.begin(), subscribers_.end(),
                                      [](const auto& weak_subscriber) {
                                        return weak_subscriber.expired();
                                      }),
                       subscribers_.end());
  }

  void compact(const std::shared_ptr<const SubscriberList>& observed_snapshot)
  {
    std::shared_ptr<const SubscriberList> old_snapshot;
    {
      const std::scoped_lock lock(mutex_);
      if(snapshot_ != observed_snapshot)
      {
        // Another thread already replaced snapshot_ (via subscribe or compact).
        return;
      }
      removeExpired();
      auto new_snapshot = subscribers_.empty() ?
                              std::shared_ptr<const SubscriberList>{} :
                              std::make_shared<const SubscriberList>(subscribers_);
      old_snapshot = std::move(snapshot_);
      snapshot_ = std::move(new_snapshot);
    }
  }

  std::mutex mutex_;
  SubscriberList subscribers_;
  // Must remain the last member: Blackboard::Entry::update_signal is allocated
  // inside the library, so keeping mutex_ and subscribers_ at their 4.11.0
  // offsets preserves ABI for callers with an older inlined notify().
  std::shared_ptr<const SubscriberList> snapshot_;
};
}  // namespace BT
