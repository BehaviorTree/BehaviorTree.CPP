#include "behaviortree_cpp/bt_factory.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include <gtest/gtest.h>

namespace BT::test
{

struct Tracker
{
  void onStart(const std::string& name)
  {
    if(running.load() > 0)
    {
      started_while_running++;
    }
    {
      std::lock_guard<std::mutex> lock(mutex_);
      events_.push_back(name + ":start");
    }
    const int now = ++running;
    int previous = max_running.load();
    while(now > previous && !max_running.compare_exchange_weak(previous, now))
    {
    }
  }

  void onHalted(const std::string& name)
  {
    {
      std::lock_guard<std::mutex> lock(mutex_);
      events_.push_back(name + ":halted");
    }
    running--;
  }

  /// A node that returns SUCCESS or FAILURE is reset, not halted.
  void onCompleted()
  {
    running--;
  }

  bool hasEvent(const std::string& event) const
  {
    std::lock_guard<std::mutex> lock(mutex_);
    return std::find(events_.begin(), events_.end(), event) != events_.end();
  }

  [[nodiscard]] size_t indexOf(const std::string& event, size_t occurrence = 0) const
  {
    std::lock_guard<std::mutex> lock(mutex_);
    auto it = events_.begin();
    while(true)
    {
      it = std::find(it, events_.end(), event);
      if(it == events_.end() || occurrence-- == 0)
      {
        return it == events_.end() ? events_.size() :
                                     size_t(std::distance(events_.begin(), it));
      }
      ++it;
    }
  }

  [[nodiscard]] size_t count(const std::string& event) const
  {
    std::lock_guard<std::mutex> lock(mutex_);
    return size_t(std::count(events_.begin(), events_.end(), event));
  }

  [[nodiscard]] std::string dump() const
  {
    std::lock_guard<std::mutex> lock(mutex_);
    std::string out;
    for(const auto& e : events_)
    {
      out += e + " ";
    }
    return out;
  }

  std::atomic<int> running{ 0 };
  std::atomic<int> max_running{ 0 };
  std::atomic<int> started_while_running{ 0 };

private:
  mutable std::mutex mutex_;
  std::vector<std::string> events_;
};

class ForeverAction : public BT::StatefulActionNode
{
public:
  ForeverAction(const std::string& name, const BT::NodeConfig& config, Tracker* tracker)
    : BT::StatefulActionNode(name, config), tracker_(tracker)
  {}

  static BT::PortsList providedPorts()
  {
    return {};
  }

  NodeStatus onStart() override
  {
    tracker_->onStart(name());
    return NodeStatus::RUNNING;
  }

  NodeStatus onRunning() override
  {
    return NodeStatus::RUNNING;
  }

  void onHalted() override
  {
    tracker_->onHalted(name());
  }

private:
  Tracker* tracker_;
};

/// Runs for one tick, then reports SUCCESS, so the branch above it completes.
class FinishingAction : public BT::StatefulActionNode
{
public:
  FinishingAction(const std::string& name, const BT::NodeConfig& config, Tracker* tracker)
    : BT::StatefulActionNode(name, config), tracker_(tracker)
  {}

  static BT::PortsList providedPorts()
  {
    return {};
  }

  NodeStatus onStart() override
  {
    tracker_->onStart(name());
    return NodeStatus::RUNNING;
  }

  NodeStatus onRunning() override
  {
    tracker_->onCompleted();
    return NodeStatus::SUCCESS;
  }

  void onHalted() override
  {
    tracker_->onHalted(name());
  }

private:
  Tracker* tracker_;
};

class ForeverThreadedAction : public BT::ThreadedAction
{
public:
  ForeverThreadedAction(const std::string& name, const BT::NodeConfig& config,
                        Tracker* tracker)
    : BT::ThreadedAction(name, config), tracker_(tracker)
  {}

  static BT::PortsList providedPorts()
  {
    return {};
  }

protected:
  NodeStatus tick() override
  {
    tracker_->onStart(name());
    while(!isHaltRequested())
    {
      std::this_thread::sleep_for(std::chrono::milliseconds(2));
    }
    tracker_->onHalted(name());
    return NodeStatus::FAILURE;
  }

private:
  Tracker* tracker_;
};

class FlagCondition : public BT::ConditionNode
{
public:
  FlagCondition(const std::string& name, const BT::NodeConfig& config, std::string key)
    : BT::ConditionNode(name, config), key_(std::move(key))
  {}

