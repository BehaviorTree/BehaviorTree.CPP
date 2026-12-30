#include "behaviortree_cpp/bt_factory.h"
#include "behaviortree_cpp/control_node.h"

#include <stdexcept>

#include <gtest/gtest.h>

using BT::NodeStatus;

namespace
{
// RUNNING until halted, and its onHalted() throws. Counts the halts.
class ThrowOnHalt : public BT::StatefulActionNode
{
public:
  ThrowOnHalt(const std::string& name, const BT::NodeConfig& config, int* halts)
    : StatefulActionNode(name, config), halts_(halts)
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
    (*halts_)++;
    throw std::runtime_error("halt failed");
  }

private:
  int* halts_;
};

// Ticks its only child and halts it on request through haltChild().
class HaltsChild : public BT::ControlNode
{
public:
  HaltsChild(const std::string& name, const BT::NodeConfig& config)
    : ControlNode(name, config)
  {}
  static BT::PortsList providedPorts()
  {
    return {};
  }
  NodeStatus tick() override
  {
    setStatus(NodeStatus::RUNNING);
    return children_nodes_[0]->executeTick();
  }
  void halt() override
  {
    haltChild(0);
    resetStatus();
  }
};
}  // namespace

// A child whose halt() throws must not stay RUNNING, or the next haltChild()
// halts it again and throws a second time.
TEST(ControlNodeHaltChild, ThrowingHaltIsNotRepeated)
{
  int halts = 0;
  BT::BehaviorTreeFactory factory;
  factory.registerNodeType<ThrowOnHalt>("ThrowOnHalt", &halts);
  factory.registerNodeType<HaltsChild>("HaltsChild");
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <HaltsChild><ThrowOnHalt/></HaltsChild>
    </BehaviorTree></root>)");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  auto* node = dynamic_cast<HaltsChild*>(tree.rootNode());
  EXPECT_THROW(node->halt(), std::runtime_error);
  EXPECT_EQ(halts, 1);
  EXPECT_NO_THROW(node->halt());
  EXPECT_EQ(halts, 1);
  EXPECT_EQ(tree.subtrees[0]->nodes[1]->status(), NodeStatus::IDLE);
}

namespace
{
// Built-in parents halt their children via resetChildren()/resetChild(), not
// haltChild(): the failed child must end up IDLE there too.
void checkBuiltinParentThrowingHalt(const char* body)
{
  int halts = 0;
  BT::BehaviorTreeFactory factory;
  factory.registerNodeType<ThrowOnHalt>("ThrowOnHalt", &halts);
  auto tree =
      factory.createTreeFromText(std::string(R"(<root BTCPP_format="4"><BehaviorTree>)") +
                                 body + "</BehaviorTree></root>");

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_ANY_THROW(tree.haltTree());
  EXPECT_EQ(halts, 1);
  for(const auto& node : tree.subtrees[0]->nodes)
  {
    EXPECT_EQ(node->status(), NodeStatus::IDLE) << node->name();
  }
  EXPECT_NO_THROW(tree.haltTree());
  EXPECT_EQ(halts, 1);
  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_THROW(tree.haltTree(), std::runtime_error);
  EXPECT_EQ(halts, 2);
  // ~Tree() calls haltTree() again: it must not throw (-> terminate).
}
}  // namespace

TEST(ControlNodeHaltChild, ThrowingHaltInSequence)
{
  checkBuiltinParentThrowingHalt("<Sequence><ThrowOnHalt/></Sequence>");
}

TEST(ControlNodeHaltChild, ThrowingHaltInRetryDecorator)
{
  checkBuiltinParentThrowingHalt(
      R"(<RetryUntilSuccessful num_attempts="3"><ThrowOnHalt/></RetryUntilSuccessful>)");
}

namespace
{
// RUNNING until halted. Records what isHaltRequested() returns in each callback.
class RecordHaltRequested : public BT::StatefulActionNode
{
public:
  RecordHaltRequested(const std::string& name, const BT::NodeConfig& config)
    : StatefulActionNode(name, config)
  {}
  static BT::PortsList providedPorts()
  {
    return {};
  }
  NodeStatus onStart() override
  {
    in_on_start = isHaltRequested();
    return NodeStatus::RUNNING;
  }
  NodeStatus onRunning() override
  {
    in_on_running = isHaltRequested();
    return NodeStatus::RUNNING;
  }
  void onHalted() override
  {
    in_on_halted = isHaltRequested();
  }

  bool in_on_start = false;
  bool in_on_running = false;
  bool in_on_halted = false;
};
}  // namespace

// The halt of a previous execution must not be reported to the next one:
// isHaltRequested() used to return true forever after the first halt().
TEST(StatefulActionNode, HaltRequestIsClearedOnRestart)
{
  BT::BehaviorTreeFactory factory;
  factory.registerNodeType<RecordHaltRequested>("RecordHaltRequested");
  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4"><BehaviorTree>
      <RecordHaltRequested/>
    </BehaviorTree></root>)");
  auto* node = dynamic_cast<RecordHaltRequested*>(tree.rootNode());
  ASSERT_NE(node, nullptr);

  // haltTree() halts all the nodes, also the ones that never started.
  tree.haltTree();

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_FALSE(node->in_on_start);
  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_FALSE(node->in_on_running);
  EXPECT_FALSE(node->isHaltRequested());

  // Halted while RUNNING: the request is visible until the node starts again.
  tree.haltTree();
  EXPECT_TRUE(node->in_on_halted);
  EXPECT_TRUE(node->isHaltRequested());

  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_FALSE(node->in_on_start);
  EXPECT_EQ(tree.tickOnce(), NodeStatus::RUNNING);
  EXPECT_FALSE(node->in_on_running);
  EXPECT_FALSE(node->isHaltRequested());
}
