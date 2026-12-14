#pragma once

#include <algorithm>
#include <cstddef>
#include <functional>
#include <memory>
#include <mutex>
#include <new>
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
    const std::scoped_lock lock(mutex_);
    removeExpired();
    subscribers_.emplace_back(subscriber);
    return subscriber;
  }

  void notify(CallableArgs... args)
  {
    // Declared outside the lock scope so weak_ptr refcount decrements happen
    // after mutex_ is released.
    InlineSnapshot inline_snapshot;

    // Copy-construct the heap fallback via IILE: copy-assigning a vector<weak_ptr>
    // triggers a -Wnull-dereference false positive in GCC 15 at -O2 (issue #1288).
    const auto heap_snapshot = [&]() -> std::vector<WeakSubscriber> {
      const std::scoped_lock lock(mutex_);
      if(subscribers_.empty())
      {
        return {};
      }
      if(subscribers_.size() <= kInlineCapacity)
      {
        std::size_t write_idx = 0;
        for(std::size_t read_idx = 0; read_idx < subscribers_.size(); ++read_idx)
        {
          if(!subscribers_[read_idx].expired())
          {
            if(write_idx != read_idx)
            {
              subscribers_[write_idx] = std::move(subscribers_[read_idx]);
            }
            inline_snapshot.emplace_back(subscribers_[write_idx]);
            ++write_idx;
          }
        }
        if(write_idx != subscribers_.size())
        {
          subscribers_.erase(subscribers_.begin() +
                                 static_cast<std::ptrdiff_t>(write_idx),
                             subscribers_.end());
        }
        return {};
      }
      removeExpired();
      if(subscribers_.size() <= kInlineCapacity)
      {
        for(const auto& weak_subscriber : subscribers_)
        {
          inline_snapshot.emplace_back(weak_subscriber);
        }
        return {};
      }
      return subscribers_;
    }();

    const auto invoke = [&](const WeakSubscriber& weak_subscriber) {
      if(auto subscriber = weak_subscriber.lock())
      {
        // Keep the callable alive without keeping its subscription alive.
        // A callback can reset its own handle and recursively notify safely.
        auto callback = subscriber->callback_;
        subscriber.reset();
        (*callback)(args...);
      }
    };

    if(inline_snapshot.size() > 0)
    {
      for(std::size_t idx = 0; idx < inline_snapshot.size(); ++idx)
      {
        invoke(inline_snapshot[idx]);
      }
    }
    else if(!heap_snapshot.empty())
    {
      for(const auto& weak_subscriber : heap_snapshot)
      {
        invoke(weak_subscriber);
      }
    }
  }

private:
  using WeakSubscriber = std::weak_ptr<Subscription>;
  static constexpr std::size_t kInlineCapacity = 16;

  // Uninitialized stack buffer for up to kInlineCapacity weak_ptrs so notify()
  // only constructs and destroys the entries actually copied.
  class InlineSnapshot
  {
  public:
    InlineSnapshot() noexcept = default;
    InlineSnapshot(const InlineSnapshot&) = delete;
    InlineSnapshot& operator=(const InlineSnapshot&) = delete;
    InlineSnapshot(InlineSnapshot&&) = delete;
    InlineSnapshot& operator=(InlineSnapshot&&) = delete;

    ~InlineSnapshot() noexcept
    {
      for(std::size_t idx = 0; idx < count_; ++idx)
      {
        slots_[idx].value.~WeakSubscriber();
      }
    }

    void emplace_back(const WeakSubscriber& sub) noexcept
    {
      new(&slots_[count_].value) WeakSubscriber(sub);
      ++count_;
    }

    [[nodiscard]] std::size_t size() const noexcept
    {
      return count_;
    }

    [[nodiscard]] const WeakSubscriber& operator[](std::size_t idx) const noexcept
    {
      return slots_[idx].value;
    }

  private:
    union Slot
    {
      Slot() noexcept
      {}  // NOLINT(cppcoreguidelines-pro-type-member-init)
      ~Slot() noexcept
      {}
      Slot(const Slot&) = delete;
      Slot& operator=(const Slot&) = delete;
      Slot(Slot&&) = delete;
      Slot& operator=(Slot&&) = delete;

      WeakSubscriber value;
    };

    Slot slots_[kInlineCapacity];
    std::size_t count_ = 0;
  };

  void removeExpired()
  {
    subscribers_.erase(std::remove_if(subscribers_.begin(), subscribers_.end(),
                                      [](const auto& weak_subscriber) {
                                        return weak_subscriber.expired();
                                      }),
                       subscribers_.end());
  }

  std::mutex mutex_;
  std::vector<WeakSubscriber> subscribers_;
};
}  // namespace BT
