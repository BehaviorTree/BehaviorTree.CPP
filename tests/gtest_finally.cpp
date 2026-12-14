#include "behaviortree_cpp/bt_factory.h"

#include <algorithm>
#include <atomic>
#include <chrono>
#include <functional>
#include <future>
#include <stdexcept>
#include <thread>

#include <gtest/gtest.h>

using BT::NodeStatus;

struct TestError : std::runtime_error
{
  using std::runtime_error::runtime_error;
};

// RUNNING until halted. Optionally throws on its second tick, or from onHalted().
class AsyncMain : public BT::StatefulActionNode
{
public:
  AsyncMain(const std::string& name, const BT::NodeConfig& config, int* halted,
            bool throw_on_running, bool throw_on_halt)
    : StatefulActionNode(name, config)
    , halted_(halted)
    , throw_(throw_on_running)
    , throw_on_halt_(throw_on_halt)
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
    if(throw_)
    {
      throw TestError("boom");
    }
    return NodeStatus::RUNNING;
  }
  void onHalted() override
  {
    (*halted_)++;
    if(throw_on_halt_)
    {
      throw TestError("halt boom");
    }
  }

private:
  int* halted_;
  bool throw_;
  bool throw_on_halt_;
};

// RUNNING on start, SUCCESS on the next tick. Counts how often it starts.
class TwoTickMain : public BT::StatefulActionNode
{
public:
  TwoTickMain(const std::string& name, const BT::NodeConfig& config, int* starts)
    : StatefulActionNode(name, config), starts_(starts)
  {}
  static BT::PortsList providedPorts()
  {
    return {};
  }
  NodeStatus onStart() override
  {
    (*starts_)++;
    return NodeStatus::RUNNING;
  }
  NodeStatus onRunning() override
  {
    return NodeStatus::SUCCESS;
  }
  void onHalted() override
  {}

private:
  int* starts_;
};

class FinallyTest : public testing::Test
{
protected:
  BT::BehaviorTreeFactory factory;
  int cleanup_count = 0;
  int main_ticks = 0;
  int main_halted = 0;
  int cleanup_ticks = 0;
  int throw_once_ticks = 0;
  int spin_ticks = 0;
  int two_tick_starts = 0;
  int second_tick_ticks = 0;
  bool gate = true;

  void SetUp() override
  {
    factory.registerSimpleAction("Cleanup", [this](BT::TreeNode&) {
      cleanup_count++;
      return NodeStatus::SUCCESS;
    });
    factory.registerSimpleAction(
        "Throw", [](BT::TreeNode&) -> NodeStatus { throw TestError("boom"); });
    // RUNNING twice, then SUCCESS
    factory.registerSimpleCondition("RunTwice", [this](BT::TreeNode&) {
      return ++main_ticks < 3 ? NodeStatus::RUNNING : NodeStatus::SUCCESS;
    });
    factory.registerNodeType<AsyncMain>("AsyncMain", &main_halted, false, false);
    factory.registerNodeType<AsyncMain>("AsyncThrow", &main_halted, true, false);
    factory.registerNodeType<AsyncMain>("AsyncHaltThrows", &main_halted, false, true);
    factory.registerNodeType<AsyncMain>("AsyncThrowHaltThrows", &main_halted, true, true);
    factory.registerSimpleAction("ThrowInt",
                                 [](BT::TreeNode&) -> NodeStatus { throw 1; });
    factory.registerSimpleAction("ThrowOnce", [this](BT::TreeNode&) {
      if(++throw_once_ticks == 1)
      {
        throw TestError("once");
      }
      return NodeStatus::SUCCESS;
    });
    factory.registerNodeType<TwoTickMain>("TwoTickMain", &two_tick_starts);
    factory.registerSimpleCondition("Spin", [this](BT::TreeNode&) {
      spin_ticks++;
      return NodeStatus::RUNNING;
    });
    // RUNNING on its first tick, then throws on its second
    factory.registerSimpleCondition("RunThenThrow", [this](BT::TreeNode&) -> NodeStatus {
      if(++second_tick_ticks < 2)
      {
        return NodeStatus::RUNNING;
      }
      throw TestError("late boom");
    });
    // RUNNING on its first tick, then FAILURE
    factory.registerSimpleCondition("RunThenFail", [this](BT::TreeNode&) {
      return ++second_tick_ticks < 2 ? NodeStatus::RUNNING : NodeStatus::FAILURE;
    });
    factory.registerSimpleCondition("Gate", [this](BT::TreeNode&) {
      return gate ? NodeStatus::SUCCESS : NodeStatus::FAILURE;
    });
    // Cleanup that is RUNNING on its first tick, then SUCCESS
    factory.registerSimpleCondition("AsyncCleanup", [this](BT::TreeNode&) {
      return ++cleanup_ticks < 2 ? NodeStatus::RUNNING : NodeStatus::SUCCESS;
    });
    factory.registerSimpleCondition("AlwaysRunning", [this](BT::TreeNode&) {
      main_ticks++;
      return NodeStatus::RUNNING;
    });
  }

