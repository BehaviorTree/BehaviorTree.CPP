/* Copyright (C) 2018-2019 Davide Faconti, Eurecat - All Rights Reserved
*
*   Permission is hereby granted, free of charge, to any person obtaining a copy of this software and associated documentation files (the "Software"),
*   to deal in the Software without restriction, including without limitation the rights to use, copy, modify, merge, publish, distribute, sublicense,
*   and/or sell copies of the Software, and to permit persons to whom the Software is furnished to do so, subject to the following conditions:
*   The above copyright notice and this permission notice shall be included in all copies or substantial portions of the Software.
*
*   THE SOFTWARE IS PROVIDED "AS IS", WITHOUT WARRANTY OF ANY KIND, EXPRESS OR IMPLIED, INCLUDING BUT NOT LIMITED TO THE WARRANTIES OF MERCHANTABILITY,
*   FITNESS FOR A PARTICULAR PURPOSE AND NONINFRINGEMENT. IN NO EVENT SHALL THE AUTHORS OR COPYRIGHT HOLDERS BE LIABLE FOR ANY CLAIM, DAMAGES OR OTHER LIABILITY,
*   WHETHER IN AN ACTION OF CONTRACT, TORT OR OTHERWISE, ARISING FROM, OUT OF OR IN CONNECTION WITH THE SOFTWARE OR THE USE OR OTHER DEALINGS IN THE SOFTWARE.
*/

#include "action_test_node.h"
#include "test_helper.hpp"

#include "behaviortree_cpp/bt_factory.h"

#include <atomic>
#include <thread>

#include <gtest/gtest.h>

using BT::NodeStatus;
using std::chrono::milliseconds;

// Timing constants - need generous margins for Windows timer resolution (~15.6ms)
constexpr int DEADLINE_MS = 100;  // Timeout threshold
constexpr auto ACTION_LONG_MS =
    milliseconds(150);  // Action longer than deadline (will timeout)
constexpr auto ACTION_SHORT_MS =
    milliseconds(30);  // Action shorter than deadline (will succeed)

struct DeadlineTest : testing::Test
{
  BT::TimeoutNode root;
  BT::AsyncActionTest action;

  DeadlineTest() : root("deadline", DEADLINE_MS), action("action", ACTION_LONG_MS)
  {
    root.setChild(&action);
  }
  ~DeadlineTest() override = default;
  DeadlineTest(const DeadlineTest&) = delete;
  DeadlineTest& operator=(const DeadlineTest&) = delete;
  DeadlineTest(DeadlineTest&&) = delete;
  DeadlineTest& operator=(DeadlineTest&&) = delete;
};

struct RepeatTest : testing::Test
{
  BT::RepeatNode root;
  BT::SyncActionTest action;

  RepeatTest() : root("repeat", 3), action("action")
  {
    root.setChild(&action);
  }
  ~RepeatTest() override = default;
  RepeatTest(const RepeatTest&) = delete;
  RepeatTest& operator=(const RepeatTest&) = delete;
  RepeatTest(RepeatTest&&) = delete;
  RepeatTest& operator=(RepeatTest&&) = delete;
};

struct RepeatTestAsync : testing::Test
{
  BT::RepeatNode root;
  BT::AsyncActionTest action;

  RepeatTestAsync() : root("repeat", 3), action("action", milliseconds(20))
  {
    root.setChild(&action);
  }
  ~RepeatTestAsync() override = default;
  RepeatTestAsync(const RepeatTestAsync&) = delete;
  RepeatTestAsync& operator=(const RepeatTestAsync&) = delete;
  RepeatTestAsync(RepeatTestAsync&&) = delete;
  RepeatTestAsync& operator=(RepeatTestAsync&&) = delete;
};

struct RetryTest : testing::Test
{
  BT::RetryNode root;
  BT::SyncActionTest action;

  RetryTest() : root("retry", 3), action("action")
  {
    root.setChild(&action);
  }
  ~RetryTest() override = default;
  RetryTest(const RetryTest&) = delete;
  RetryTest& operator=(const RetryTest&) = delete;
  RetryTest(RetryTest&&) = delete;
  RetryTest& operator=(RetryTest&&) = delete;
};