  static BT::PortsList providedPorts()
  {
    return {};
  }

  NodeStatus tick() override
  {
    return config().blackboard->get<bool>(key_) ? NodeStatus::SUCCESS :
                                                  NodeStatus::FAILURE;
  }

private:
  std::string key_;
};

namespace
{
void registerNodes(BehaviorTreeFactory& factory, Tracker& tracker)
{
  factory.registerNodeType<FlagCondition>("BatteryOk", "battery_ok");
  factory.registerBuilder<ForeverAction>(
      "Forever", [&tracker](const std::string& name, const NodeConfig& config) {
        return std::make_unique<ForeverAction>(name, config, &tracker);
      });
  factory.registerBuilder<ForeverThreadedAction>(
      "ForeverThreaded", [&tracker](const std::string& name, const NodeConfig& config) {
        return std::make_unique<ForeverThreadedAction>(name, config, &tracker);
      });
  factory.registerBuilder<FinishingAction>(
      "Finishing", [&tracker](const std::string& name, const NodeConfig& config) {
        return std::make_unique<FinishingAction>(name, config, &tracker);
      });
}

template <typename Predicate>
bool waitFor(Predicate predicate)
{
  for(int i = 0; i < 200; i++)
  {
    if(predicate())
    {
      return true;
    }
    std::this_thread::sleep_for(std::chrono::milliseconds(5));
  }
  return predicate();
}
}  // namespace

TEST(Preempt, plainFallbackStopsTheOldBranchBeforeStartingTheNewOne)
{
  static const char* xml_text = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="Main">
      <ReactiveSequence>
        <Fallback>
          <BatteryOk/>
          <Preempt>
            <Forever name="GotoCharging"/>
          </Preempt>
        </Fallback>
        <Forever name="GotoKitchen"/>
      </ReactiveSequence>
    </BehaviorTree>
  </root>
  )";

  BehaviorTreeFactory factory;
  Tracker tracker;
  registerNodes(factory, tracker);
  auto tree = factory.createTreeFromText(xml_text);

  auto bb = tree.subtrees.front()->blackboard;
  bb->set("battery_ok", true);

  EXPECT_EQ(tree.tickExactlyOnce(), NodeStatus::RUNNING);
  ASSERT_TRUE(tracker.hasEvent("GotoKitchen:start")) << tracker.dump();
  EXPECT_EQ(tracker.running.load(), 1);

  bb->set("battery_ok", false);
  EXPECT_EQ(tree.tickExactlyOnce(), NodeStatus::RUNNING);

  EXPECT_EQ(tracker.started_while_running.load(), 0) << tracker.dump();
  EXPECT_LT(tracker.indexOf("GotoKitchen:halted"), tracker.indexOf("GotoCharging:start"))
      << tracker.dump();
  EXPECT_EQ(tracker.max_running.load(), 1);
  EXPECT_EQ(tracker.running.load(), 1);
}

TEST(Preempt, reactiveFallbackStopsTheOldBranchBeforeStartingTheNewOne)
{
  static const char* xml_text = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="Main">
      <ReactiveSequence>
        <ReactiveFallback>
          <BatteryOk/>
          <Preempt>
            <Forever name="GotoCharging"/>
          </Preempt>
        </ReactiveFallback>
        <Forever name="GotoKitchen"/>
      </ReactiveSequence>
    </BehaviorTree>
  </root>
  )";

  BehaviorTreeFactory factory;
  Tracker tracker;
  registerNodes(factory, tracker);
  auto tree = factory.createTreeFromText(xml_text);

  auto bb = tree.subtrees.front()->blackboard;
  bb->set("battery_ok", true);

  EXPECT_EQ(tree.tickExactlyOnce(), NodeStatus::RUNNING);
  ASSERT_TRUE(tracker.hasEvent("GotoKitchen:start")) << tracker.dump();

  bb->set("battery_ok", false);
  EXPECT_EQ(tree.tickExactlyOnce(), NodeStatus::RUNNING);

  EXPECT_EQ(tracker.started_while_running.load(), 0) << tracker.dump();
  EXPECT_LT(tracker.indexOf("GotoKitchen:halted"), tracker.indexOf("GotoCharging:start"))
      << tracker.dump();
  EXPECT_EQ(tracker.count("GotoKitchen:halted"), 1) << tracker.dump();
}

