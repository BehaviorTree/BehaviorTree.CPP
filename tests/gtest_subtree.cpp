#include "test_helper.hpp"

#include "behaviortree_cpp/bt_factory.h"
#include "behaviortree_cpp/xml_parsing.h"

#include <set>
#include <tuple>

#include <gtest/gtest.h>

#include "../sample_nodes/dummy_nodes.h"
#include "../sample_nodes/movebase_node.h"

using namespace BT;

TEST(SubTree, SiblingPorts_Issue_72)
{
  static const char* xml_text = R"(

<root BTCPP_format="4" main_tree_to_execute="MainTree" >

    <BehaviorTree ID="MainTree">
        <Sequence>
            <Script code = " myParam = 'hello' " />
            <SubTree ID="mySubtree" param="{myParam}" />
            <Script code = " myParam = 'world' " />
            <SubTree ID="mySubtree" param="{myParam}" />
        </Sequence>
    </BehaviorTree>

    <BehaviorTree ID="mySubtree">
            <SaySomething message="{param}" />
    </BehaviorTree>
</root> )";

  BehaviorTreeFactory factory;
  factory.registerNodeType<DummyNodes::SaySomething>("SaySomething");

  Tree tree = factory.createTreeFromText(xml_text);

  for(auto& subtree : tree.subtrees)
  {
    subtree->blackboard->debugMessage();
    std::cout << "-----" << std::endl;
  }

  auto status = tree.tickWhileRunning();
  ASSERT_EQ(status, NodeStatus::SUCCESS);
  ASSERT_EQ(tree.subtrees.size(), 3);
}

class CopyPorts : public BT::SyncActionNode
{
public:
  CopyPorts(const std::string& name, const BT::NodeConfig& config)
    : BT::SyncActionNode(name, config)
  {}

  BT::NodeStatus tick() override
  {
    auto msg = getInput<std::string>("in");
    if(!msg)
    {
      throw BT::RuntimeError("missing required input [message]: ", msg.error());
    }
    setOutput("out", msg.value());
    return BT::NodeStatus::SUCCESS;
  }

  static BT::PortsList providedPorts()
  {
    return { BT::InputPort<std::string>("in"), BT::OutputPort<std::string>("out") };
  }
};

TEST(SubTree, GoodRemapping)
{
  static const char* xml_text = R"(

<root BTCPP_format="4" main_tree_to_execute="MainTree">

    <BehaviorTree ID="MainTree">
        <Sequence>
            <Script code = " thoughts = 'hello' " />
            <SubTree ID="CopySubtree" in_arg="{thoughts}" out_arg="{greetings}"/>
            <SaySomething  message="{greetings}" />
        </Sequence>
    </BehaviorTree>

    <BehaviorTree ID="CopySubtree">
            <CopyPorts in="{in_arg}" out="{out_arg}"/>
    </BehaviorTree>
</root> )";

  BehaviorTreeFactory factory;
  factory.registerNodeType<DummyNodes::SaySomething>("SaySomething");
  factory.registerNodeType<CopyPorts>("CopyPorts");

  Tree tree = factory.createTreeFromText(xml_text);

  auto status = tree.tickWhileRunning();
  ASSERT_EQ(status, NodeStatus::SUCCESS);
}

TEST(SubTree, BadRemapping)
{
  BehaviorTreeFactory factory;
  factory.registerNodeType<DummyNodes::SaySomething>("SaySomething");
  factory.registerNodeType<CopyPorts>("CopyPorts");

  static const char* xml_text_bad_in = R"(
<root BTCPP_format="4" >

    <BehaviorTree ID="MainTree">
        <Sequence>
            <Script code = " thoughts='hello' " />
            <SubTree ID="CopySubtree" out_arg="{greetings}"/>
            <SaySomething  message="{greetings}" />
        </Sequence>
    </BehaviorTree>

    <BehaviorTree ID="CopySubtree">
            <CopyPorts in="{in_arg}" out="{out_arg}"/>
    </BehaviorTree>
</root> )";

  factory.registerBehaviorTreeFromText(xml_text_bad_in);
  Tree tree_bad_in = factory.createTree("MainTree");
  EXPECT_ANY_THROW(tree_bad_in.tickWhileRunning());

  static const char* xml_text_bad_out = R"(
<root BTCPP_format="4" >

    <BehaviorTree ID="MainTree">
        <Sequence>
            <Script code = " thoughts='hello' " />
            <SubTree ID="CopySubtree" in_arg="{thoughts}"/>
            <SaySomething  message="{greetings}" />
        </Sequence>
    </BehaviorTree>

    <BehaviorTree ID="CopySubtree">
            <CopyPorts in="{in_arg}" out="{out_arg}"/>
    </BehaviorTree>
</root> )";

  factory.registerBehaviorTreeFromText(xml_text_bad_out);
  Tree tree_bad_out = factory.createTree("MainTree");
  EXPECT_ANY_THROW(tree_bad_out.tickWhileRunning());
}

TEST(SubTree, SubtreePlusA)
{
  static const char* xml_text = R"(

<root BTCPP_format="4" >

    <BehaviorTree ID="MainTree">
        <Sequence>
            <Script code = "myParam = 'Hello' " />
            <SubTree ID="mySubtree" param="{myParam}" />
            <SubTree ID="mySubtree" param="World" />
            <Script code = "param = 'Auto remapped' " />
            <SubTree ID="mySubtree" _autoremap="1"  />
        </Sequence>
    </BehaviorTree>

    <BehaviorTree ID="mySubtree">
            <SaySomething message="{param}" />
    </BehaviorTree>
</root> )";

  BehaviorTreeFactory factory;
  factory.registerNodeType<DummyNodes::SaySomething>("SaySomething");

  factory.registerBehaviorTreeFromText(xml_text);
  Tree tree = factory.createTree("MainTree");

  auto status = tree.tickWhileRunning();
  ASSERT_EQ(status, NodeStatus::SUCCESS);
}