struct TimeoutAndRetry : testing::Test
{
  BT::RetryNode retry;
  BT::TimeoutNode timeout_root;
  BT::SyncActionTest action;

  TimeoutAndRetry() : retry("retry", 1000), timeout_root("deadline", 9), action("action")
  {
    timeout_root.setChild(&retry);
    retry.setChild(&action);
  }
};

/****************TESTS START HERE***************************/

TEST_F(DeadlineTest, DeadlineTriggeredTest)
{
  BT::NodeStatus state = root.executeTick();
  // Action takes longer than deadline, so it should timeout

  ASSERT_EQ(NodeStatus::RUNNING, action.status());
  ASSERT_EQ(NodeStatus::RUNNING, state);

  std::this_thread::sleep_for(ACTION_LONG_MS + milliseconds(20));
  state = root.executeTick();
  ASSERT_EQ(NodeStatus::FAILURE, state);
  ASSERT_EQ(NodeStatus::IDLE, action.status());
}

TEST_F(DeadlineTest, DeadlineNotTriggeredTest)
{
  action.setTime(ACTION_SHORT_MS);
  // Action shorter than deadline, should succeed

  BT::NodeStatus state = root.executeTick();

  ASSERT_EQ(NodeStatus::RUNNING, action.status());
  ASSERT_EQ(NodeStatus::RUNNING, state);

  std::this_thread::sleep_for(ACTION_SHORT_MS + milliseconds(20));
  state = root.executeTick();
  ASSERT_EQ(NodeStatus::IDLE, action.status());
  ASSERT_EQ(NodeStatus::SUCCESS, state);
}

TEST_F(RetryTest, RetryTestA)
{
  action.setExpectedResult(NodeStatus::FAILURE);

  root.executeTick();
  ASSERT_EQ(NodeStatus::FAILURE, root.status());
  ASSERT_EQ(3, action.tickCount());

  action.setExpectedResult(NodeStatus::SUCCESS);
  action.resetTicks();

  root.executeTick();
  ASSERT_EQ(NodeStatus::SUCCESS, root.status());
  ASSERT_EQ(1, action.tickCount());
}

TEST_F(RepeatTestAsync, RepeatTestAsync)
{
  action.setExpectedResult(NodeStatus::SUCCESS);

  auto res = root.executeTick();

  while(res == NodeStatus::RUNNING)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    res = root.executeTick();
  }

  ASSERT_EQ(NodeStatus::SUCCESS, root.status());
  ASSERT_EQ(3, action.successCount());
  ASSERT_EQ(0, action.failureCount());

  //-------------------
  action.setExpectedResult(NodeStatus::FAILURE);
  action.resetCounters();

  res = root.executeTick();
  while(res == NodeStatus::RUNNING)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(20));
    res = root.executeTick();
  }

  ASSERT_EQ(NodeStatus::FAILURE, root.status());
  ASSERT_EQ(0, action.successCount());
  ASSERT_EQ(1, action.failureCount());
}

TEST_F(RepeatTest, RepeatTestA)
{
  action.setExpectedResult(NodeStatus::FAILURE);

  root.executeTick();
  ASSERT_EQ(NodeStatus::FAILURE, root.status());
  ASSERT_EQ(1, action.tickCount());

  //-------------------
  action.resetTicks();
  action.setExpectedResult(NodeStatus::SUCCESS);

  root.executeTick();
  ASSERT_EQ(NodeStatus::SUCCESS, root.status());
  ASSERT_EQ(3, action.tickCount());
}

// https://github.com/BehaviorTree/BehaviorTree.CPP/issues/57
TEST_F(TimeoutAndRetry, Issue57)
{
  action.setExpectedResult(NodeStatus::FAILURE);

  auto t1 = std::chrono::high_resolution_clock::now();

  while(std::chrono::high_resolution_clock::now() < t1 + std::chrono::seconds(2))
  {
    ASSERT_NE(timeout_root.executeTick(), BT::NodeStatus::IDLE);
    std::this_thread::sleep_for(std::chrono::microseconds(50));
  }
}

