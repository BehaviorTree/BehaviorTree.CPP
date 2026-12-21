#include "test_helper.hpp"

#include "behaviortree_cpp/basic_types.h"
#include "behaviortree_cpp/bt_factory.h"

#include <chrono>
#include <string>

#include <gtest/gtest.h>

using namespace BT;

const std::string xml_text_check = R"(

  <root BTCPP_format="4" >
    <BehaviorTree ID="Check">
      <Sequence>

        <Fallback>
          <WasEntryUpdated entry="A"/>
          <TestA/>
        </Fallback>

        <SkipUnlessUpdated entry="A">
          <TestB/>
        </SkipUnlessUpdated>

      </Sequence>
    </BehaviorTree>
  </root>)";

TEST(EntryUpdates, NoEntry)
{
  BehaviorTreeFactory factory;
  std::array<int, 2> counters{};
  RegisterTestTick(factory, "Test", counters);

  const std::string xml_text = R"(
    <root BTCPP_format="4" >
      <BehaviorTree ID="Main">
        <Sequence>
          <SubTree ID="Check" _autoremap="true"/>
        </Sequence>
      </BehaviorTree>
    </root>)";

  factory.registerBehaviorTreeFromText(xml_text_check);
  factory.registerBehaviorTreeFromText(xml_text);
  auto tree = factory.createTree("Main");
  const auto status = tree.tickWhileRunning();
  ASSERT_EQ(status, NodeStatus::SUCCESS);
  EXPECT_EQ(1, counters[0]);  // fallback!
  EXPECT_EQ(0, counters[1]);  // skipped
}

TEST(EntryUpdates, Initialized)
{
  BehaviorTreeFactory factory;
  std::array<int, 2> counters{};
  RegisterTestTick(factory, "Test", counters);

  const std::string xml_text = R"(
    <root BTCPP_format="4" >
      <BehaviorTree ID="Main">
        <Sequence>
          <Script code="A:=1;B:=1"/>
          <SubTree ID="Check" _autoremap="true"/>
        </Sequence>
      </BehaviorTree>
    </root>)";

  factory.registerBehaviorTreeFromText(xml_text_check);
  factory.registerBehaviorTreeFromText(xml_text);
  auto tree = factory.createTree("Main");
  const auto status = tree.tickWhileRunning();
  ASSERT_EQ(status, NodeStatus::SUCCESS);
  EXPECT_EQ(0, counters[0]);  // fallback!
  EXPECT_EQ(1, counters[1]);  // skipped
}

TEST(EntryUpdates, UpdateOnce)
{
  BehaviorTreeFactory factory;
  std::array<int, 2> counters{};
  RegisterTestTick(factory, "Test", counters);

  const std::string xml_text = R"(
    <root BTCPP_format="4" >
      <BehaviorTree ID="Main">
        <Sequence>
          <Script code="A:=1"/>
          <Repeat num_cycles="2" >
            <SubTree ID="Check" _autoremap="true"/>
          </Repeat>
        </Sequence>
      </BehaviorTree>
    </root>)";

  factory.registerBehaviorTreeFromText(xml_text_check);
  factory.registerBehaviorTreeFromText(xml_text);
  auto tree = factory.createTree("Main");
  const auto status = tree.tickWhileRunning();
  ASSERT_EQ(status, NodeStatus::SUCCESS);
  EXPECT_EQ(1, counters[0]);  // fallback!
  EXPECT_EQ(1, counters[1]);  // skipped
}

TEST(EntryUpdates, UpdateTwice)
{
  BehaviorTreeFactory factory;
  std::array<int, 2> counters{};
  RegisterTestTick(factory, "Test", counters);

  const std::string xml_text = R"(
    <root BTCPP_format="4" >
      <BehaviorTree ID="Main">
        <Repeat num_cycles="2" >
          <Sequence>
            <Script code="A:=1"/>
            <SubTree ID="Check" _autoremap="true"/>
          </Sequence>
        </Repeat>
      </BehaviorTree>
    </root>)";

  factory.registerBehaviorTreeFromText(xml_text_check);
  factory.registerBehaviorTreeFromText(xml_text);
  auto tree = factory.createTree("Main");
  const auto status = tree.tickWhileRunning();
  ASSERT_EQ(status, NodeStatus::SUCCESS);
  EXPECT_EQ(0, counters[0]);  // fallback!
  EXPECT_EQ(2, counters[1]);  // skipped
}

TEST(EntryUpdates, CloneIntoNewEntry)
{
  BehaviorTreeFactory factory;
  std::array<int, 2> counters{};
  RegisterTestTick(factory, "Test", counters);
  factory.registerBehaviorTreeFromText(xml_text_check);

  auto source = Blackboard::create();
  source->set("A", 41);
  source->set("A", 42);
  auto destination = Blackboard::create();
  auto tree = factory.createTree("Check", destination);
  ASSERT_FALSE(destination->getEntry("A"));

  const auto before_clone = std::chrono::steady_clock::now().time_since_epoch();
  source->cloneInto(*destination);
  const auto cloned = destination->getStamped<int>("A");
  ASSERT_TRUE(cloned);
  EXPECT_EQ(cloned->value, 42);
  EXPECT_EQ(cloned->stamp.seq, 1);
  EXPECT_GE(cloned->stamp.time, before_clone);
  EXPECT_EQ(tree.tickWhileRunning(), NodeStatus::SUCCESS);
  EXPECT_EQ(counters[0], 0);
  EXPECT_EQ(counters[1], 1);

  EXPECT_EQ(tree.tickWhileRunning(), NodeStatus::SUCCESS);
  EXPECT_EQ(counters[0], 1);
  EXPECT_EQ(counters[1], 1);

  source->cloneInto(*destination);
  EXPECT_EQ(tree.tickWhileRunning(), NodeStatus::SUCCESS);
  EXPECT_EQ(counters[0], 1);
  EXPECT_EQ(counters[1], 2);
  EXPECT_EQ(destination->getStamped<int>("A")->stamp.seq, 2);
}

TEST(EntryUpdates, CloneIntoUninitializedEntry)
{
  BehaviorTreeFactory factory;
  std::array<int, 2> counters{};
  RegisterTestTick(factory, "Test", counters);
  factory.registerBehaviorTreeFromText(xml_text_check);

  auto source = Blackboard::create();
  source->createEntry("A", TypeInfo::Create<int>());
  auto destination = Blackboard::create();
  auto tree = factory.createTree("Check", destination);
  source->cloneInto(*destination);

  EXPECT_FALSE(destination->getStamped<int>("A"));
  EXPECT_EQ(tree.tickWhileRunning(), NodeStatus::SUCCESS);
  EXPECT_EQ(counters[0], 1);
  EXPECT_EQ(counters[1], 0);
}