  NodeStatus run(const std::string& main, const std::string& cleanup = "<Cleanup/>")
  {
    auto tree =
        factory.createTreeFromText(R"(<root BTCPP_format="4"><BehaviorTree><Finally>)" +
                                   main + cleanup + "</Finally></BehaviorTree></root>");
    return tree.tickWhileRunning();
  }
};

TEST_F(FinallyTest, MainSucceeds_CleanupRuns)
{
  EXPECT_EQ(run("<AlwaysSuccess/>"), NodeStatus::SUCCESS);
  EXPECT_EQ(cleanup_count, 1);
}

TEST_F(FinallyTest, MainFails_CleanupRuns)
{
  EXPECT_EQ(run("<AlwaysFailure/>"), NodeStatus::FAILURE);
  EXPECT_EQ(cleanup_count, 1);
}

TEST_F(FinallyTest, CleanupFails_ReturnsFailure)
{
  EXPECT_EQ(run("<AlwaysSuccess/>", "<AlwaysFailure/>"), NodeStatus::FAILURE);
}

TEST_F(FinallyTest, MainThrows_CleanupRunsThenRethrows)
{
  EXPECT_THROW(run("<Throw/>"), BT::RuntimeError);
  EXPECT_EQ(cleanup_count, 1);
}

TEST_F(FinallyTest, NestedMainThrows_CleanupRunsThenRethrows)
{
  EXPECT_THROW(run("<Sequence><AlwaysSuccess/><Throw/></Sequence>"), BT::RuntimeError);
  EXPECT_EQ(cleanup_count, 1);
}

TEST_F(FinallyTest, CleanupThrows_Propagates)
{
  EXPECT_THROW(run("<AlwaysSuccess/>", "<Throw/>"), BT::RuntimeError);
}

TEST_F(FinallyTest, AsyncMain_CleanupRunsOnceAfterMainCompletes)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><RunTwice/><Cleanup/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_EQ(cleanup_count, 0);
  EXPECT_EQ(tree.tickOnce(), NodeStatus::SUCCESS);
  EXPECT_EQ(cleanup_count, 1);
}

TEST_F(FinallyTest, HaltWhileMainRunning_CleanupRuns)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><AlwaysRunning/><Cleanup/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  tree.haltTree();
  EXPECT_EQ(cleanup_count, 1);
  EXPECT_EQ(tree.rootNode()->status(), NodeStatus::IDLE);

  // A second halt on an idle node does not run cleanup again.
  tree.haltTree();
  EXPECT_EQ(cleanup_count, 1);
}