TEST(Decorator, RunOnce)
{
  BT::BehaviorTreeFactory factory;
  std::array<int, 2> counters{};
  RegisterTestTick(factory, "Test", counters);

  const std::string xml_text = R"(
    <root BTCPP_format="4" >
       <BehaviorTree>
          <Sequence>
            <RunOnce> <TestA/> </RunOnce>
            <TestB/>
          </Sequence>
       </BehaviorTree>
    </root>)";

  auto tree = factory.createTreeFromText(xml_text);

  for(int i = 0; i < 5; i++)
  {
    NodeStatus status = tree.tickWhileRunning();
    ASSERT_EQ(status, NodeStatus::SUCCESS);
  }
  // counters[0] contains the number of times TestA was ticked
  ASSERT_EQ(counters[0], 1);
  // counters[1] contains the number of times TestB was ticked
  ASSERT_EQ(counters[1], 5);
}

// Test for DelayNode with XML: delay_msec port should be honored
TEST(Decorator, DelayWithXML)
{
  BT::BehaviorTreeFactory factory;

  const std::string xml_text = R"(
    <root BTCPP_format="4" >
       <BehaviorTree>
          <Delay delay_msec="100">
            <AlwaysSuccess/>
          </Delay>
       </BehaviorTree>
    </root>)";

  auto tree = factory.createTreeFromText(xml_text);

  // First tick should return RUNNING (delay not complete)
  auto start = std::chrono::steady_clock::now();
  NodeStatus status = tree.tickOnce();
  ASSERT_EQ(status, NodeStatus::RUNNING);

  // Wait for a short time, still should be RUNNING
  std::this_thread::sleep_for(std::chrono::milliseconds(50));
  status = tree.tickOnce();
  ASSERT_EQ(status, NodeStatus::RUNNING);

  // Poll until the delay completes (with timeout for safety)
  while(status == NodeStatus::RUNNING)
  {
    std::this_thread::sleep_for(std::chrono::milliseconds(1));
    status = tree.tickOnce();
  }
  auto end = std::chrono::steady_clock::now();
  auto elapsed = std::chrono::duration_cast<std::chrono::milliseconds>(end - start);

  // The child (AlwaysSuccess) should have been executed after the delay
  ASSERT_EQ(status, NodeStatus::SUCCESS);
  // Verify that at least ~200ms have passed (with small tolerance for timing jitter)
  ASSERT_GE(elapsed.count(), 80);
  // Ensure the test didn't take too long (sanity check)
  ASSERT_LE(elapsed.count(), 200);
}

// Tests for ForceFailure decorator
TEST(Decorator, ForceFailure_ChildSuccess)
{
  BT::BehaviorTreeFactory factory;

  const std::string xml_text = R"(
    <root BTCPP_format="4">
       <BehaviorTree>
          <ForceFailure>
            <AlwaysSuccess/>
          </ForceFailure>
       </BehaviorTree>
    </root>)";

  auto tree = factory.createTreeFromText(xml_text);
  auto status = tree.tickWhileRunning();

  // ForceFailure should return FAILURE even when child succeeds
  ASSERT_EQ(status, NodeStatus::FAILURE);
}

TEST(Decorator, ForceFailure_ChildFailure)
{
  BT::BehaviorTreeFactory factory;

  const std::string xml_text = R"(
    <root BTCPP_format="4">
       <BehaviorTree>
          <ForceFailure>
            <AlwaysFailure/>
          </ForceFailure>
       </BehaviorTree>
    </root>)";

  auto tree = factory.createTreeFromText(xml_text);
  auto status = tree.tickWhileRunning();

  // ForceFailure should return FAILURE when child fails
  ASSERT_EQ(status, NodeStatus::FAILURE);
}

// Tests for ForceSuccess decorator (for completeness)
TEST(Decorator, ForceSuccess_ChildFailure)
{
  BT::BehaviorTreeFactory factory;

  const std::string xml_text = R"(
    <root BTCPP_format="4">
       <BehaviorTree>
          <ForceSuccess>
            <AlwaysFailure/>
          </ForceSuccess>
       </BehaviorTree>
    </root>)";

  auto tree = factory.createTreeFromText(xml_text);
  auto status = tree.tickWhileRunning();

  // ForceSuccess should return SUCCESS even when child fails
  ASSERT_EQ(status, NodeStatus::SUCCESS);
}