TEST(Preempt, actionInsideSubTree)
{
  static const char* xml_text = R"(
  <root BTCPP_format="4" main_tree_to_execute="Main">
    <BehaviorTree ID="Main">
      <ReactiveSequence>
        <ReactiveFallback>
          <BatteryOk/>
          <SubTree ID="Charge"/>
        </ReactiveFallback>
        <Forever name="GotoKitchen"/>
      </ReactiveSequence>
    </BehaviorTree>

    <BehaviorTree ID="Charge">
      <Preempt>
        <Forever name="GotoCharging"/>
      </Preempt>
    </BehaviorTree>
  </root>
  )";

  BehaviorTreeFactory factory;
  Tracker tracker;
  registerNodes(factory, tracker);
  auto tree = factory.createTreeFromText(xml_text);

  auto bb = tree.subtrees.front()->blackboard;
  bb->set("battery_ok", true);

  EXPECT_EQ(tree.tickExactlyOnce(), NodeStatus::RUNNING);
  ASSERT_TRUE(tracker.hasEvent("GotoKitchen:start")) << tracker.dump();

  bb->set("battery_ok", false);
  EXPECT_EQ(tree.tickExactlyOnce(), NodeStatus::RUNNING);

  EXPECT_EQ(tracker.started_while_running.load(), 0) << tracker.dump();
  EXPECT_LT(tracker.indexOf("GotoKitchen:halted"), tracker.indexOf("GotoCharging:start"))
      << tracker.dump();
}

TEST(Preempt, threadedAction)
{
  static const char* xml_text = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="Main">
      <ReactiveSequence>
        <ReactiveFallback>
          <BatteryOk/>
          <Preempt>
            <ForeverThreaded name="GotoCharging"/>
          </Preempt>
        </ReactiveFallback>
        <ForeverThreaded name="GotoKitchen"/>
      </ReactiveSequence>
    </BehaviorTree>
  </root>
  )";

  BehaviorTreeFactory factory;
  Tracker tracker;
  registerNodes(factory, tracker);
  auto tree = factory.createTreeFromText(xml_text);

  auto bb = tree.subtrees.front()->blackboard;
  bb->set("battery_ok", true);

  EXPECT_EQ(tree.tickExactlyOnce(), NodeStatus::RUNNING);
  ASSERT_TRUE(waitFor([&] { return tracker.hasEvent("GotoKitchen:start"); }))
      << tracker.dump();

  bb->set("battery_ok", false);
  EXPECT_EQ(tree.tickExactlyOnce(), NodeStatus::RUNNING);
  ASSERT_TRUE(waitFor([&] { return tracker.hasEvent("GotoCharging:start"); }))
      << tracker.dump();

  EXPECT_EQ(tracker.started_while_running.load(), 0) << tracker.dump();
  EXPECT_LT(tracker.indexOf("GotoKitchen:halted"), tracker.indexOf("GotoCharging:start"))
      << tracker.dump();
}