TEST_F(FinallyTest, TickedAgain_CleanupRunsEachTime)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><AlwaysSuccess/><Cleanup/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickWhileRunning(), NodeStatus::SUCCESS);
  EXPECT_EQ(tree.tickWhileRunning(), NodeStatus::SUCCESS);
  EXPECT_EQ(cleanup_count, 2);
}

TEST_F(FinallyTest, WrongChildCount_RejectedAtLoad)
{
  EXPECT_THROW((void)factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><AlwaysSuccess/></Finally>
    </BehaviorTree></root>)"),
               BT::RuntimeError);
  EXPECT_THROW((void)factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><AlwaysSuccess/><Cleanup/><Cleanup/></Finally>
    </BehaviorTree></root>)"),
               BT::RuntimeError);
}

TEST_F(FinallyTest, MainSkipped_CleanupDoesNotRun)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><AlwaysSuccess _skipIf="true"/><Cleanup/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickWhileRunning(), NodeStatus::SKIPPED);
  EXPECT_EQ(cleanup_count, 0);
  // The node must not be left RUNNING, or this halt would run cleanup.
  tree.haltTree();
  EXPECT_EQ(cleanup_count, 0);
}

TEST_F(FinallyTest, AsyncCleanup_ReturnsMainStatusWhenCleanupCompletes)
{
  EXPECT_EQ(run("<AlwaysFailure/>", "<AsyncCleanup/>"), NodeStatus::FAILURE);
  EXPECT_EQ(cleanup_ticks, 2);
}

TEST_F(FinallyTest, AsyncMainThrows_MainHaltedAndCleanupRuns)
{
  EXPECT_THROW(run("<AsyncThrow/>"), BT::RuntimeError);
  EXPECT_EQ(main_halted, 1);
  EXPECT_EQ(cleanup_count, 1);
}

TEST_F(FinallyTest, HaltWhileMainRunning_MainHalted)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><AsyncMain/><Cleanup/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  tree.haltTree();
  EXPECT_EQ(main_halted, 1);
  EXPECT_EQ(cleanup_count, 1);
}

TEST_F(FinallyTest, HaltWhileCleanupRunning_CleanupFinishes)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally halt_timeout_msec="1000"><AlwaysSuccess/><AsyncCleanup/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  tree.haltTree();
  EXPECT_EQ(cleanup_ticks, 2);
  EXPECT_EQ(tree.rootNode()->status(), NodeStatus::IDLE);
}

TEST_F(FinallyTest, HaltWhileMainRunning_AsyncCleanupFinishes)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally halt_timeout_msec="1000"><AlwaysRunning/><AsyncCleanup/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  tree.haltTree();
  EXPECT_EQ(cleanup_ticks, 2);
  EXPECT_EQ(tree.rootNode()->status(), NodeStatus::IDLE);
}

TEST_F(FinallyTest, HaltWhileMainRunning_EveryStepOfAsyncCleanupRuns)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally halt_timeout_msec="1000">
        <AlwaysRunning/>
        <Sequence><AsyncCleanup/><Cleanup/></Sequence>
      </Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  tree.haltTree();
  EXPECT_EQ(cleanup_ticks, 2);
  EXPECT_EQ(cleanup_count, 1);
}

TEST_F(FinallyTest, HaltWithCleanupThatNeverFinishes_HaltsItAfterTimeout)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally halt_timeout_msec="50"><AlwaysSuccess/><Spin/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  const auto start = std::chrono::steady_clock::now();
  tree.haltTree();
  const auto elapsed = std::chrono::steady_clock::now() - start;
  // The wait stops before a tick that would start after the timeout, up to one 10 ms period early.
  EXPECT_GE(elapsed, std::chrono::milliseconds(40));
  EXPECT_LT(elapsed, std::chrono::seconds(5));
  // At least one tick from the run and one more during the halt.
  EXPECT_GE(spin_ticks, 2);
  EXPECT_EQ(tree.rootNode()->status(), NodeStatus::IDLE);
}