TEST(Decorator, ForceSuccess_ChildSuccess)
{
  BT::BehaviorTreeFactory factory;

  const std::string xml_text = R"(
    <root BTCPP_format="4">
       <BehaviorTree>
          <ForceSuccess>
            <AlwaysSuccess/>
          </ForceSuccess>
       </BehaviorTree>
    </root>)";

  auto tree = factory.createTreeFromText(xml_text);
  auto status = tree.tickWhileRunning();

  // ForceSuccess should return SUCCESS when child succeeds
  ASSERT_EQ(status, NodeStatus::SUCCESS);
}

// Tests for Inverter decorator
TEST(Decorator, Inverter_ChildSuccess)
{
  BT::BehaviorTreeFactory factory;

  const std::string xml_text = R"(
    <root BTCPP_format="4">
       <BehaviorTree>
          <Inverter>
            <AlwaysSuccess/>
          </Inverter>
       </BehaviorTree>
    </root>)";

  auto tree = factory.createTreeFromText(xml_text);
  auto status = tree.tickWhileRunning();

  // Inverter should return FAILURE when child succeeds
  ASSERT_EQ(status, NodeStatus::FAILURE);
}

TEST(Decorator, Inverter_ChildFailure)
{
  BT::BehaviorTreeFactory factory;

  const std::string xml_text = R"(
    <root BTCPP_format="4">
       <BehaviorTree>
          <Inverter>
            <AlwaysFailure/>
          </Inverter>
       </BehaviorTree>
    </root>)";

  auto tree = factory.createTreeFromText(xml_text);
  auto status = tree.tickWhileRunning();

  // Inverter should return SUCCESS when child fails
  ASSERT_EQ(status, NodeStatus::SUCCESS);
}

TEST(Decorator, Inverter_InSequence)
{
  // Test Inverter behavior within a sequence
  BT::BehaviorTreeFactory factory;

  const std::string xml_text = R"(
    <root BTCPP_format="4">
       <BehaviorTree>
          <Sequence>
            <Inverter>
              <AlwaysFailure/>
            </Inverter>
            <AlwaysSuccess/>
          </Sequence>
       </BehaviorTree>
    </root>)";

  auto tree = factory.createTreeFromText(xml_text);
  auto status = tree.tickWhileRunning();

  // Inverter converts FAILURE to SUCCESS, so sequence continues and succeeds
  ASSERT_EQ(status, NodeStatus::SUCCESS);
}

// Regression test: Sleep, Delay and Timeout own a TimerQueue whose worker
// thread locks a mutex belonging to the node. The TimerQueue member must be
// destroyed (joining that thread) before the mutex, otherwise destroying a
// tree with a pending timer lets the handler lock an already-destroyed mutex.
// On libc++ this aborts with "mutex lock failed: Invalid argument".
TEST(Decorator, DestroyTreeWhileTimerIsPending)
{
  BT::BehaviorTreeFactory factory;

  const std::string xml_text = R"(
    <root BTCPP_format="4">
       <BehaviorTree ID="PendingTimers">
          <Parallel success_count="6" failure_count="1">
            <Sleep msec="500"/>
            <Sleep msec="500"/>
            <Sleep msec="500"/>
            <Sleep msec="500"/>
            <Delay delay_msec="500">
              <AlwaysSuccess/>
            </Delay>
            <Timeout msec="500">
              <Sleep msec="500"/>
            </Timeout>
          </Parallel>
       </BehaviorTree>
    </root>)";

  factory.registerBehaviorTreeFromText(xml_text);

  for(int i = 0; i < 1000; i++)
  {
    auto tree = factory.createTree("PendingTimers");
    ASSERT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
    // The tree is destroyed here while all the timers are still pending:
    // each canceled handler runs on its TimerQueue worker thread, racing
    // with the destruction of the node members.
  }
}