TEST(Preempt, parallelInsideTheNewBranchKeepsItsChildrenRunning)
{
  static const char* xml_text = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="Main">
      <ReactiveSequence>
        <ReactiveFallback>
          <BatteryOk/>
          <Preempt>
            <Parallel success_count="2" failure_count="2">
              <Forever name="GotoCharging"/>
              <Forever name="OpenDoor"/>
            </Parallel>
          </Preempt>
        </ReactiveFallback>
        <Forever name="GotoKitchen"/>
      </ReactiveSequence>
    </BehaviorTree>
  </root>
  )";

  BehaviorTreeFactory factory;
  Tracker tracker;
  registerNodes(factory, tracker);
  auto tree = factory.createTreeFromText(xml_text);

  auto bb = tree.subtrees.front()->blackboard;
  bb->set("battery_ok", true);

  EXPECT_EQ(tree.tickExactlyOnce(), NodeStatus::RUNNING);
  ASSERT_TRUE(tracker.hasEvent("GotoKitchen:start")) << tracker.dump();

  bb->set("battery_ok", false);
  EXPECT_EQ(tree.tickExactlyOnce(), NodeStatus::RUNNING);

  EXPECT_LT(tracker.indexOf("GotoKitchen:halted"), tracker.indexOf("GotoCharging:start"))
      << tracker.dump();
  EXPECT_LT(tracker.indexOf("GotoKitchen:halted"), tracker.indexOf("OpenDoor:start"))
      << tracker.dump();
  EXPECT_EQ(tracker.running.load(), 2) << tracker.dump();
  EXPECT_FALSE(tracker.hasEvent("GotoCharging:halted")) << tracker.dump();
  EXPECT_FALSE(tracker.hasEvent("OpenDoor:halted")) << tracker.dump();
}

// The preemption has to work again after the branch that preempted has completed:
// 1. battery low: charging starts, kitchen is halted;
// 2. charging completes, battery is OK, so the kitchen runs again;
// 3. battery low once more: the kitchen must be halted before charging restarts.
namespace
{
void runThreePhases(const std::string& fallback_tag)
{
  const std::string xml_text = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="Main">
      <ReactiveSequence>
        <FALLBACK_TAG>
          <BatteryOk/>
          <Preempt>
            <Finishing name="GotoCharging"/>
          </Preempt>
        </FALLBACK_TAG>
        <Forever name="GotoKitchen"/>
      </ReactiveSequence>
    </BehaviorTree>
  </root>
  )";

  BehaviorTreeFactory factory;
  Tracker tracker;
  registerNodes(factory, tracker);

  std::string xml = xml_text;
  const std::string tag = "FALLBACK_TAG";
  for(auto pos = xml.find(tag); pos != std::string::npos; pos = xml.find(tag, pos + 1))
  {
    xml.replace(pos, tag.size(), fallback_tag);
  }
  auto tree = factory.createTreeFromText(xml);

  auto bb = tree.subtrees.front()->blackboard;
  bb->set("battery_ok", true);

  // phase 1: the kitchen is running, then the battery goes low
  EXPECT_EQ(tree.tickExactlyOnce(), NodeStatus::RUNNING);
  ASSERT_TRUE(tracker.hasEvent("GotoKitchen:start")) << tracker.dump();

  bb->set("battery_ok", false);
  EXPECT_EQ(tree.tickExactlyOnce(), NodeStatus::RUNNING);
  ASSERT_TRUE(tracker.hasEvent("GotoCharging:start")) << tracker.dump();

  // phase 2: charging completes, the battery check passes again, kitchen restarts
  for(int i = 0; i < 4 && tracker.count("GotoKitchen:start") < 2; i++)
  {
    EXPECT_EQ(tree.tickExactlyOnce(), NodeStatus::RUNNING) << tracker.dump();
  }
  ASSERT_EQ(tracker.count("GotoKitchen:start"), 2) << tracker.dump();
  EXPECT_EQ(tracker.running.load(), 1) << tracker.dump();

  // phase 3: low again, and the second preemption has to halt the kitchen first
  bb->set("battery_ok", false);
  EXPECT_EQ(tree.tickExactlyOnce(), NodeStatus::RUNNING);

  EXPECT_EQ(tracker.started_while_running.load(), 0) << tracker.dump();
  EXPECT_LT(tracker.indexOf("GotoKitchen:halted", 1),
            tracker.indexOf("GotoCharging:start", 1))
      << tracker.dump();
  EXPECT_EQ(tracker.max_running.load(), 1) << tracker.dump();
}
}  // namespace

TEST(Preempt, preemptsAgainWithReactiveFallback)
{
  runThreePhases("ReactiveFallback");
}

TEST(Preempt, preemptsAgainWithPlainFallback)
{
  runThreePhases("Fallback");
}