TEST_F(FinallyTest, CleanupThrowsDuringHalt_DoesNotPropagate)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><AlwaysRunning/><Throw/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_NO_THROW(tree.haltTree());
  EXPECT_EQ(tree.rootNode()->status(), NodeStatus::IDLE);
}

TEST_F(FinallyTest, MainThrowsAndItsHaltThrows_CleanupStillRuns)
{
  EXPECT_THROW(run("<AsyncThrowHaltThrows/>"), BT::RuntimeError);
  EXPECT_EQ(main_halted, 1);
  EXPECT_EQ(cleanup_count, 1);
}

TEST_F(FinallyTest, HaltWhereMainHaltThrows_CleanupRunsAndNothingPropagates)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><AsyncHaltThrows/><Cleanup/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_NO_THROW(tree.haltTree());
  EXPECT_EQ(main_halted, 1);
  EXPECT_EQ(cleanup_count, 1);
}

TEST_F(FinallyTest, MainThrowsNonStdException_CleanupRunsThenRethrows)
{
  EXPECT_THROW(run("<ThrowInt/>"), int);
  EXPECT_EQ(cleanup_count, 1);
}

TEST_F(FinallyTest, CleanupThrowsNonStdExceptionDuringHalt_DoesNotPropagate)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><AlwaysRunning/><ThrowInt/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_NO_THROW(tree.haltTree());
}

TEST_F(FinallyTest, CleanupThrows_EndsTheRunAndHaltDoesNotRetry)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><RunTwice/><ThrowOnce/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_THROW(tree.tickOnce(), BT::RuntimeError);
  tree.haltTree();
  EXPECT_EQ(throw_once_ticks, 1);

  // The next tick starts again with main.
  EXPECT_EQ(tree.tickOnce(), NodeStatus::SUCCESS);
  EXPECT_EQ(main_ticks, 4);
  EXPECT_EQ(throw_once_ticks, 2);
}

TEST_F(FinallyTest, CleanupSkipped_ReturnsMainStatus)
{
  EXPECT_EQ(run("<AlwaysFailure/>", R"(<AlwaysSuccess _skipIf="true"/>)"),
            NodeStatus::FAILURE);
}

TEST_F(FinallyTest, HaltedByReactiveSequence_CleanupRunsOnce)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <ReactiveSequence>
        <Gate/>
        <Finally><AsyncMain/><Cleanup/></Finally>
      </ReactiveSequence>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_EQ(cleanup_count, 0);
  gate = false;
  EXPECT_EQ(tree.tickOnce(), NodeStatus::FAILURE);
  EXPECT_EQ(main_halted, 1);
  EXPECT_EQ(cleanup_count, 1);
  tree.haltTree();
  EXPECT_EQ(cleanup_count, 1);
}

TEST_F(FinallyTest, InsideHaltedSubTree_CleanupRuns)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4" main_tree_to_execute="Main">
      <BehaviorTree ID="Main"><SubTree ID="Inner"/></BehaviorTree>
      <BehaviorTree ID="Inner">
        <Finally><AsyncMain/><Cleanup/></Finally>
      </BehaviorTree>
    </root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  tree.haltTree();
  EXPECT_EQ(main_halted, 1);
  EXPECT_EQ(cleanup_count, 1);
}

TEST_F(FinallyTest, NestedFinallyAsCleanup_RunsDuringOuterHalt)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally>
        <AsyncMain/>
        <Finally><Cleanup/><Cleanup/></Finally>
      </Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  tree.haltTree();
  EXPECT_EQ(main_halted, 1);
  EXPECT_EQ(cleanup_count, 2);
}

TEST_F(FinallyTest, NestedFinallyAsMain_BothCleanupsRunOnHalt)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally>
        <Finally><AsyncMain/><Cleanup/></Finally>
        <Cleanup/>
      </Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  tree.haltTree();
  EXPECT_EQ(main_halted, 1);
  EXPECT_EQ(cleanup_count, 2);
}