TEST(SubTree, SubtreePlusB)
{
  static const char* xml_text = R"(

<root BTCPP_format="4" >

    <BehaviorTree ID="MainTree">
        <Sequence>
            <Script code = "myParam = 'Hello World'; param3='Auto remapped' " />
            <SubTree ID="mySubtree" _autoremap="1" param1="{myParam}" param2="Straight Talking" />
        </Sequence>
    </BehaviorTree>

    <BehaviorTree ID="mySubtree">
        <Sequence>
            <SaySomething message="{param1}" />
            <SaySomething message="{param2}" />
            <SaySomething message="{param3}" />
        </Sequence>
    </BehaviorTree>
</root> )";

  BehaviorTreeFactory factory;
  factory.registerNodeType<DummyNodes::SaySomething>("SaySomething");

  factory.registerBehaviorTreeFromText(xml_text);
  Tree tree = factory.createTree("MainTree");

  auto status = tree.tickWhileRunning();
  ASSERT_EQ(status, NodeStatus::SUCCESS);
}

class ReadInConstructor : public BT::SyncActionNode
{
public:
  ReadInConstructor(const std::string& name, const BT::NodeConfig& config)
    : BT::SyncActionNode(name, config)
  {
    auto msg = getInput<std::string>("message");
    if(!msg)
    {
      throw BT::RuntimeError("missing required input [message]: ", msg.error());
    }
  }

  BT::NodeStatus tick() override
  {
    return BT::NodeStatus::SUCCESS;
  }
  static BT::PortsList providedPorts()
  {
    return { BT::InputPort<std::string>("message") };
  }
};

TEST(SubTree, SubtreePlusD)
{
  BT::NodeConfig config;
  config.blackboard = BT::Blackboard::create();
  static const char* xml_text = R"(

<root BTCPP_format="4" >

    <BehaviorTree ID="MainTree">
        <Sequence>
            <SubTree ID="mySubtree" _autoremap="1"/>
        </Sequence>
    </BehaviorTree>
    <BehaviorTree ID="mySubtree">
            <ReadInConstructor message="{message}" />
    </BehaviorTree>
</root> )";

  BT::BehaviorTreeFactory factory;
  factory.registerNodeType<ReadInConstructor>("ReadInConstructor");
  config.blackboard->set("message", "hello");

  factory.registerBehaviorTreeFromText(xml_text);
  Tree tree = factory.createTree("MainTree", config.blackboard);

  auto status = tree.tickWhileRunning();
  ASSERT_EQ(status, BT::NodeStatus::SUCCESS);
}

// TODO: only explicit remapping work, autoremapping fails
TEST(SubTree, ScriptRemap)
{
  static const char* xml_text = R"(

<root BTCPP_format="4" >

    <BehaviorTree ID="MainTree">
        <Sequence>
            <Script code = "value:=0" />
            <SubTree ID="mySubtree" value="{value}"  />
        </Sequence>
    </BehaviorTree>

    <BehaviorTree ID="mySubtree">
        <Script code = "value:=1" />
    </BehaviorTree>
</root> )";

  BT::BehaviorTreeFactory factory;
  factory.registerBehaviorTreeFromText(xml_text);

  Tree tree = factory.createTree("MainTree");
  tree.tickOnce();

  ASSERT_EQ(tree.subtrees[1]->blackboard->get<int>("value"), 1);
  ASSERT_EQ(tree.subtrees[0]->blackboard->get<int>("value"), 1);
}

class ModifyPose : public BT::SyncActionNode
{
public:
  // Any TreeNode with ports must have a constructor with this signature
  ModifyPose(const std::string& name, const BT::NodeConfig& config)
    : SyncActionNode(name, config)
  {}

  static BT::PortsList providedPorts()
  {
    return { BT::BidirectionalPort<Pose2D>("pose") };
  }

  BT::NodeStatus tick() override
  {
    Pose2D pose;
    getInput("pose", pose);
    pose.theta *= 2;
    setOutput("pose", pose);
    return NodeStatus::SUCCESS;
  }
};

TEST(SubTree, StringConversions_Issue530)
{
  const char* xml_text = R"(
<root BTCPP_format="4" >
  <BehaviorTree ID="MainTree">
    <Sequence>
      <Script code=" pose:='1;2;3' "/>
      <ModifyPose pose="{pose}"/>
      <Script code=" pose:='1;2;3' "/>
    </Sequence>
  </BehaviorTree>
</root>
)";

  BT::BehaviorTreeFactory factory;
  factory.registerNodeType<ModifyPose>("ModifyPose");
  factory.registerBehaviorTreeFromText(xml_text);
  Tree tree = factory.createTree("MainTree");
  tree.tickOnce();
}

class NaughtyNav2Node : public BT::SyncActionNode
{
public:
  NaughtyNav2Node(const std::string& name, const BT::NodeConfiguration& config)
    : BT::SyncActionNode(name, config)
  {
    std::cout << "CTOR:" << config.blackboard->get<std::string>("ros_node") << std::endl;
  }

  BT::NodeStatus tick() override
  {
    std::cout << "tick:" << config().blackboard->get<std::string>("ros_node")
              << std::endl;
    return BT::NodeStatus::SUCCESS;
  }
  static BT::PortsList providedPorts()
  {
    return {};
  }
};

TEST(SubTree, SubtreeNav2_Issue563)
{
  static const char* xml_text = R"(
<root BTCPP_format="4" >

    <BehaviorTree ID="Tree1">
      <Sequence>
        <SetBlackboard output_key="the_message" value="hello world"/>
        <SubTree ID="Tree2" _autoremap="true"/>
        <SaySomething message="{reply}" />
      </Sequence>
    </BehaviorTree>

    <BehaviorTree ID="Tree2">
        <SubTree ID="Tree3" _autoremap="true"/>
    </BehaviorTree>

    <BehaviorTree ID="Tree3">
        <SubTree ID="Talker" _autoremap="true"/>
    </BehaviorTree>

    <BehaviorTree ID="Talker">
      <Sequence>
        <SaySomething message="{the_message}" />
        <Script code=" reply:='done' "/>
        <NaughtyNav2Node/>
      </Sequence>
    </BehaviorTree>

</root>)";

  BehaviorTreeFactory factory;
  factory.registerNodeType<DummyNodes::SaySomething>("SaySomething");
  factory.registerNodeType<NaughtyNav2Node>("NaughtyNav2Node");

  factory.registerBehaviorTreeFromText(xml_text);

  auto blackboard = BT::Blackboard::create();
  blackboard->set<std::string>("ros_node", "nav2_shouldnt_do_this");

  Tree tree = factory.createTree("Tree1", blackboard);

  auto ret = tree.tickOnce();
  ASSERT_EQ(ret, NodeStatus::SUCCESS);
}