// A branch that already completed leaves nothing for the reactive ancestor to
// remember: RS[Fallback[Cond, Preempt[A]], B] must still halt B before A restarts.
TEST(Preempt, siblingThatCompletedIsStillPreempted)
{
  static const char* xml_text = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="Main">
      <ReactiveSequence>
        <Fallback>
          <BatteryOk/>
          <Preempt>
            <Finishing name="GotoCharging"/>
          </Preempt>
        </Fallback>
        <Forever name="GotoKitchen"/>
      </ReactiveSequence>
    </BehaviorTree>
  </root>
  )";

  BehaviorTreeFactory factory;
  Tracker tracker;
  registerNodes(factory, tracker);
  auto tree = factory.createTreeFromText(xml_text);

  auto bb = tree.subtrees.front()->blackboard;
  bb->set("battery_ok", true);

  EXPECT_EQ(tree.tickExactlyOnce(), NodeStatus::RUNNING);
  ASSERT_EQ(tracker.count("GotoKitchen:start"), 1) << tracker.dump();

  bb->set("battery_ok", false);
  EXPECT_EQ(tree.tickExactlyOnce(), NodeStatus::RUNNING);
  ASSERT_EQ(tracker.count("GotoCharging:start"), 1) << tracker.dump();

  // charging finished, the fallback fails again, the kitchen is back in charge
  for(int i = 0; i < 4 && tracker.count("GotoKitchen:start") < 2; i++)
  {
    EXPECT_EQ(tree.tickExactlyOnce(), NodeStatus::RUNNING) << tracker.dump();
  }
  ASSERT_EQ(tracker.count("GotoKitchen:start"), 2) << tracker.dump();

  bb->set("battery_ok", false);
  EXPECT_EQ(tree.tickExactlyOnce(), NodeStatus::RUNNING);

  EXPECT_EQ(tracker.started_while_running.load(), 0) << tracker.dump();
  EXPECT_LT(tracker.indexOf("GotoKitchen:halted", 1),
            tracker.indexOf("GotoCharging:start", 1))
      << tracker.dump();
}

TEST(Preempt, enableExceptionIsNotBypassedWhenNothingIsHalted)
{
  struct ReactiveExceptionGuard
  {
    ReactiveExceptionGuard()
    {
      ReactiveSequence::EnableException(true);
      ReactiveFallback::EnableException(true);
    }
    ReactiveExceptionGuard(const ReactiveExceptionGuard&) = delete;
    ReactiveExceptionGuard& operator=(const ReactiveExceptionGuard&) = delete;
    ReactiveExceptionGuard(ReactiveExceptionGuard&&) = delete;
    ReactiveExceptionGuard& operator=(ReactiveExceptionGuard&&) = delete;
    ~ReactiveExceptionGuard()
    {
      ReactiveSequence::EnableException(false);
      ReactiveFallback::EnableException(false);
    }
  } guard;

  static const char* xml_text = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="Main">
      <ReactiveSequence>
        <Finishing name="First"/>
        <Preempt>
          <Forever name="Second"/>
        </Preempt>
      </ReactiveSequence>
    </BehaviorTree>
  </root>
  )";

  Tracker tracker;
  BehaviorTreeFactory factory;
  registerNodes(factory, tracker);

  auto tree = factory.createTreeFromText(xml_text);

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_THROW(tree.tickOnce(), NodeExecutionError);
}