TEST_F(FinallyTest, CleanupFailsDuringHalt_IsReported)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><AlwaysRunning/><AlwaysFailure/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  testing::internal::CaptureStderr();
  tree.haltTree();
  EXPECT_NE(testing::internal::GetCapturedStderr().find("cleanup returned FAILURE during "
                                                        "halt"),
            std::string::npos);
}

TEST_F(FinallyTest, MainThrows_HaltAfterRethrowDoesNotRerunCleanup)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><Throw/><Cleanup/></Finally>
    </BehaviorTree></root>)");

  EXPECT_THROW(tree.tickOnce(), BT::RuntimeError);
  tree.haltTree();
  EXPECT_EQ(cleanup_count, 1);
}

TEST_F(FinallyTest, MainThrowsWithAsyncCleanup_RethrowsWhenCleanupCompletes)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><Throw/><AsyncCleanup/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_THROW(tree.tickOnce(), BT::RuntimeError);
  EXPECT_EQ(cleanup_ticks, 2);
}

TEST_F(FinallyTest, MainThrows_NextTickStartsFresh)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><ThrowOnce/><Cleanup/></Finally>
    </BehaviorTree></root>)");

  EXPECT_THROW(tree.tickOnce(), BT::RuntimeError);
  EXPECT_EQ(tree.tickOnce(), NodeStatus::SUCCESS);
  EXPECT_EQ(throw_once_ticks, 2);
  EXPECT_EQ(cleanup_count, 2);
}

TEST_F(FinallyTest, CleanupThrowsAfterRunningDuringHalt_DoesNotPropagate)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally halt_timeout_msec="1000"><AlwaysRunning/><RunThenThrow/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_NO_THROW(tree.haltTree());
  EXPECT_EQ(second_tick_ticks, 2);
  EXPECT_EQ(tree.rootNode()->status(), NodeStatus::IDLE);
}

TEST_F(FinallyTest, CleanupFailsAfterRunningDuringHalt_IsReported)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally halt_timeout_msec="1000"><AlwaysRunning/><RunThenFail/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  testing::internal::CaptureStderr();
  tree.haltTree();
  EXPECT_NE(testing::internal::GetCapturedStderr().find("cleanup returned FAILURE during "
                                                        "halt"),
            std::string::npos);
  EXPECT_EQ(second_tick_ticks, 2);
}

TEST_F(FinallyTest, UnreadableHaltTimeout_FallsBackToDefault)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally halt_timeout_msec="{missing}"><AlwaysRunning/><AsyncCleanup/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  testing::internal::CaptureStderr();
  tree.haltTree();
  EXPECT_NE(testing::internal::GetCapturedStderr().find("cannot read halt_timeout_msec"),
            std::string::npos);
  EXPECT_EQ(cleanup_ticks, 1);
}

TEST_F(FinallyTest, CleanupThrows_StatefulMainRestartsOnNextTick)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><TwoTickMain/><ThrowOnce/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_THROW(tree.tickOnce(), BT::RuntimeError);

  // Main was reset with the node, so it starts again rather than reporting its old result.
  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_EQ(two_tick_starts, 2);
  EXPECT_EQ(tree.tickOnce(), NodeStatus::SUCCESS);
}

TEST_F(FinallyTest, HaltByDefault_CleanupGetsOneTick)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><AlwaysRunning/><AsyncCleanup/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  tree.haltTree();
  EXPECT_EQ(cleanup_ticks, 1);
  EXPECT_EQ(tree.rootNode()->status(), NodeStatus::IDLE);
}

TEST_F(FinallyTest, HaltFromAnotherThread_CleanupGetsOneTick)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally halt_timeout_msec="1000"><AlwaysRunning/><AsyncCleanup/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  testing::internal::CaptureStderr();
  std::thread([&tree] { tree.haltTree(); }).join();
  EXPECT_NE(testing::internal::GetCapturedStderr().find("does not tick this node"),
            std::string::npos);
  EXPECT_EQ(cleanup_ticks, 1);
  EXPECT_EQ(tree.rootNode()->status(), NodeStatus::IDLE);
}