TEST(SubTree, SubtreeNav2_Issue724)
{
  static const char* xml_text = R"(
<root BTCPP_format="4" >

    <BehaviorTree ID="Tree1">
      <Sequence>
        <SubTree ID="Tree2" ros_node="{ros_node}"/>
      </Sequence>
    </BehaviorTree>

    <BehaviorTree ID="Tree2">
        <SubTree ID="Tree3" ros_node="{ros_node}"/>
    </BehaviorTree>

    <BehaviorTree ID="Tree3">
        <SubTree ID="Talker" ros_node="{ros_node}"/>
    </BehaviorTree>

    <BehaviorTree ID="Talker">
      <Sequence>
        <NaughtyNav2Node/>
      </Sequence>
    </BehaviorTree>

</root>)";

  BehaviorTreeFactory factory;
  factory.registerNodeType<NaughtyNav2Node>("NaughtyNav2Node");

  factory.registerBehaviorTreeFromText(xml_text);

  auto blackboard = BT::Blackboard::create();
  blackboard->set<std::string>("ros_node", "nav2_shouldnt_do_this");

  Tree tree = factory.createTree("Tree1", blackboard);

  auto ret = tree.tickOnce();
  ASSERT_EQ(ret, NodeStatus::SUCCESS);
}

TEST(SubTree, SubtreeIssue592)
{
  static const char* xml_text = R"(
<root BTCPP_format="4" >

  <BehaviorTree ID="Outer_Tree">
    <Sequence>
      <Script code="variable := 'test'"/>
      <Script code="var := 'test'"/>
      <SubTree ID="Inner_Tree" _autoremap="false" variable="{var}" />
      <SubTree ID="Inner_Tree" _autoremap="true"/>
    </Sequence>
  </BehaviorTree>

  <BehaviorTree ID="Inner_Tree">
    <Sequence>
      <TestA _skipIf="variable != 'test'"/>
    </Sequence>
  </BehaviorTree>

</root>)";

  BehaviorTreeFactory factory;
  std::array<int, 1> counters{};
  RegisterTestTick(factory, "Test", counters);

  factory.registerBehaviorTreeFromText(xml_text);
  Tree tree = factory.createTree("Outer_Tree");

  auto ret = tree.tickWhileRunning();
  ASSERT_EQ(ret, NodeStatus::SUCCESS);
  ASSERT_EQ(counters[0], 2);
}

TEST(SubTree, Issue623_String_to_Pose2d)
{
  // clang-format off

  static const char* xml_text = R"(
<root main_tree_to_execute="Test" BTCPP_format="4">

  <BehaviorTree ID="Test">
    <ReactiveSequence name="MainSequence">
      <SubTree name="Visit2" ID="Visit2" tl1="1;2;3"/>
    </ReactiveSequence>
  </BehaviorTree>

  <BehaviorTree ID="Visit2">
    <Sequence name="Visit2MainSequence">
      <Action name="MoveBase" ID="MoveBase" goal="{tl1}"/>
    </Sequence>
  </BehaviorTree>
</root>
 )";

  // clang-format on

  BehaviorTreeFactory factory;
  factory.registerNodeType<MoveBaseAction>("MoveBase");
  auto tree = factory.createTreeFromText(xml_text);
  tree.tickWhileRunning();
}

class Assert : public BT::SyncActionNode
{
public:
  Assert(const std::string& name, const BT::NodeConfiguration& config)
    : BT::SyncActionNode(name, config)
  {}

  static BT::PortsList providedPorts()
  {
    return { BT::InputPort<bool>("condition") };
  }

private:
  virtual BT::NodeStatus tick() override
  {
    if(getInput<bool>("condition").value())
      return BT::NodeStatus::SUCCESS;
    else
      return BT::NodeStatus::FAILURE;
  }
};

TEST(SubTree, Issue653_SetBlackboard)
{
  // clang-format off

  static const char* xml_text = R"(
<root main_tree_to_execute = "MainTree" BTCPP_format="4">
  <BehaviorTree ID="MainTree">
    <Sequence>
      <SubTree ID="Init" test="{test}" />
      <Assert condition="{test}" />
    </Sequence>
  </BehaviorTree>

  <BehaviorTree ID="Init">
    <SetBlackboard output_key="test" value="true"/>
  </BehaviorTree>
</root>
 )";

  // clang-format on

  BehaviorTreeFactory factory;
  factory.registerNodeType<Assert>("Assert");
  auto tree = factory.createTreeFromText(xml_text);
  tree.tickWhileRunning();
}

TEST(SubTree, SubtreeModels)
{
  // clang-format off

  static const char* xml_text = R"(
<root main_tree_to_execute = "MainTree" BTCPP_format="4">
  <TreeNodesModel>
    <SubTree ID="MySub">
      <input_port name="in_value" default="42"/>
      <input_port name="in_name"/>
      <output_port name="out_result" default="{output}"/>
      <output_port name="out_state"/>
    </SubTree>
  </TreeNodesModel>

  <BehaviorTree ID="MainTree">
    <Sequence>
      <Script code="my_name:= 'john' "/>
      <SubTree ID="MySub" in_name="{my_name}"  out_state="{my_state}"/>
      <ScriptCondition code=" output==69 && my_state=='ACTIVE' " />
    </Sequence>
  </BehaviorTree>

  <BehaviorTree ID="MySub">
    <Sequence>
      <ScriptCondition code="in_name=='john' && in_value==42" />
      <Script code="out_result:=69; out_state:='ACTIVE'" />
    </Sequence>
  </BehaviorTree>
</root>
 )";

  // clang-format on

  BehaviorTreeFactory factory;
  auto tree = factory.createTreeFromText(xml_text);
  tree.tickWhileRunning();
}

TEST(SubTree, SubtreeModelDefault)
{
  // clang-format off

  static const char* xml_text = R"(
<root main_tree_to_execute = "MainTree" BTCPP_format="4">
  <TreeNodesModel>
    <SubTree ID="MySub">
      <input_port name="in_value" default="42"/>
    </SubTree>
  </TreeNodesModel>

  <BehaviorTree ID="MainTree">
    <Sequence>
      <SubTree ID="MySub" />
    </Sequence>
  </BehaviorTree>

  <BehaviorTree ID="MySub">
    <Sequence>
      <ScriptCondition code="in_value==42" />
    </Sequence>
  </BehaviorTree>
</root>
 )";

  // clang-format on

  BehaviorTreeFactory factory;
  auto tree = factory.createTreeFromText(xml_text);
  tree.tickWhileRunning();
}