TEST(Preempt, parallelAbovePreemptStopsTheWalk)
{
  {
    static const char* xml_text = R"(
    <root BTCPP_format="4">
      <BehaviorTree ID="Main">
        <ReactiveSequence>
          <Fallback>
            <BatteryOk/>
            <Parallel success_count="2" failure_count="1">
              <Preempt>
                <Forever name="InParallel"/>
              </Preempt>
              <Forever name="ParallelPeer"/>
            </Parallel>
          </Fallback>
          <Forever name="OuterSibling"/>
        </ReactiveSequence>
      </BehaviorTree>
    </root>
    )";

    Tracker tracker;
    BehaviorTreeFactory factory;
    registerNodes(factory, tracker);

    auto tree = factory.createTreeFromText(xml_text);
    tree.rootBlackboard()->set("battery_ok", true);

    EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
    EXPECT_TRUE(tracker.hasEvent("OuterSibling:start")) << tracker.dump();

    tree.rootBlackboard()->set("battery_ok", false);
    EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);

    EXPECT_LT(tracker.indexOf("InParallel:start"), tracker.indexOf("OuterSibling:halted"))
        << tracker.dump();
  }

  {
    static const char* xml_text = R"(
    <root BTCPP_format="4">
      <BehaviorTree ID="Main">
        <ReactiveSequence>
          <Fallback>
            <BatteryOk/>
            <ParallelAll max_failures="1">
              <Preempt>
                <Forever name="InParallelAll"/>
              </Preempt>
              <Forever name="ParallelPeer"/>
            </ParallelAll>
          </Fallback>
          <Forever name="OuterSibling"/>
        </ReactiveSequence>
      </BehaviorTree>
    </root>
    )";

    Tracker tracker;
    BehaviorTreeFactory factory;
    registerNodes(factory, tracker);

    auto tree = factory.createTreeFromText(xml_text);
    tree.rootBlackboard()->set("battery_ok", true);

    EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
    EXPECT_TRUE(tracker.hasEvent("OuterSibling:start")) << tracker.dump();

    tree.rootBlackboard()->set("battery_ok", false);
    EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);

    EXPECT_LT(tracker.indexOf("InParallelAll:start"),
              tracker.indexOf("OuterSibling:halted"))
        << tracker.dump();
  }
}

TEST(Preempt, skipIfOnPreemptDoesNotHaltRunningSibling)
{
  static const char* xml_text = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="Main">
      <ReactiveSequence>
        <Preempt _skipIf="skip_preempt">
          <Forever name="GuardedBranch"/>
        </Preempt>
        <Forever name="NormalBranch"/>
      </ReactiveSequence>
    </BehaviorTree>
  </root>
  )";

  Tracker tracker;
  BehaviorTreeFactory factory;
  registerNodes(factory, tracker);

  auto tree = factory.createTreeFromText(xml_text);
  tree.rootBlackboard()->set("skip_preempt", true);

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_EQ(tracker.count("NormalBranch:start"), 1u) << tracker.dump();
  EXPECT_EQ(tracker.count("NormalBranch:halted"), 0u) << tracker.dump();

  tree.rootBlackboard()->set("skip_preempt", false);
  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);

  EXPECT_EQ(tracker.started_while_running.load(), 0) << tracker.dump();
  EXPECT_LT(tracker.indexOf("NormalBranch:halted"), tracker.indexOf("GuardedBranch:start"))
      << tracker.dump();
}

TEST(Preempt, finallyInPreemptedBranchFinishesCleanupBeforeNewActionStarts)
{
  static const char* xml_text = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="Main">
      <ReactiveSequence>
        <Fallback>
          <BatteryOk/>
          <Preempt>
            <Forever name="GotoCharging"/>
          </Preempt>
        </Fallback>
        <Finally>
          <Forever name="Work"/>
          <CleanupAction/>
        </Finally>
      </ReactiveSequence>
    </BehaviorTree>
  </root>
  )";

  Tracker tracker;
  BehaviorTreeFactory factory;
  registerNodes(factory, tracker);
  factory.registerSimpleAction("CleanupAction", [&tracker](TreeNode&) {
    tracker.onStart("Cleanup");
    tracker.onCompleted();
    return NodeStatus::SUCCESS;
  });

  auto tree = factory.createTreeFromText(xml_text);
  tree.rootBlackboard()->set("battery_ok", true);

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_TRUE(tracker.hasEvent("Work:start")) << tracker.dump();

  tree.rootBlackboard()->set("battery_ok", false);
  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);

  EXPECT_EQ(tracker.started_while_running.load(), 0) << tracker.dump();
  EXPECT_LT(tracker.indexOf("Work:halted"), tracker.indexOf("Cleanup:start"))
      << tracker.dump();
  EXPECT_LT(tracker.indexOf("Cleanup:start"), tracker.indexOf("GotoCharging:start"))
      << tracker.dump();
}

TEST(Preempt, nullChildInAddChildAndSetChildDoesNotCrash)
{
  SequenceNode seq("seq");
  seq.addChild(nullptr);

  InverterNode inv("inv");
  inv.setChild(nullptr);
  EXPECT_EQ(inv.child(), nullptr);
}

}  // namespace BT::test