TEST_F(FinallyTest, HaltedByTimeout_CleanupDoesNotLoopOnTimerThread)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Timeout msec="50">
        <Finally halt_timeout_msec="1000"><AlwaysRunning/><AsyncCleanup/></Finally>
      </Timeout>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickWhileRunning(), NodeStatus::FAILURE);
  EXPECT_EQ(cleanup_ticks, 1);
}

TEST_F(FinallyTest, MainSkippedAfterRunning_CleanupRuns)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><AlwaysRunning _while="go"/><Cleanup/></Finally>
    </BehaviorTree></root>)");
  tree.rootBlackboard()->set("go", true);

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  tree.rootBlackboard()->set("go", false);
  EXPECT_EQ(tree.tickOnce(), NodeStatus::SKIPPED);
  EXPECT_EQ(cleanup_count, 1);
  // The node must not be left RUNNING, or this halt would run cleanup again.
  tree.haltTree();
  EXPECT_EQ(cleanup_count, 1);
}

TEST_F(FinallyTest, HaltOnThreadThatDidNotTick_CleanupGetsOneTick)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally halt_timeout_msec="1000"><AlwaysRunning/><AsyncCleanup/></Finally>
    </BehaviorTree></root>)");

  std::thread([&tree] { EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING); }).join();
  tree.haltTree();
  EXPECT_EQ(cleanup_ticks, 1);
}

TEST_F(FinallyTest, HaltTimeoutBelowTickPeriod_CleanupGetsOneTick)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally halt_timeout_msec="5"><AlwaysRunning/><AsyncCleanup/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  tree.haltTree();
  EXPECT_EQ(cleanup_ticks, 1);
}

TEST_F(FinallyTest, HaltedByTimeout_NestedFinallyDoesNotLoopOnTimerThread)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Timeout msec="50">
        <Finally>
          <Spin/>
          <Finally halt_timeout_msec="1000"><Spin/><Spin/></Finally>
        </Finally>
      </Timeout>
    </BehaviorTree></root>)");

  const auto start = std::chrono::steady_clock::now();
  EXPECT_EQ(tree.tickWhileRunning(std::chrono::milliseconds(1)), NodeStatus::FAILURE);
  EXPECT_LT(std::chrono::steady_clock::now() - start, std::chrono::milliseconds(500));
}

TEST_F(FinallyTest, TickedAgainAfterFinishing_SkippedMainDoesNotRunCleanup)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><RunTwice _skipIf="skip"/><Cleanup/></Finally>
    </BehaviorTree></root>)");
  tree.rootBlackboard()->set("skip", false);
  // Tick the node directly, so it is not reset between runs, as a parent that re-ticks a
  // finished child would do.
  auto* node = tree.rootNode();

  EXPECT_EQ(node->executeTick(), NodeStatus::RUNNING);
  EXPECT_EQ(node->executeTick(), NodeStatus::RUNNING);
  EXPECT_EQ(node->executeTick(), NodeStatus::SUCCESS);
  EXPECT_EQ(cleanup_count, 1);
  ASSERT_EQ(node->status(), NodeStatus::SUCCESS);
  tree.rootBlackboard()->set("skip", true);
  EXPECT_EQ(node->executeTick(), NodeStatus::SKIPPED);
  EXPECT_EQ(cleanup_count, 1);
}

TEST_F(FinallyTest, HaltWhileMainThrewAndCleanupRunning_ExceptionIsReported)
{
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally><Throw/><AsyncCleanup/></Finally>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  testing::internal::CaptureStderr();
  EXPECT_NO_THROW(tree.haltTree());
  const std::string err = testing::internal::GetCapturedStderr();
  EXPECT_NE(err.find("dropping main's exception"), std::string::npos) << err;
  EXPECT_NE(err.find("boom"), std::string::npos) << err;
  EXPECT_EQ(cleanup_ticks, 2);
}