// Regression test: the Timeout timer fires on the TimerQueue worker thread
// and halts the child from there. halt() on the tick thread (a parent halting
// the Timeout, or Tree::haltTree) used to run concurrently with that handler,
// so the child was halted from two threads at the same time, and when the
// tree was destroyed right after, the handler kept using a child that no
// longer existed.
TEST(Decorator, TimeoutHaltWhileTimerIsHaltingTheChild)
{
  struct HaltCounters
  {
    std::atomic<int> active{ 0 };
    std::atomic<int> max_active{ 0 };
    std::atomic<int> total{ 0 };
  };

  // An action whose onHalted() takes a while, like one that must cancel a
  // remote goal before it can return.
  class SlowHaltAction : public BT::StatefulActionNode
  {
  public:
    SlowHaltAction(const std::string& name, const BT::NodeConfig& config,
                   HaltCounters* counters)
      : StatefulActionNode(name, config), counters_(counters)
    {}

    static BT::PortsList providedPorts()
    {
      return {};
    }

    NodeStatus onStart() override
    {
      return NodeStatus::RUNNING;
    }

    NodeStatus onRunning() override
    {
      return NodeStatus::RUNNING;
    }

    void onHalted() override
    {
      const int active = ++counters_->active;
      int max_active = counters_->max_active.load();
      while(active > max_active &&
            !counters_->max_active.compare_exchange_weak(max_active, active))
      {
      }
      // the first cancellation does the slow work; a cancellation that
      // arrives while it is in progress has nothing left to do
      if(active == 1)
      {
        std::this_thread::sleep_for(milliseconds(200));
      }
      ++counters_->total;
      --counters_->active;
    }

  private:
    HaltCounters* counters_;
  };

  HaltCounters counters;
  BT::BehaviorTreeFactory factory;
  factory.registerNodeType<SlowHaltAction>("SlowHalt", &counters);

  const std::string xml_text = R"(
    <root BTCPP_format="4">
       <BehaviorTree ID="MainTree">
          <Timeout msec="10">
            <SlowHalt/>
          </Timeout>
       </BehaviorTree>
    </root>)";

  {
    auto tree = factory.createTreeFromText(xml_text);
    ASSERT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
    // let the timeout expire: its handler is now halting the child on the
    // timer thread
    std::this_thread::sleep_for(milliseconds(60));
    tree.haltTree();
    // the tree, child included, is destroyed here
  }

  // the child must be halted once, never from two threads at the same time
  ASSERT_EQ(counters.max_active.load(), 1);
  ASSERT_EQ(counters.total.load(), 1);
}

// Regression test: halting a Sleep cancels its timer, and the canceled handler
// runs later on the TimerQueue worker thread. When the Sleep was restarted in
// the meantime, that stale handler used to clear the flag of the new timer, so
// the restarted Sleep returned SUCCESS long before its duration.
TEST(Decorator, SleepRestartedAfterHaltWaitsFullDuration)
{
  BT::BehaviorTreeFactory factory;

  const std::string xml_text = R"(
    <root BTCPP_format="4">
       <BehaviorTree ID="MainTree">
          <Sleep msec="500"/>
       </BehaviorTree>
    </root>)";

  auto tree = factory.createTreeFromText(xml_text);

  for(int i = 0; i < 20; i++)
  {
    ASSERT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
    tree.haltTree();
    // restart before the timer thread runs the canceled handler
    ASSERT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
    std::this_thread::sleep_for(milliseconds(20));
    ASSERT_EQ(tree.tickOnce(), NodeStatus::RUNNING) << "iteration " << i;
    tree.haltTree();
  }
}