TEST(SubTree, SubtreeModelDefaultWithAutoremap)
{
  // clang-format off

  static const char* xml_text = R"(
<root main_tree_to_execute = "MainTree" BTCPP_format="4">
  <TreeNodesModel>
    <SubTree ID="MySub">
      <input_port name="in_value" default="42"/>
    </SubTree>
  </TreeNodesModel>

  <BehaviorTree ID="MainTree">
    <Sequence>
      <SubTree ID="MySub" _autoremap="true" />
    </Sequence>
  </BehaviorTree>

  <BehaviorTree ID="MySub">
    <Sequence>
      <ScriptCondition code="in_value==42" />
    </Sequence>
  </BehaviorTree>
</root>
 )";

  // clang-format on

  BehaviorTreeFactory factory;
  auto tree = factory.createTreeFromText(xml_text);
  tree.tickWhileRunning();
}

// With _autoremap, a parent key of the same name wins over the model default
// (#1271), and the default stays local to the SubTree.
TEST(SubTree, SubtreeModelDefaultWithAutoremapParentWins)
{
  static const char* xml_text = R"(
<root main_tree_to_execute="MainTree" BTCPP_format="4">
  <TreeNodesModel>
    <SubTree ID="MySub">
      <input_port name="in_value" default="42"/>
      <input_port name="other" default="43"/>
    </SubTree>
  </TreeNodesModel>

  <BehaviorTree ID="MainTree">
    <SubTree ID="MySub" _autoremap="true" />
  </BehaviorTree>

  <BehaviorTree ID="MySub">
    <ScriptCondition code="in_value==7 &amp;&amp; other==43" />
  </BehaviorTree>
</root>)";

  BehaviorTreeFactory factory;
  auto root_bb = Blackboard::create();
  root_bb->set("in_value", 7);
  auto tree = factory.createTreeFromText(xml_text, root_bb);
  EXPECT_EQ(tree.tickWhileRunning(), NodeStatus::SUCCESS);
  EXPECT_FALSE(root_bb->getEntry("other"));
}

// Deliberate creation-time rule (#1271): the model default is applied only if no
// entry named "in_value" exists in the parent blackboard chain when the tree is
// CREATED. A key written later (here by a Script) does not win; to make the parent
// value win, set the key in the blackboard before createTree (see test above).
TEST(SubTree, SubtreeModelDefaultWithAutoremapCreationTimeRule)
{
  static const char* xml_text = R"(
<root main_tree_to_execute="MainTree" BTCPP_format="4">
  <TreeNodesModel>
    <SubTree ID="MySub">
      <input_port name="in_value" default="42"/>
    </SubTree>
  </TreeNodesModel>

  <BehaviorTree ID="MainTree">
    <Sequence>
      <Script code="in_value:=7" />
      <SubTree ID="MySub" _autoremap="true" />
    </Sequence>
  </BehaviorTree>

  <BehaviorTree ID="MySub">
    <ScriptCondition code="in_value==42" />
  </BehaviorTree>
</root>)";

  BehaviorTreeFactory factory;
  auto tree = factory.createTreeFromText(xml_text);
  EXPECT_EQ(tree.tickWhileRunning(), NodeStatus::SUCCESS);
}

TEST(SubTree, EmptyModelDefaultIsNotMandatory)
{
  // clang-format off

  // default="" declares a default, so the port may be omitted.
  static const char* empty_default = R"(
<root main_tree_to_execute="MainTree" BTCPP_format="4">
  <TreeNodesModel>
    <SubTree ID="Child">
      <input_port name="note" default=""/>
    </SubTree>
  </TreeNodesModel>

  <BehaviorTree ID="MainTree">
    <SubTree ID="Child"/>
  </BehaviorTree>

  <BehaviorTree ID="Child">
    <ScriptCondition code="note==''"/>
  </BehaviorTree>
</root>
)";

  // Without a default the port stays mandatory.
  static const char* no_default = R"(
<root main_tree_to_execute="MainTree" BTCPP_format="4">
  <TreeNodesModel>
    <SubTree ID="Child">
      <input_port name="note"/>
    </SubTree>
  </TreeNodesModel>

  <BehaviorTree ID="MainTree">
    <SubTree ID="Child"/>
  </BehaviorTree>

  <BehaviorTree ID="Child">
    <AlwaysSuccess/>
  </BehaviorTree>
</root>
)";

  // clang-format on

  BehaviorTreeFactory factory;
  auto tree = factory.createTreeFromText(empty_default);
  EXPECT_EQ(tree.tickWhileRunning(), NodeStatus::SUCCESS);

  BehaviorTreeFactory no_default_factory;
  EXPECT_THROW((void)no_default_factory.createTreeFromText(no_default), RuntimeError);
}

class PrintToConsole : public BT::SyncActionNode
{
public:
  PrintToConsole(const std::string& name, const BT::NodeConfiguration& config,
                 std::vector<std::string>* console)
    : BT::SyncActionNode(name, config), console_(console)
  {}

  static BT::PortsList providedPorts()
  {
    return { BT::InputPort<std::string>("message") };
  }

private:
  virtual BT::NodeStatus tick() override
  {
    if(auto res = getInput<std::string>("message"))
    {
      console_->push_back(res.value());
      return BT::NodeStatus::SUCCESS;
    }
    else
      return BT::NodeStatus::FAILURE;
  }
  std::vector<std::string>* console_;
};

TEST(SubTree, RemappingIssue696)
{
  // clang-format off

  static const char* xml_text = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="Subtree1">\n"
      <Sequence>
        <PrintToConsole message="{msg1}"/>
        <PrintToConsole message="{msg2}"/>
      </Sequence>
    </BehaviorTree>

    <BehaviorTree ID="Subtree2">
      <Sequence>
        <SubTree ID="Subtree1" msg1="foo1" _autoremap="true"/>
        <SubTree ID="Subtree1" msg1="foo2" _autoremap="true"/>
      </Sequence>
    </BehaviorTree>

    <BehaviorTree ID="MainTree">
      <SubTree ID="Subtree2" msg2="bar"/>
    </BehaviorTree>
  </root>
 )";

  // clang-format on

  BehaviorTreeFactory factory;
  std::vector<std::string> console;
  factory.registerNodeType<PrintToConsole>("PrintToConsole", &console);

  factory.registerBehaviorTreeFromText(xml_text);
  auto tree = factory.createTree("MainTree");
  tree.tickWhileRunning();

  ASSERT_EQ(console.size(), 4);
  ASSERT_EQ(console[0], "foo1");
  ASSERT_EQ(console[1], "bar");
  ASSERT_EQ(console[2], "foo2");
  ASSERT_EQ(console[3], "bar");
}