TEST_F(FinallyTest, ConcurrentHaltDuringHaltLoop_DoesNotTickCleanupConcurrently)
{
  std::atomic<int> in_tick{ 0 };
  std::atomic<int> max_in_tick{ 0 };
  std::atomic<int> ticks{ 0 };
  std::promise<void> entered;
  std::promise<void> release;
  auto release_future = release.get_future();
  // RUNNING twice, then SUCCESS. The second tick, which runs inside the halt loop, blocks
  // until released, so the concurrent halt below provably overlaps the loop.
  factory.registerSimpleCondition("BlockingCleanup", [&](BT::TreeNode&) {
    const int now = ++in_tick;
    max_in_tick = std::max(max_in_tick.load(), now);
    const int tick = ++ticks;
    if(tick == 2)
    {
      entered.set_value();
      release_future.wait();
    }
    --in_tick;
    return tick < 3 ? NodeStatus::RUNNING : NodeStatus::SUCCESS;
  });
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <Finally halt_timeout_msec="5000"><AlwaysRunning/><BlockingCleanup/></Finally>
    </BehaviorTree></root>)");

  // The tick thread ticks and then halts, so its halt() runs the loop.
  std::thread tick_thread([&tree] {
    EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
    tree.haltTree();
  });
  entered.get_future().wait();
  tree.haltTree();
  release.set_value();
  tick_thread.join();

  EXPECT_EQ(max_in_tick, 1);
  EXPECT_EQ(ticks, 3);
  EXPECT_EQ(tree.rootNode()->status(), NodeStatus::IDLE);
}

namespace
{
class CallbackCleanup : public AsyncMain
{
public:
  CallbackCleanup(const std::string& name, const BT::NodeConfig& config, int* halts,
                  std::function<NodeStatus()> on_running)
    : AsyncMain(name, config, halts, false, false), on_running_(std::move(on_running))
  {}

  NodeStatus onRunning() override
  {
    return on_running_();
  }

private:
  std::function<NodeStatus()> on_running_;
};

constexpr auto halt_test_tree = R"(
  <root BTCPP_format="4"><BehaviorTree>
    <Finally halt_timeout_msec="5000"><AlwaysRunning/><CallbackCleanup/></Finally>
  </BehaviorTree></root>)";
}  // namespace

TEST_F(FinallyTest, ConcurrentHaltDuringHaltLoop_DoesNotHaltRunningCleanup)
{
  int cleanup_halts = 0;
  std::promise<void> entered;
  std::promise<void> release;
  auto entered_future = entered.get_future();
  auto release_future = release.get_future();
  factory.registerNodeType<CallbackCleanup>("CallbackCleanup", &cleanup_halts, [&] {
    entered.set_value();
    release_future.wait();
    return NodeStatus::SUCCESS;
  });
  auto tree = factory.createTreeFromText(halt_test_tree);

  auto first_halt = std::async(std::launch::async, [&] {
    EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
    tree.haltTree();
  });

  const auto timeout = std::chrono::seconds(2);
  if(entered_future.wait_for(timeout) != std::future_status::ready)
  {
    release.set_value();
    first_halt.get();
    FAIL() << "The first halt did not enter cleanup";
  }
  auto second_halt = std::async(std::launch::async, [&] { tree.haltTree(); });
  const bool returned_during_cleanup =
      second_halt.wait_for(timeout) == std::future_status::ready;
  release.set_value();
  second_halt.get();
  first_halt.get();

  EXPECT_TRUE(returned_during_cleanup);
  EXPECT_EQ(cleanup_halts, 0);
  EXPECT_EQ(tree.rootNode()->status(), NodeStatus::IDLE);
}