// Regression test: TimerQueue::cancel() cannot stop a handler that the worker
// thread already picked up. Here the timeout expires while the tick thread
// holds the Timeout mutex (ticking the slow child), so its handler is stuck on
// that mutex. The child then succeeds and the Timeout restarts with a new
// timer: the stale handler used to see the new RUNNING child and halt it
// long before the new timeout.
TEST(Decorator, TimeoutRestartedIgnoresStaleTimerHandler)
{
  struct Counters
  {
    int starts = 0;
    std::atomic<int> halts{ 0 };
  };

  // the 1st, 3rd, ... start succeeds after a while; the others keep running
  class SlowThenRunning : public BT::StatefulActionNode
  {
  public:
    SlowThenRunning(const std::string& name, const BT::NodeConfig& config,
                    Counters* counters)
      : StatefulActionNode(name, config), counters_(counters)
    {}

    static BT::PortsList providedPorts()
    {
      return {};
    }

    NodeStatus onStart() override
    {
      if(counters_->starts++ % 2 == 0)
      {
        // let the 5 ms timeout expire while the Timeout mutex is held
        std::this_thread::sleep_for(milliseconds(30));
        // the restarted Timeout gets a long timeout
        config().blackboard->set("msec", 1000u);
        return NodeStatus::SUCCESS;
      }
      return NodeStatus::RUNNING;
    }

    NodeStatus onRunning() override
    {
      return NodeStatus::RUNNING;
    }

    void onHalted() override
    {
      ++counters_->halts;
    }

  private:
    Counters* counters_;
  };

  Counters counters;
  BT::BehaviorTreeFactory factory;
  factory.registerNodeType<SlowThenRunning>("SlowThenRunning", &counters);

  const std::string xml_text = R"(
    <root BTCPP_format="4">
       <BehaviorTree ID="MainTree">
          <Timeout msec="{msec}">
            <SlowThenRunning/>
          </Timeout>
       </BehaviorTree>
    </root>)";

  auto tree = factory.createTreeFromText(xml_text);

  for(int i = 0; i < 10; i++)
  {
    tree.rootBlackboard()->set("msec", 5u);
    ASSERT_EQ(tree.tickOnce(), NodeStatus::SUCCESS);
    // restart right away, while the expired handler waits for the mutex
    ASSERT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
    std::this_thread::sleep_for(milliseconds(20));
    ASSERT_EQ(counters.halts.load(), i) << "iteration " << i;
    ASSERT_EQ(tree.tickOnce(), NodeStatus::RUNNING) << "iteration " << i;
    tree.haltTree();
    ASSERT_EQ(counters.halts.load(), i + 1);
  }
}

// Regression test: when the child returned SKIPPED, the Timeout kept its old timer.
// A Parallel ticks a skipped child again without halting it first, so once the child
// was executed, that timer had already expired (no timeout at all) or was the one of a
// previous run.
TEST(Decorator, TimeoutRestartsAfterChildIsSkipped)
{
  BT::BehaviorTreeFactory factory;

  const std::string xml_text = R"(
    <root BTCPP_format="4">
       <BehaviorTree ID="MainTree">
          <Parallel success_count="2" failure_count="1">
            <Sleep msec="60000"/>
            <Timeout msec="{msec}">
              <Sleep msec="60000" _while="enabled"/>
            </Timeout>
          </Parallel>
       </BehaviorTree>
    </root>)";

  auto tree = factory.createTreeFromText(xml_text);
  auto blackboard = tree.rootBlackboard();

  // the limit is reached only if the timeout never expires
  auto tick_until_done = [&tree]() {
    const auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(5);
    auto status = tree.tickOnce();
    while(status == NodeStatus::RUNNING && std::chrono::steady_clock::now() < limit)
    {
      std::this_thread::sleep_for(milliseconds(1));
      status = tree.tickOnce();
    }
    return status;
  };

  // skipped before it starts, for longer than the timeout
  blackboard->set("msec", 20u);
  blackboard->set("enabled", false);
  ASSERT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  std::this_thread::sleep_for(milliseconds(60));
  blackboard->set("enabled", true);
  EXPECT_EQ(tick_until_done(), NodeStatus::FAILURE);
  tree.haltTree();

  // skipped after it was RUNNING, with a timeout that is still far from expiring
  blackboard->set("msec", 60000u);
  ASSERT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  blackboard->set("enabled", false);
  ASSERT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  blackboard->set("msec", 20u);
  blackboard->set("enabled", true);
  EXPECT_EQ(tick_until_done(), NodeStatus::FAILURE);
}