TEST(SubTree, PrivateAutoRemapping)
{
  // clang-format off

  static const char* xml_text = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="Subtree">\n"
      <Sequence>
        <SetBlackboard output_key="public_value"   value="hello"/>
        <SetBlackboard output_key="_private_value" value="world"/>
      </Sequence>
    </BehaviorTree>

    <BehaviorTree ID="MainTree">
      <Sequence>
        <SubTree ID="Subtree" _autoremap="true"/>
        <PrintToConsole message="{public_value}"/>
        <PrintToConsole message="{_private_value}"/>
      </Sequence>
    </BehaviorTree>
  </root>
 )";

  // clang-format on
  BehaviorTreeFactory factory;
  std::vector<std::string> console;
  factory.registerNodeType<PrintToConsole>("PrintToConsole", &console);

  factory.registerBehaviorTreeFromText(xml_text);
  auto tree = factory.createTree("MainTree");
  const auto res = tree.tickWhileRunning();

  // should fail because _private_value is not autoremapped
  ASSERT_EQ(res, BT::NodeStatus::FAILURE);
  ASSERT_EQ(console.size(), 1);
  ASSERT_EQ(console[0], "hello");
}

TEST(SubTree, SubtreeNameNotRegistered)
{
  // clang-format off

  static const char* xml_text = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="PrintToConsole">\n"
      <Sequence>
        <PrintToConsole message="world"/>
      </Sequence>
    </BehaviorTree>

    <BehaviorTree ID="MainTree">
      <Sequence>
        <PrintToConsole message="hello"/>
        <SubTree ID="PrintToConsole"/>
      </Sequence>
    </BehaviorTree>
  </root>
 )";

  // clang-format on
  BehaviorTreeFactory factory;
  std::vector<std::string> console;
  factory.registerNodeType<PrintToConsole>("PrintToConsole", &console);

  ASSERT_ANY_THROW(auto tree = factory.createTreeFromText(xml_text));
  ASSERT_ANY_THROW(factory.registerBehaviorTreeFromText(xml_text));
}

TEST(SubTree, RecursiveSubtree)
{
  // clang-format off

  static const char* xml_text = R"(
  <root BTCPP_format="4" >
      <BehaviorTree ID="MainTree">
         <Sequence name="root">
             <AlwaysSuccess/>
             <SubTree ID="MainTree" />
         </Sequence>
      </BehaviorTree>
  </root>
 )";

  // clang-format on
  BehaviorTreeFactory factory;

  ASSERT_ANY_THROW(auto tree = factory.createTreeFromText(xml_text));
}

TEST(SubTree, RecursiveCycle)
{
  // clang-format off

  static const char* xml_text = R"(
  <root BTCPP_format="4" main_tree_to_execute="MainTree">
      <BehaviorTree ID="MainTree">
         <Sequence name="root">
             <AlwaysSuccess/>
             <SubTree ID="TreeA" />
         </Sequence>
      </BehaviorTree>

      <BehaviorTree ID="TreeA">
         <Sequence name="root">
             <AlwaysSuccess/>
             <SubTree ID="TreeB" />
         </Sequence>
      </BehaviorTree>

      <BehaviorTree ID="TreeB">
         <Sequence name="root">
             <AlwaysSuccess/>
             <SubTree ID="MainTree" />
         </Sequence>
      </BehaviorTree>
  </root>
 )";

  // clang-format on
  BehaviorTreeFactory factory;

  ASSERT_ANY_THROW(auto tree = factory.createTreeFromText(xml_text));
}

TEST(SubTree, SubstringTreeIDsAreNotRecursive)
{
  // Verify that tree IDs which are substrings of each other do NOT
  // incorrectly trigger the recursive cycle detection.
  // clang-format off

  static const char* xml_text = R"(
  <root BTCPP_format="4" main_tree_to_execute="Tree">
      <BehaviorTree ID="Tree">
         <SubTree ID="TreeABC" />
      </BehaviorTree>

      <BehaviorTree ID="TreeABC">
         <AlwaysSuccess/>
      </BehaviorTree>
  </root>
 )";

  // clang-format on
  BehaviorTreeFactory factory;

  ASSERT_NO_THROW(auto tree = factory.createTreeFromText(xml_text));
}

// Test for Groot2 issue #56: duplicate _fullpath when multiple subtrees have the same name
// https://github.com/BehaviorTree/Groot2/issues/56
//
// When two SubTree nodes in the same tree have the same "name" attribute,
// tree creation should fail with a clear error message.
TEST(SubTree, DuplicateSubTreeName_Groot2Issue56)
{
  // clang-format off
  static const char* xml_text = R"(
<root BTCPP_format="4" main_tree_to_execute="MainTree">
    <BehaviorTree ID="MainTree">
        <ParallelAll>
            <SubTree ID="Worker" name="my_worker"/>
            <SubTree ID="Worker" name="my_worker"/>
        </ParallelAll>
    </BehaviorTree>

    <BehaviorTree ID="Worker">
        <AlwaysSuccess name="do_work"/>
    </BehaviorTree>
</root>
)";
  // clang-format on

  BehaviorTreeFactory factory;

  // Should throw RuntimeError because of duplicate SubTree names
  ASSERT_THROW((void)factory.createTreeFromText(xml_text), RuntimeError);
}

// Additional test to verify the error message content
TEST(SubTree, DuplicateSubTreeName_ErrorMessage)
{
  // clang-format off
  static const char* xml_text = R"(
<root BTCPP_format="4" main_tree_to_execute="MainTree">
    <BehaviorTree ID="MainTree">
        <Sequence>
            <SubTree ID="Task" name="my_task"/>
            <SubTree ID="Task" name="my_task"/>
        </Sequence>
    </BehaviorTree>

    <BehaviorTree ID="Task">
        <AlwaysSuccess/>
    </BehaviorTree>
</root>
)";
  // clang-format on

  BehaviorTreeFactory factory;

  try
  {
    (void)factory.createTreeFromText(xml_text);
    FAIL() << "Expected RuntimeError to be thrown";
  }
  catch(const RuntimeError& e)
  {
    std::string msg = e.what();
    EXPECT_TRUE(msg.find("Duplicate SubTree path") != std::string::npos)
        << "Error message should mention 'Duplicate SubTree path'. Got: " << msg;
    EXPECT_TRUE(msg.find("my_task") != std::string::npos)
        << "Error message should mention the duplicate path 'my_task'. Got: " << msg;
  }
}