TEST_F(FinallyTest, ReentrantHaltDuringHaltLoop_DoesNotHaltRunningCleanup)
{
  int cleanup_halts = 0;
  BT::Tree tree;
  factory.registerNodeType<CallbackCleanup>("CallbackCleanup", &cleanup_halts, [&] {
    tree.haltTree();
    return NodeStatus::SUCCESS;
  });
  tree = factory.createTreeFromText(halt_test_tree);
  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  tree.haltTree();

  EXPECT_EQ(cleanup_halts, 0);
  EXPECT_EQ(tree.rootNode()->status(), NodeStatus::IDLE);
}

TEST_F(FinallyTest, ParentHalt_ReentrantHaltTree_DoesNotHaltRunningCleanup)
{
  int cleanup_halts = 0;
  BT::Tree tree;
  BT::ControlNode* root_control = nullptr;
  const BT::ControlNode* finally_node = nullptr;
  NodeStatus status_after_reentrant_halt = NodeStatus::IDLE;
  factory.registerNodeType<CallbackCleanup>("CallbackCleanup", &cleanup_halts, [&] {
    tree.haltTree();
    if(finally_node != nullptr)
    {
      status_after_reentrant_halt = finally_node->status();
    }
    return NodeStatus::SUCCESS;
  });
  tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <ReactiveSequence>
        <Gate/>
        <Finally halt_timeout_msec="5000"><AlwaysRunning/><CallbackCleanup/></Finally>
      </ReactiveSequence>
    </BehaviorTree></root>)");
  root_control = dynamic_cast<BT::ControlNode*>(tree.rootNode());
  ASSERT_NE(root_control, nullptr);
  finally_node = dynamic_cast<const BT::ControlNode*>(root_control->child(1));
  ASSERT_NE(finally_node, nullptr);

  gate = true;
  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  gate = false;
  EXPECT_EQ(tree.tickOnce(), NodeStatus::FAILURE);

  EXPECT_EQ(status_after_reentrant_halt, NodeStatus::RUNNING);
  EXPECT_EQ(cleanup_halts, 0);
  EXPECT_EQ(finally_node->status(), NodeStatus::IDLE);
  EXPECT_EQ(finally_node->child(0)->status(), NodeStatus::IDLE);
  EXPECT_EQ(finally_node->child(1)->status(), NodeStatus::IDLE);
}

TEST_F(FinallyTest, DirectRootHalt_ConcurrentHaltTree_DoesNotHaltRunningCleanup)
{
  int cleanup_halts = 0;
  std::promise<void> entered;
  std::promise<void> release;
  auto entered_future = entered.get_future();
  auto release_future = release.get_future();
  factory.registerNodeType<CallbackCleanup>("CallbackCleanup", &cleanup_halts, [&] {
    entered.set_value();
    release_future.wait();
    return NodeStatus::SUCCESS;
  });
  auto tree = factory.createTreeFromText(halt_test_tree);

  auto first_halt = std::async(std::launch::async, [&] {
    EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
    tree.rootNode()->haltNode();
  });

  const auto timeout = std::chrono::seconds(2);
  if(entered_future.wait_for(timeout) != std::future_status::ready)
  {
    release.set_value();
    first_halt.get();
    FAIL() << "The first halt did not enter cleanup";
  }
  auto second_halt = std::async(std::launch::async, [&] { tree.haltTree(); });
  const bool returned_during_cleanup =
      second_halt.wait_for(timeout) == std::future_status::ready;
  const NodeStatus status_during_cleanup = tree.rootNode()->status();
  release.set_value();
  second_halt.get();
  first_halt.get();

  EXPECT_TRUE(returned_during_cleanup);
  EXPECT_EQ(status_during_cleanup, NodeStatus::RUNNING);
  EXPECT_EQ(cleanup_halts, 0);
  EXPECT_EQ(tree.rootNode()->status(), NodeStatus::IDLE);
}