// Regression test: a Sequence that skipped all its children returns SKIPPED but its
// status() is still RUNNING, so the timer that was left pending made the Timeout fail,
// even if nothing was ever executed.
TEST(Decorator, TimeoutDoesNotFailIfChildIsSkipped)
{
  BT::BehaviorTreeFactory factory;

  const std::string xml_text = R"(
    <root BTCPP_format="4">
       <BehaviorTree ID="MainTree">
          <Parallel success_count="2" failure_count="1">
            <Sleep msec="60000"/>
            <Timeout msec="20">
              <Sequence>
                <AlwaysSuccess _skipIf="true"/>
              </Sequence>
            </Timeout>
          </Parallel>
       </BehaviorTree>
    </root>)";

  auto tree = factory.createTreeFromText(xml_text);

  ASSERT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  std::this_thread::sleep_for(milliseconds(60));
  ASSERT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
}

// Test KeepRunningUntilFailure decorator
TEST(Decorator, KeepRunningUntilFailure)
{
  BT::BehaviorTreeFactory factory;

  int tick_count = 0;
  factory.registerSimpleAction("SuccessThenFail", [&tick_count](BT::TreeNode&) {
    tick_count++;
    if(tick_count < 3)
    {
      return NodeStatus::SUCCESS;
    }
    return NodeStatus::FAILURE;
  });

  const std::string xml_text = R"(
    <root BTCPP_format="4">
       <BehaviorTree>
          <KeepRunningUntilFailure>
            <SuccessThenFail/>
          </KeepRunningUntilFailure>
       </BehaviorTree>
    </root>)";

  auto tree = factory.createTreeFromText(xml_text);

  // First tick - child succeeds, should return RUNNING
  auto status = tree.tickOnce();
  ASSERT_EQ(status, NodeStatus::RUNNING);
  ASSERT_EQ(tick_count, 1);

  // Second tick - child succeeds again, should return RUNNING
  status = tree.tickOnce();
  ASSERT_EQ(status, NodeStatus::RUNNING);
  ASSERT_EQ(tick_count, 2);

  // Third tick - child fails, should return FAILURE
  status = tree.tickOnce();
  ASSERT_EQ(status, NodeStatus::FAILURE);
  ASSERT_EQ(tick_count, 3);
}

// An asynchronous child (ThreadedAction) may complete right after the tick()
// of its decorator has seen it RUNNING. DecoratorNode::executeTick() used to
// reset such a child to IDLE: its result was lost and the action executed
// again. This was the cause of the flaky RepeatTestAsync.
// Here the race is reproduced deterministically: the decorator itself marks
// the child as completed, right after having observed RUNNING.
TEST(Decorator, ChildCompletedAfterTickIsNotDiscarded)
{
  class AsyncChild : public BT::ActionNodeBase
  {
  public:
    AsyncChild() : ActionNodeBase("child", {})
    {}
    int starts = 0;

    // what the thread of a ThreadedAction does when the work is done
    void completeFromAnotherThread()
    {
      setStatus(NodeStatus::SUCCESS);
    }
    NodeStatus executeTick() override
    {
      if(status() == NodeStatus::IDLE)
      {
        starts++;
        setStatus(NodeStatus::RUNNING);
      }
      return status();
    }
    NodeStatus tick() override
    {
      return status();
    }
    void halt() override
    {}
  };

  class WaitChild : public BT::DecoratorNode
  {
  public:
    WaitChild() : DecoratorNode("decorator", {})
    {}
    NodeStatus tick() override
    {
      setStatus(NodeStatus::RUNNING);
      const auto child_status = child_node_->executeTick();
      if(child_status == NodeStatus::RUNNING)
      {
        dynamic_cast<AsyncChild&>(*child_node_).completeFromAnotherThread();
        return NodeStatus::RUNNING;
      }
      resetChild();
      return child_status;
    }
  };

  AsyncChild child;
  WaitChild decorator;
  decorator.setChild(&child);

  ASSERT_EQ(decorator.executeTick(), NodeStatus::RUNNING);
  // the result of the child must be seen by the next tick
  ASSERT_EQ(decorator.executeTick(), NodeStatus::SUCCESS);
  ASSERT_EQ(child.starts, 1);
}