// The duplicate check covers the whole tree, so the message must not suggest
// that moving one SubTree under another parent fixes it.
TEST(SubTree, DuplicateSubTreeName_DifferentParents)
{
  // clang-format off
  static const char* xml_text = R"(
<root BTCPP_format="4" main_tree_to_execute="MainTree">
    <BehaviorTree ID="MainTree">
        <Fallback>
            <Sequence>
                <SubTree ID="Task" name="my_task"/>
            </Sequence>
            <Sequence>
                <SubTree ID="Task" name="my_task"/>
            </Sequence>
        </Fallback>
    </BehaviorTree>

    <BehaviorTree ID="Task">
        <AlwaysSuccess/>
    </BehaviorTree>
</root>
)";
  // clang-format on

  BehaviorTreeFactory factory;

  try
  {
    (void)factory.createTreeFromText(xml_text);
    FAIL() << "Expected RuntimeError to be thrown";
  }
  catch(const RuntimeError& e)
  {
    std::string msg = e.what();
    EXPECT_TRUE(msg.find("Duplicate SubTree path") != std::string::npos)
        << "Error message should mention 'Duplicate SubTree path'. Got: " << msg;
    EXPECT_TRUE(msg.find("same parent") == std::string::npos)
        << "Error message should not limit the rule to one parent. Got: " << msg;
  }
}

// Test that unique names under the same parent work correctly
TEST(SubTree, UniqueSubTreeNames_WorksCorrectly)
{
  // clang-format off
  static const char* xml_text = R"(
<root BTCPP_format="4" main_tree_to_execute="MainTree">
    <BehaviorTree ID="MainTree">
        <ParallelAll>
            <SubTree ID="Worker" name="worker_1"/>
            <SubTree ID="Worker" name="worker_2"/>
        </ParallelAll>
    </BehaviorTree>

    <BehaviorTree ID="Worker">
        <AlwaysSuccess name="do_work"/>
    </BehaviorTree>
</root>
)";
  // clang-format on

  BehaviorTreeFactory factory;
  Tree tree = factory.createTreeFromText(xml_text);

  // Verify paths are unique
  std::set<std::string> all_paths;
  tree.applyVisitor([&](TreeNode* node) {
    EXPECT_EQ(all_paths.count(node->fullPath()), 0);
    all_paths.insert(node->fullPath());
  });

  ASSERT_EQ(tree.subtrees.size(), 3);
  auto status = tree.tickWhileRunning();
  ASSERT_EQ(status, NodeStatus::SUCCESS);
}

// Test that omitting name attribute auto-generates unique paths
TEST(SubTree, NoNameAttribute_AutoGeneratesUniquePaths)
{
  // clang-format off
  static const char* xml_text = R"(
<root BTCPP_format="4" main_tree_to_execute="MainTree">
    <BehaviorTree ID="MainTree">
        <ParallelAll>
            <SubTree ID="Worker"/>
            <SubTree ID="Worker"/>
        </ParallelAll>
    </BehaviorTree>

    <BehaviorTree ID="Worker">
        <AlwaysSuccess name="do_work"/>
    </BehaviorTree>
</root>
)";
  // clang-format on

  BehaviorTreeFactory factory;
  Tree tree = factory.createTreeFromText(xml_text);

  // Verify paths are unique (auto-generated with UID)
  std::set<std::string> all_paths;
  tree.applyVisitor([&](TreeNode* node) {
    EXPECT_EQ(all_paths.count(node->fullPath()), 0);
    all_paths.insert(node->fullPath());
  });

  ASSERT_EQ(tree.subtrees.size(), 3);
  auto status = tree.tickWhileRunning();
  ASSERT_EQ(status, NodeStatus::SUCCESS);
}

// Test nested subtrees - duplicate names at the same level should fail
TEST(SubTree, NestedDuplicateNames_ShouldFail)
{
  // clang-format off
  static const char* xml_text = R"(
<root BTCPP_format="4" main_tree_to_execute="MainTree">
    <BehaviorTree ID="MainTree">
        <Sequence>
            <SubTree ID="Level1" name="task"/>
            <SubTree ID="Level1" name="task"/>
        </Sequence>
    </BehaviorTree>

    <BehaviorTree ID="Level1">
        <AlwaysSuccess name="work"/>
    </BehaviorTree>
</root>
)";
  // clang-format on

  BehaviorTreeFactory factory;

  // Should throw RuntimeError because of duplicate SubTree names
  ASSERT_THROW((void)factory.createTreeFromText(xml_text), RuntimeError);
}

// Regression test (#1121): Script expressions can do arithmetic with literal
// numeric values passed to subtrees.
TEST(SubTree, LiteralNumericPortsPreserveType)
{
  // clang-format off
  static const char* xml_text = R"(
<root BTCPP_format="4" main_tree_to_execute="MainTree">

    <BehaviorTree ID="MainTree">
        <Sequence>
            <SubTree ID="DoMath" int_val="42" dbl_val="3.14" str_val="hello"
                     remapped_val="{from_parent}" />
        </Sequence>
    </BehaviorTree>

    <BehaviorTree ID="DoMath">
        <Sequence>
            <ScriptCondition code=" int_val + 1 == 43 " />
            <ScriptCondition code=" dbl_val > 3.0 " />
            <ScriptCondition code=" remapped_val + 1 == 101 " />
        </Sequence>
    </BehaviorTree>

</root>
)";
  // clang-format on

  BehaviorTreeFactory factory;

  auto tree = factory.createTreeFromText(xml_text);

  // Set the remapped parent value as an integer
  tree.rootBlackboard()->set("from_parent", 100);

  const auto status = tree.tickWhileRunning();
  ASSERT_EQ(status, NodeStatus::SUCCESS);
}

// Issue #1246: a literal passed to a SubTree stays a string, so ports of different
// types can read it, and its spelling is preserved.
TEST(SubTree, LiteralPortsAreReadByAnyPortType)
{
  // clang-format off
  static const char* xml_text = R"(
<root BTCPP_format="4" main_tree_to_execute="MainTree">

    <BehaviorTree ID="MainTree">
        <SubTree ID="Sub" mode="1" code="007" />
    </BehaviorTree>

    <BehaviorTree ID="Sub">
        <Sequence>
            <ReadString value="{mode}" />
            <ReadInt value="{mode}" />
            <ReadDouble value="{mode}" />
            <ReadString value="{code}" />
        </Sequence>
    </BehaviorTree>

</root>
)";
  // clang-format on

  BehaviorTreeFactory factory;
  std::vector<std::string> strings;
  int int_val = 0;
  double dbl_val = 0;
  factory.registerSimpleAction("ReadString",
                               [&](TreeNode& node) {
                                 strings.push_back(
                                     node.getInput<std::string>("value").value());
                                 return NodeStatus::SUCCESS;
                               },
                               { InputPort<std::string>("value") });
  factory.registerSimpleAction("ReadInt",
                               [&](TreeNode& node) {
                                 int_val = node.getInput<int>("value").value();
                                 return NodeStatus::SUCCESS;
                               },
                               { InputPort<int>("value") });
  factory.registerSimpleAction("ReadDouble",
                               [&](TreeNode& node) {
                                 dbl_val = node.getInput<double>("value").value();
                                 return NodeStatus::SUCCESS;
                               },
                               { InputPort<double>("value") });

  auto tree = factory.createTreeFromText(xml_text);
  ASSERT_EQ(tree.tickWhileRunning(), NodeStatus::SUCCESS);
  ASSERT_EQ(strings, (std::vector<std::string>{ "1", "007" }));
  ASSERT_EQ(int_val, 1);
  ASSERT_EQ(dbl_val, 1.0);
}

// Regression test: logical NOT should accept literal boolean values passed to
// subtrees without changing their string representation in the blackboard.
TEST(SubTree, LiteralBooleanPortsSupportLogicalNot)
{
  // clang-format off
  static const char* xml_text = R"(
<root BTCPP_format="4" main_tree_to_execute="MainTree">

    <BehaviorTree ID="MainTree">
        <SubTree ID="CheckBooleans" enabled="true" disabled="false"
                 enabled_upper="TRUE" disabled_title="False"
                 enabled_numeric="{enabled_numeric}"
                 disabled_numeric="{disabled_numeric}" />
    </BehaviorTree>

    <BehaviorTree ID="CheckBooleans">
        <Sequence>
            <AlwaysSuccess _skipIf="!enabled" />
            <ScriptCondition code="!disabled" />
            <ScriptCondition code="!!enabled_upper" />
            <ScriptCondition code="!disabled_title" />
            <ScriptCondition code="!!enabled_numeric" />
            <ScriptCondition code="!disabled_numeric" />
        </Sequence>
    </BehaviorTree>

    <TreeNodesModel>
        <SubTree ID="CheckBooleans">
            <input_port name="enabled" type="bool" />
            <input_port name="disabled" type="bool" />
            <input_port name="enabled_upper" type="bool" />
            <input_port name="disabled_title" type="bool" />
            <input_port name="enabled_numeric" type="bool" />
            <input_port name="disabled_numeric" type="bool" />
        </SubTree>
    </TreeNodesModel>

</root>
)";
  // clang-format on

  BehaviorTreeFactory factory;
  auto tree = factory.createTreeFromText(xml_text);
  tree.rootBlackboard()->set("enabled_numeric", std::string("1"));
  tree.rootBlackboard()->set("disabled_numeric", std::string("0"));

  ASSERT_EQ(tree.tickWhileRunning(), NodeStatus::SUCCESS);
  ASSERT_EQ(tree.subtrees[1]->blackboard->get<std::string>("enabled"), "true");
  ASSERT_EQ(tree.subtrees[1]->blackboard->get<std::string>("disabled"), "false");
  ASSERT_EQ(tree.subtrees[1]->blackboard->get<std::string>("enabled_upper"), "TRUE");
  ASSERT_EQ(tree.subtrees[1]->blackboard->get<std::string>("disabled_title"), "False");
}

TEST(SubTree, LiteralNonBooleanPortsRejectLogicalNot)
{
  // clang-format off
  static const char* xml_text = R"(
<root BTCPP_format="4" main_tree_to_execute="MainTree">

    <BehaviorTree ID="MainTree">
        <SubTree ID="CheckValue" value="1not_bool" />
    </BehaviorTree>

    <BehaviorTree ID="CheckValue">
        <ScriptCondition code="!value" />
    </BehaviorTree>

</root>
)";
  // clang-format on

  BehaviorTreeFactory factory;
  auto tree = factory.createTreeFromText(xml_text);

  ASSERT_THROW((void)tree.tickWhileRunning(), RuntimeError);
  ASSERT_EQ(tree.subtrees[1]->blackboard->get<std::string>("value"), "1not_bool");
}

// A SubTree model can declare a port whose name no node can bind.
// validatePortName only rejects a leading digit, while IsAllowedPortName, which
// classifies instance attributes and which InputPort()/OutputPort() enforce,
// requires an alphabetic first character. Before the fix the remapping below was
// diverted into other_attributes and the SubTree read its declared default, with
// no exception and no log.
TEST(SubTree, DeclaredPortNameThatCannotBeBound)
{
  static const char* xml_text = R"(
<root BTCPP_format="4" main_tree_to_execute="MainTree">
  <BehaviorTree ID="MainTree">
    <Sequence>
      <Script code="outer:='from_parent'"/>
      <SubTree ID="Sub" _myPort="{outer}"/>
    </Sequence>
  </BehaviorTree>
  <BehaviorTree ID="Sub">
    <AlwaysSuccess/>
  </BehaviorTree>
  <TreeNodesModel>
    <SubTree ID="Sub">
      <input_port name="_myPort" default="never_wired"/>
    </SubTree>
  </TreeNodesModel>
</root>)";

  BehaviorTreeFactory factory;
  EXPECT_THROW(std::ignore = factory.createTreeFromText(xml_text), RuntimeError);
}

// The same underscore attribute on a SubTree that does not declare it is not a
// port. It must keep landing in other_attributes and must not throw.
TEST(SubTree, UndeclaredUnderscoreAttributeIsNotAPort)
{
  static const char* xml_text = R"(
<root BTCPP_format="4" main_tree_to_execute="MainTree">
  <BehaviorTree ID="MainTree">
    <SubTree ID="Sub" _my_editor_state="true"/>
  </BehaviorTree>
  <BehaviorTree ID="Sub">
    <AlwaysSuccess/>
  </BehaviorTree>
  <TreeNodesModel>
    <SubTree ID="Sub">
      <input_port name="goal" default="g"/>
    </SubTree>
  </TreeNodesModel>
</root>)";

  BehaviorTreeFactory factory;
  EXPECT_NO_THROW(std::ignore = factory.createTreeFromText(xml_text));
}

// A declared port nobody remaps stays inert and keeps loading, so existing trees
// carrying such a declaration are unaffected.
TEST(SubTree, DeclaredUnbindablePortLoadsWhenNotRemapped)
{
  static const char* xml_text = R"(
<root BTCPP_format="4" main_tree_to_execute="MainTree">
  <BehaviorTree ID="MainTree">
    <SubTree ID="Sub"/>
  </BehaviorTree>
  <BehaviorTree ID="Sub">
    <AlwaysSuccess/>
  </BehaviorTree>
  <TreeNodesModel>
    <SubTree ID="Sub">
      <input_port name="_myPort" default="inert"/>
    </SubTree>
  </TreeNodesModel>
</root>)";

  BehaviorTreeFactory factory;
  EXPECT_NO_THROW(std::ignore = factory.createTreeFromText(xml_text));
}

namespace
{
std::vector<const SubTreeNode*> collectSubTreeNodes(const Tree& tree)
{
  std::vector<const SubTreeNode*> nodes;
  tree.applyVisitor([&](const TreeNode* node) {
    if(const auto* subtree = dynamic_cast<const SubTreeNode*>(node))
    {
      nodes.push_back(subtree);
    }
  });
  return nodes;
}
}  // namespace

// Issue #1262: WriteTreeToXML dropped the [name] of SubTree nodes
TEST(SubTree, WriteTreeToXML_KeepsSubTreeName)
{
  static const char* xml_text = R"(
<root BTCPP_format="4" main_tree_to_execute="MainTree">
  <BehaviorTree ID="MainTree">
    <SubTree ID="Worker" name="my_worker"/>
  </BehaviorTree>
  <BehaviorTree ID="Worker">
    <AlwaysSuccess/>
  </BehaviorTree>
</root>)";

  BehaviorTreeFactory factory;
  auto tree = factory.createTreeFromText(xml_text);

  const auto xml = WriteTreeToXML(tree, false, false);
  EXPECT_NE(xml.find(R"(name="my_worker")"), std::string::npos) << xml;

  // load the exported XML again: the instance name must survive the round trip
  BehaviorTreeFactory factory2;
  factory2.registerBehaviorTreeFromText(xml);
  auto reloaded = factory2.createTree("MainTree");

  const auto subtrees = collectSubTreeNodes(reloaded);
  ASSERT_EQ(subtrees.size(), 1);
  EXPECT_EQ(subtrees[0]->name(), "my_worker");
  EXPECT_EQ(subtrees[0]->subtreeID(), "Worker");
  EXPECT_EQ(reloaded.tickWhileRunning(), NodeStatus::SUCCESS);
}

// A SubTree without [name] must not get one in the exported XML. Otherwise, two
// SubTrees with the same ID would get the same path and the XML could not be
// loaded again (see DuplicateSubTreeName_Groot2Issue56).
TEST(SubTree, WriteTreeToXML_NoNameAttributeIsNotAdded)
{
  static const char* xml_text = R"(
<root BTCPP_format="4" main_tree_to_execute="MainTree">
  <BehaviorTree ID="MainTree">
    <Sequence>
      <SubTree ID="Worker"/>
      <SubTree ID="Worker"/>
    </Sequence>
  </BehaviorTree>
  <BehaviorTree ID="Worker">
    <AlwaysSuccess/>
  </BehaviorTree>
</root>)";

  BehaviorTreeFactory factory;
  auto tree = factory.createTreeFromText(xml_text);

  const auto xml = WriteTreeToXML(tree, false, false);
  EXPECT_EQ(xml.find(R"(name="Worker")"), std::string::npos) << xml;

  BehaviorTreeFactory factory2;
  factory2.registerBehaviorTreeFromText(xml);
  Tree reloaded;
  ASSERT_NO_THROW(reloaded = factory2.createTree("MainTree"));

  const auto subtrees = collectSubTreeNodes(reloaded);
  ASSERT_EQ(subtrees.size(), 2);
  EXPECT_NE(subtrees[0]->fullPath(), subtrees[1]->fullPath());
  EXPECT_EQ(reloaded.tickWhileRunning(), NodeStatus::SUCCESS);
}

// WriteTreeToXML dropped [_autoremap] of SubTree nodes: once reloaded, the
// SubTree could not read or write the keys of its parent anymore.
TEST(SubTree, WriteTreeToXML_KeepsAutoremap)
{
  static const char* xml_text = R"(
<root BTCPP_format="4" main_tree_to_execute="MainTree">
  <BehaviorTree ID="MainTree">
    <Sequence>
      <Script code="speed := 2"/>
      <SubTree ID="Move" _autoremap="true"/>
      <SubTree ID="Stop" name="stop"/>
    </Sequence>
  </BehaviorTree>
  <BehaviorTree ID="Move">
    <Script code="distance := speed * 10"/>
  </BehaviorTree>
  <BehaviorTree ID="Stop">
    <Script code="speed := 0"/>
  </BehaviorTree>
</root>)";

  BehaviorTreeFactory factory;
  auto tree = factory.createTreeFromText(xml_text);

  const auto xml = WriteTreeToXML(tree, false, false);
  EXPECT_NE(xml.find(R"(<SubTree ID="Move" _autoremap="true"/>)"), std::string::npos)
      << xml;
  EXPECT_NE(xml.find(R"(<SubTree ID="Stop" name="stop"/>)"), std::string::npos) << xml;

  BehaviorTreeFactory factory2;
  factory2.registerBehaviorTreeFromText(xml);
  auto reloaded = factory2.createTree("MainTree");
  ASSERT_EQ(reloaded.tickWhileRunning(), NodeStatus::SUCCESS);
  EXPECT_EQ(reloaded.rootBlackboard()->get<int>("distance"), 20);
  // without autoremap, [speed] of the "Stop" SubTree stays local
  EXPECT_EQ(reloaded.rootBlackboard()->get<int>("speed"), 2);
}
