#include "behaviortree_cpp/xml_parsing.h"

#include <filesystem>
#include <set>
#include <string>
#include <tuple>
#include <utility>
#include <vector>

#include <gtest/gtest.h>

#include "../sample_nodes/crossdoor_nodes.h"
#include "../sample_nodes/dummy_nodes.h"

using namespace BT;

namespace
{
// clang-format off

const char* xml_text = R"(

<root BTCPP_format="4" >

    <BehaviorTree ID="MainTree">
        <Fallback name="root_selector">

            <Sequence name="door_open_sequence">
                <Action ID="IsDoorOpen" />
                <Action ID="PassThroughDoor" />
            </Sequence>

            <Sequence name="door_closed_sequence">
                <Decorator ID="Inverter">
                     <Action ID="IsDoorOpen" />
                </Decorator>
                <Action ID="OpenDoor" />
                <Action ID="PassThroughDoor" />
                <Action ID="CloseDoor" />
            </Sequence>

            <Action ID="PassThroughWindow" />

        </Fallback>
    </BehaviorTree>

    <!-- TreeNodesModel is used only by the Graphic interface -->
    <TreeNodesModel>
        <Action ID="IsDoorOpen" />
        <Action ID="PassThroughDoor" />
        <Action ID="CloseDoor" />
        <Action ID="OpenDoor" />
        <Action ID="PassThroughWindow" />
    </TreeNodesModel>
</root>
        )";

const char* xml_text_subtree = R"(

<root BTCPP_format="4" main_tree_to_execute="MainTree" >

    <BehaviorTree ID="MainTree">
        <Sequence>
            <Fallback>
                <Inverter>
                    <IsDoorClosed/>
                </Inverter>
                <SubTree ID="DoorClosedSubtree"/>
            </Fallback>
            <PassThroughDoor/>
        </Sequence>
    </BehaviorTree>

    <BehaviorTree ID="DoorClosedSubtree">
        <Fallback>
            <OpenDoor/>
            <RetryUntilSuccessful num_attempts="5">
                <PickLock/>
            </RetryUntilSuccessful>
            <SmashDoor/>
        </Fallback>
    </BehaviorTree>

</root>  )";

const char* xml_text_subtree_part1 = R"(

<root BTCPP_format="4">
  <BehaviorTree ID="MainTree">
    <Fallback name="root_selector">
      <SubTree ID="DoorClosedSubtree" />
      <Action ID="PassThroughDoor" />
    </Fallback>
  </BehaviorTree>
</root>  )";

const char* xml_text_subtree_part2 = R"(

<root BTCPP_format="4">
  <BehaviorTree ID="DoorClosedSubtree">
    <Sequence name="door_sequence">
      <Decorator ID="Inverter">
        <Action ID="IsDoorClosed" />
      </Decorator>
      <Action ID="OpenDoor" />
      <Action ID="PassThroughDoor" />
    </Sequence>
  </BehaviorTree>
</root>  )";

// clang-format on
}  // namespace

TEST(BehaviorTreeFactory, NotRegisteredNode)
{
  BehaviorTreeFactory factory;
  ASSERT_ANY_THROW((void)factory.createTreeFromText(xml_text));
  ASSERT_ANY_THROW(std::ignore =
                       std::make_shared<BT::Tree>(factory.createTreeFromText(xml_text)));
}

TEST(BehaviorTreeFactory, XMLParsingOrder)
{
  BehaviorTreeFactory factory;
  CrossDoor cross_door;
  cross_door.registerNodes(factory);

  {
    XMLParser parser(factory);
    parser.loadFromText(xml_text_subtree);
    auto trees = parser.registeredBehaviorTrees();
    ASSERT_EQ(trees[0], "DoorClosedSubtree");
    ASSERT_EQ(trees[1], "MainTree");
  }
  {
    XMLParser parser(factory);
    parser.loadFromText(xml_text_subtree_part1);
    parser.loadFromText(xml_text_subtree_part2);
    auto trees = parser.registeredBehaviorTrees();
    ASSERT_EQ(trees[0], "DoorClosedSubtree");
    ASSERT_EQ(trees[1], "MainTree");
  }
  {
    XMLParser parser(factory);
    parser.loadFromText(xml_text_subtree_part2);
    parser.loadFromText(xml_text_subtree_part1);
    auto trees = parser.registeredBehaviorTrees();
    ASSERT_EQ(trees[0], "DoorClosedSubtree");
    ASSERT_EQ(trees[1], "MainTree");
  }
}

TEST(BehaviorTreeFactory, Subtree)
{
  BehaviorTreeFactory factory;
  CrossDoor cross_door;
  cross_door.registerNodes(factory);

  Tree tree = factory.createTreeFromText(xml_text_subtree);

  printTreeRecursively(tree.rootNode());

  ASSERT_EQ(tree.subtrees.size(), 2);

  auto const& main_tree = tree.subtrees[0];
  auto const& subtree = tree.subtrees[1];

  ASSERT_EQ(main_tree->nodes.size(), 6);
  ASSERT_EQ(main_tree->nodes[0]->name(), "Sequence");
  ASSERT_EQ(main_tree->nodes[1]->name(), "Fallback");
  ASSERT_EQ(main_tree->nodes[2]->name(), "Inverter");
  ASSERT_EQ(main_tree->nodes[3]->name(), "IsDoorClosed");
  ASSERT_EQ(main_tree->nodes[4]->type(), NodeType::SUBTREE);
  ASSERT_EQ(main_tree->nodes[5]->name(), "PassThroughDoor");

  ASSERT_EQ(subtree->nodes.size(), 5);
  ASSERT_EQ(subtree->nodes[0]->name(), "Fallback");
  ASSERT_EQ(subtree->nodes[1]->name(), "OpenDoor");
  ASSERT_EQ(subtree->nodes[2]->name(), "RetryUntilSuccessful");
  ASSERT_EQ(subtree->nodes[3]->name(), "PickLock");
  ASSERT_EQ(subtree->nodes[4]->name(), "SmashDoor");
}

TEST(BehaviorTreeFactory, Issue7)
{
  const std::string xml_text_issue = R"(
<root BTCPP_format="4">
    <BehaviorTree ID="ReceiveGuest">
    </BehaviorTree>
</root> )";

  BehaviorTreeFactory factory;
  XMLParser parser(factory);

  EXPECT_THROW(parser.loadFromText(xml_text_issue), RuntimeError);
}

namespace
{
// clang-format off

const char* xml_ports_subtree = R"(

<root BTCPP_format="4" main_tree_to_execute="MainTree">

  <BehaviorTree ID="TalkToMe">
    <Sequence>
      <SaySomething message="{hello_msg}" />
      <SaySomething message="{bye_msg}" />
      <Script code=" output:='done!' " />
    </Sequence>
  </BehaviorTree>

  <BehaviorTree ID="MainTree">
    <Sequence>
      <Script code = " talk_hello:='hello' " />
      <Script code = " talk_bye:='bye bye' " />
      <SubTree ID="TalkToMe" hello_msg="{talk_hello}"
                             bye_msg="{talk_bye}"
                             output="{talk_out}" />
      <SaySomething message="{talk_out}" />
    </Sequence>
  </BehaviorTree>

</root> )";

// clang-format on
}  // namespace

TEST(BehaviorTreeFactory, SubTreeWithRemapping)
{
  BehaviorTreeFactory factory;
  factory.registerNodeType<DummyNodes::SaySomething>("SaySomething");

  Tree tree = factory.createTreeFromText(xml_ports_subtree);

  auto main_bb = tree.subtrees.at(0)->blackboard;
  auto talk_bb = tree.subtrees.at(1)->blackboard;

  std::cout << "\n --------------------------------- \n" << std::endl;
  main_bb->debugMessage();
  std::cout << "\n ----- \n" << std::endl;
  talk_bb->debugMessage();
  std::cout << "\n --------------------------------- \n" << std::endl;

  // Should not throw
  tree.tickWhileRunning();

  ASSERT_EQ(main_bb->entryInfo("talk_hello")->type(), typeid(std::string));
  ASSERT_EQ(main_bb->entryInfo("talk_bye")->type(), typeid(std::string));
  ASSERT_EQ(main_bb->entryInfo("talk_out")->type(), typeid(std::string));

  ASSERT_EQ(talk_bb->entryInfo("bye_msg")->type(), typeid(std::string));
  ASSERT_EQ(talk_bb->entryInfo("hello_msg")->type(), typeid(std::string));

  std::cout << "\n --------------------------------- \n" << std::endl;
  main_bb->debugMessage();
  std::cout << "\n ----- \n" << std::endl;
  talk_bb->debugMessage();
  std::cout << "\n --------------------------------- \n" << std::endl;

  ASSERT_EQ(main_bb->entryInfo("talk_hello")->type(), typeid(std::string));
  ASSERT_EQ(main_bb->entryInfo("talk_bye")->type(), typeid(std::string));
  ASSERT_EQ(main_bb->entryInfo("talk_out")->type(), typeid(std::string));

  ASSERT_EQ(talk_bb->entryInfo("bye_msg")->type(), typeid(std::string));
  ASSERT_EQ(talk_bb->entryInfo("hello_msg")->type(), typeid(std::string));
  ASSERT_EQ(talk_bb->entryInfo("output")->type(), typeid(std::string));

  ASSERT_EQ(main_bb->get<std::string>("talk_hello"), "hello");
  ASSERT_EQ(main_bb->get<std::string>("talk_bye"), "bye bye");
  ASSERT_EQ(main_bb->get<std::string>("talk_out"), "done!");

  // these ports should not be present in the subtree TalkToMe
  ASSERT_FALSE(talk_bb->getAnyLocked("talk_hello"));
  ASSERT_FALSE(talk_bb->getAnyLocked("talk_bye"));
  ASSERT_FALSE(talk_bb->getAnyLocked("talk_out"));
}

namespace
{
std::string FilePath(const std::filesystem::path& relative_path)
{
  // clang-format off
  static const std::filesystem::path search_paths[] = {
      BT_TEST_FOLDER,
      std::filesystem::current_path() / "tests"};
  // clang-format on

  for(auto const& path : search_paths)
  {
    if(std::filesystem::exists(path / relative_path))
    {
      return (path / relative_path).string();
    }
  }
  return {};
}
}  // namespace

TEST(BehaviorTreeFactory, CreateTreeFromFile)
{
  BehaviorTreeFactory factory;

  // should not throw
  std::string path = FilePath("trees/parent_no_include.xml");
  Tree tree = factory.createTreeFromFile(path);
  ASSERT_EQ(NodeStatus::SUCCESS, tree.tickWhileRunning());
}

TEST(BehaviorTreeFactory, CreateTreeFromFileWhichIncludesFileFromSameDirectory)
{
  BehaviorTreeFactory factory;

  // should not throw
  std::string path = FilePath("trees/child/child_include_sibling.xml");
  Tree tree = factory.createTreeFromFile(path);
  ASSERT_EQ(NodeStatus::SUCCESS, tree.tickWhileRunning());
}

TEST(BehaviorTreeFactory, CreateTreeFromFileWhichIncludesFileFromChildDirectory)
{
  BehaviorTreeFactory factory;

  // should not throw
  std::string path = FilePath("trees/parent_include_child.xml");
  Tree tree = factory.createTreeFromFile(path);
  ASSERT_EQ(NodeStatus::SUCCESS, tree.tickWhileRunning());
}

TEST(
    BehaviorTreeFactory,
    CreateTreeFromFileWhichIncludesFileFromChildDirectoryWhichIncludesFileFromSameDirectory)
{
  BehaviorTreeFactory factory;

  // should not throw
  std::string path = FilePath("trees/parent_include_child_include_sibling.xml");
  Tree tree = factory.createTreeFromFile(path);
  ASSERT_EQ(NodeStatus::SUCCESS, tree.tickWhileRunning());
}

TEST(
    BehaviorTreeFactory,
    CreateTreeFromFileWhichIncludesFileFromChildDirectoryWhichIncludesFileFromChildDirectory)
{
  BehaviorTreeFactory factory;

  // should not throw
  std::string path = FilePath("trees/parent_include_child_include_child.xml");
  Tree tree = factory.createTreeFromFile(path);
  ASSERT_EQ(NodeStatus::SUCCESS, tree.tickWhileRunning());
}

TEST(
    BehaviorTreeFactory,
    CreateTreeFromFileWhichIncludesFileFromChildDirectoryWhichIncludesFileFromParentDirectory)
{
  BehaviorTreeFactory factory;

  // should not throw
  std::string path = FilePath("trees/parent_include_child_include_parent.xml");
  Tree tree = factory.createTreeFromFile(path);
  ASSERT_EQ(NodeStatus::SUCCESS, tree.tickWhileRunning());
}

TEST(BehaviorTreeFactory, CreateTreeFromFileWhichIncludesItself)
{
  BehaviorTreeFactory factory;
  std::string path = FilePath("trees/self_include.xml");
  ASSERT_THROW(std::ignore = factory.createTreeFromFile(path), RuntimeError);
}

TEST(BehaviorTreeFactory, CreateTreeFromFileWithCyclicIncludes)
{
  BehaviorTreeFactory factory;
  std::string path = FilePath("trees/parent_include_child_cycle.xml");
  ASSERT_THROW(std::ignore = factory.createTreeFromFile(path), RuntimeError);

  // a failed load must not leave stale state behind in the factory's parser
  Tree tree = factory.createTreeFromFile(FilePath("trees/parent_include_child.xml"));
  ASSERT_EQ(NodeStatus::SUCCESS, tree.tickWhileRunning());
}

TEST(BehaviorTreeFactory, WrongTreeName)
{
  const char* xmlA = R"(
  <root BTCPP_format="4" >
    <BehaviorTree ID="MainTree">
      <AlwaysSuccess/>
    </BehaviorTree>
  </root> )";

  BehaviorTreeFactory factory;

  factory.registerBehaviorTreeFromText(xmlA);
  EXPECT_ANY_THROW(auto tree = factory.createTree("Wrong Name"));
}

TEST(BehaviorTreeReload, ReloadSameTree)
{
  const char* xmlA = R"(
<root BTCPP_format="4" >
  <BehaviorTree ID="MainTree">
    <AlwaysSuccess/>
  </BehaviorTree>
</root> )";

  const char* xmlB = R"(
<root BTCPP_format="4" >
  <BehaviorTree ID="MainTree">
    <AlwaysFailure/>
  </BehaviorTree>
</root> )";

  BehaviorTreeFactory factory;

  factory.registerBehaviorTreeFromText(xmlA);
  {
    auto tree = factory.createTree("MainTree");
    ASSERT_EQ(NodeStatus::SUCCESS, tree.tickWhileRunning());
  }

  factory.registerBehaviorTreeFromText(xmlB);
  {
    auto tree = factory.createTree("MainTree");
    ASSERT_EQ(NodeStatus::FAILURE, tree.tickWhileRunning());
  }
}

namespace
{
KeyValueVector makeTestMetadata()
{
  return {
    std::make_pair<std::string, std::string>("foo", "hello"),
    std::make_pair<std::string, std::string>("bar", "42"),
  };
}
}  // namespace

class ActionWithMetadata : public SyncActionNode
{
public:
  ActionWithMetadata(const std::string& name, const NodeConfig& config)
    : SyncActionNode(name, config)
  {}

  BT::NodeStatus tick() override
  {
    return NodeStatus::SUCCESS;
  }

  static PortsList providedPorts()
  {
    return {};
  }

  static KeyValueVector metadata()
  {
    return makeTestMetadata();
  }
};

TEST(BehaviorTreeFactory, ManifestMethod)
{
  const char* expectedXML = R"(
        <Action ID="ActionWithMetadata">
            <MetadataFields>
                <Metadata foo="hello"/>
                <Metadata bar="42"/>
            </MetadataFields>
        </Action>)";

  BehaviorTreeFactory factory;
  factory.registerNodeType<ActionWithMetadata>("ActionWithMetadata");
  const auto& manifest = factory.manifests().at("ActionWithMetadata");
  EXPECT_EQ(manifest.metadata, makeTestMetadata());

  auto xml = writeTreeNodesModelXML(factory, false);
  std::cout << xml << std::endl;

  EXPECT_NE(xml.find(expectedXML), std::string::npos);
}

TEST(BehaviorTreeFactory, WrittenXMLHasLibraryVersion)
{
  // "4.11.2" -> "4.11"
  const std::string version = LibraryVersionString();
  const std::string major_minor = version.substr(0, version.rfind('.'));
  const std::string expected = "BTCPP_version=\"" + major_minor + "\"";

  BehaviorTreeFactory factory;
  EXPECT_NE(writeTreeNodesModelXML(factory).find(expected), std::string::npos);

  auto tree = factory.createTreeFromText(R"(
    <root BTCPP_format="4">
      <BehaviorTree ID="MainTree">
        <AlwaysSuccess/>
      </BehaviorTree>
    </root>)");
  const auto xml = WriteTreeToXML(tree, false, false);
  EXPECT_NE(xml.find(expected), std::string::npos);

  // the attribute is ignored by the parser
  auto reloaded = factory.createTreeFromText(xml);
  EXPECT_EQ(reloaded.tickWhileRunning(), NodeStatus::SUCCESS);
}

class ActionWithManyPorts : public SyncActionNode
{
public:
  ActionWithManyPorts(const std::string& name, const NodeConfig& config)
    : SyncActionNode(name, config)
  {}

  BT::NodeStatus tick() override
  {
    return NodeStatus::SUCCESS;
  }

  static PortsList providedPorts()
  {
    return { OutputPort<int>("out_b"),       InputPort<int>("in_c"),
             BidirectionalPort<int>("io_a"), InputPort<int>("in_a"),
             OutputPort<int>("out_a"),       InputPort<int>("in_b") };
  }
};

// Issue #851: PortsList is an unordered_map, so the model must sort the ports
// itself, otherwise Groot2 shows them in a different order on every build.
TEST(BehaviorTreeFactory, ModelPortsAreSorted)
{
  BehaviorTreeFactory factory;
  factory.registerNodeType<ActionWithManyPorts>("ActionWithManyPorts");

  const auto xml = writeTreeNodesModelXML(factory, false);
  const std::vector<std::string> expected_order = {
    R"(<input_port name="in_a")",   R"(<input_port name="in_b")",
    R"(<input_port name="in_c")",   R"(<output_port name="out_a")",
    R"(<output_port name="out_b")", R"(<inout_port name="io_a")"
  };
  size_t prev_pos = 0;
  for(const auto& port : expected_order)
  {
    const auto pos = xml.find(port);
    ASSERT_NE(pos, std::string::npos) << port;
    EXPECT_GT(pos, prev_pos) << port;
    prev_pos = pos;
  }
}

TEST(BehaviorTreeFactory, ReturnByValue)
{
  // Issue #937: BehaviorTreeFactory cannot be returned by value from
  // a function because the move constructor/assignment were defaulted
  // in the header where PImpl is an incomplete type.
  auto make_factory = []() -> BT::BehaviorTreeFactory {
    BT::BehaviorTreeFactory factory;
    factory.registerNodeType<DummyNodes::SaySomething>("SaySomething");
    return factory;
  };
  auto factory = make_factory();

  // Verify the moved-into factory is fully functional
  const auto& manifests = factory.manifests();
  ASSERT_TRUE(manifests.count("SaySomething"));

  // Also test move assignment
  BT::BehaviorTreeFactory factory2;
  factory2 = std::move(factory);
  ASSERT_TRUE(factory2.manifests().count("SaySomething"));
}

TEST(BehaviorTreeFactory, addMetadataToManifest)
{
  BehaviorTreeFactory factory;
  factory.registerNodeType<DummyNodes::SaySomething>("SaySomething");
  const auto& initial_manifest = factory.manifests().at("SaySomething");
  EXPECT_TRUE(initial_manifest.metadata.empty());
  factory.addMetadataToManifest("SaySomething", makeTestMetadata());
  const auto& modified_manifest = factory.manifests().at("SaySomething");
  EXPECT_EQ(modified_manifest.metadata, makeTestMetadata());
}

// Action node used to reproduce issue #1046 (use-after-free on
// manifest pointer). It calls getInput() for a port name that is
// NOT in the XML, so getInputStamped falls through to the
// manifest lookup.
class ActionIssue1046 : public BT::SyncActionNode
{
public:
  ActionIssue1046(const std::string& name, const BT::NodeConfig& config)
    : BT::SyncActionNode(name, config)
  {}

  BT::NodeStatus tick() override
  {
    // "value" is declared in providedPorts() but NOT set in the
    // XML, so getInput() will look it up in the manifest.
    // If the manifest pointer is dangling, this is a
    // use-after-free.
    int value = 0;
    auto res = getInput("value", value);
    // We expect this to fail (no default, not in XML), but it
    // must not crash.
    (void)res;
    return BT::NodeStatus::SUCCESS;
  }

  static BT::PortsList providedPorts()
  {
    return { BT::InputPort<int>("value", "a test port") };
  }
};

// Test for issue #1046: heap use-after-free when
// BehaviorTreeFactory is destroyed before the tree is ticked.
TEST(BehaviorTreeFactory, FactoryDestroyedBeforeTick)
{
  // clang-format off
  // The XML deliberately does NOT set the "value" port so
  // that getInput falls through to the manifest to read
  // the port info.  This triggers the dangling-pointer bug.
  static const char* xml_text_issue_1046 = R"(
  <root BTCPP_format="4" >
    <BehaviorTree ID="Main">
      <ActionIssue1046/>
    </BehaviorTree>
  </root> )";
  // clang-format on

  BT::Tree tree;
  {
    // Factory created in an inner scope
    BT::BehaviorTreeFactory factory;
    factory.registerNodeType<ActionIssue1046>("ActionIssue1046");
    factory.registerBehaviorTreeFromText(xml_text_issue_1046);
    tree = factory.createTree("Main");
    // factory is destroyed here
  }

  // Verify that every node's manifest pointer points into the
  // tree's own copy, not into freed factory memory.
  for(const auto& subtree : tree.subtrees)
  {
    for(const auto& node : subtree->nodes)
    {
      const auto* manifest_ptr =
          static_cast<const BT::TreeNode*>(node.get())->config().manifest;
      if(manifest_ptr != nullptr)
      {
        auto it = tree.manifests.find(manifest_ptr->registration_ID);
        ASSERT_NE(it, tree.manifests.end());
        EXPECT_EQ(manifest_ptr, &(it->second));
      }
    }
  }

  // Ticking after factory destruction should not crash.
  // Before the fix, NodeConfig::manifest pointed to a manifest
  // owned by the now-destroyed factory, causing use-after-free
  // when getInput() looked up the port in the manifest.
  EXPECT_EQ(BT::NodeStatus::SUCCESS, tree.tickWhileRunning());
}

// Regression tests for issue #672: stack buffer overflow in
// xml_parsing.cpp when parsing malformed/pathological XML.
// In v3 a fuzz test triggered a stack-buffer-overflow via ASAN in
// the BehaviorTree element iteration loop with recursiveStep.
// In v4 the parser was rewritten, but the recursive validation and
// instantiation paths can still overflow the stack with deeply nested
// input.  The fix adds a depth limit.

// Regression test for issue #880:
// createTreeFromText should be able to reference subtrees that were
// previously registered via registerBehaviorTreeFromText/FromFile.
TEST(BehaviorTreeFactory, CreateTreeFromTextFindsRegisteredSubtree)
{
  // Step 1: register a subtree definition
  const char* subtree_xml = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="MyTree">
      <AlwaysSuccess/>
    </BehaviorTree>
  </root>)";

  BehaviorTreeFactory factory;
  factory.registerBehaviorTreeFromText(subtree_xml);

  // Verify "MyTree" is registered
  ASSERT_EQ(factory.registeredBehaviorTrees().size(), 1);

  // Step 2: use createTreeFromText with XML that references the
  // registered subtree via <SubTree ID="MyTree"/>
  const char* main_xml = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="TestTree">
      <SubTree ID="MyTree"/>
    </BehaviorTree>
  </root>)";

  // This should NOT throw. Before the fix it throws:
  //   "Can't find a tree with name: MyTree"
  Tree tree;
  ASSERT_NO_THROW(tree = factory.createTreeFromText(main_xml));
  ASSERT_EQ(NodeStatus::SUCCESS, tree.tickWhileRunning());
}

TEST(BehaviorTreeFactory, MalformedXML_InvalidRoot)
{
  // XML that is not valid XML at all
  BehaviorTreeFactory factory;
  EXPECT_ANY_THROW((void)factory.createTreeFromText("<not valid xml!!!"));
}

TEST(BehaviorTreeFactory, MalformedXML_MissingRootElement)
{
  // Well-formed XML but missing <root> element
  const char* xml = R"(
  <something BTCPP_format="4">
    <BehaviorTree ID="Main">
      <AlwaysSuccess/>
    </BehaviorTree>
  </something>)";

  BehaviorTreeFactory factory;
  EXPECT_THROW((void)factory.createTreeFromText(xml), RuntimeError);
}

TEST(BehaviorTreeFactory, MalformedXML_EmptyBehaviorTree)
{
  // BehaviorTree element with no children
  const char* xml = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="Main">
    </BehaviorTree>
  </root>)";

  BehaviorTreeFactory factory;
  EXPECT_THROW((void)factory.createTreeFromText(xml), RuntimeError);
}

TEST(BehaviorTreeFactory, MalformedXML_EmptyBehaviorTreeID)
{
  // BehaviorTree element with empty ID when multiple trees exist
  const char* xml = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="">
      <AlwaysSuccess/>
    </BehaviorTree>
    <BehaviorTree ID="Other">
      <AlwaysSuccess/>
    </BehaviorTree>
  </root>)";

  BehaviorTreeFactory factory;
  EXPECT_THROW((void)factory.createTreeFromText(xml), RuntimeError);
}

TEST(BehaviorTreeFactory, MalformedXML_MissingBehaviorTreeID)
{
  // Multiple BehaviorTree elements without IDs
  const char* xml = R"(
  <root BTCPP_format="4">
    <BehaviorTree>
      <AlwaysSuccess/>
    </BehaviorTree>
    <BehaviorTree>
      <AlwaysFailure/>
    </BehaviorTree>
  </root>)";

  BehaviorTreeFactory factory;
  EXPECT_THROW((void)factory.createTreeFromText(xml), RuntimeError);
}

TEST(BehaviorTreeFactory, MalformedXML_DeeplyNestedElements)
{
  // Generate XML with nesting depth that exceeds the limit (256), which
  // covers the nesting across SubTrees too.
  // This should throw a readable exception rather than crash with
  // a stack overflow.
  std::string xml = R"(<root BTCPP_format="4"><BehaviorTree ID="Main">)";
  const int depth = 300;
  for(int i = 0; i < depth; i++)
  {
    xml += "<Sequence>";
  }
  xml += "<AlwaysSuccess/>";
  for(int i = 0; i < depth; i++)
  {
    xml += "</Sequence>";
  }
  xml += "</BehaviorTree></root>";

  BehaviorTreeFactory factory;
  EXPECT_THROW((void)factory.createTreeFromText(xml), RuntimeError);
}

TEST(BehaviorTreeFactory, MalformedXML_ModerateNestingIsOK)
{
  // Nesting depth well within the limit should succeed.
  std::string xml = R"(<root BTCPP_format="4"><BehaviorTree ID="Main">)";
  const int depth = 50;
  for(int i = 0; i < depth; i++)
  {
    xml += "<Sequence>";
  }
  xml += "<AlwaysSuccess/>";
  for(int i = 0; i < depth; i++)
  {
    xml += "</Sequence>";
  }
  xml += "</BehaviorTree></root>";

  BehaviorTreeFactory factory;
  // Should not throw
  EXPECT_NO_THROW((void)factory.createTreeFromText(xml));
}

static std::string makeSubTreeChainXML(int length, int nesting = 0)
{
  // T0 -> T1 -> ... -> T<length>: a chain of distinct SubTree references,
  // each one wrapped in "nesting" Sequences
  std::string xml = R"(<root BTCPP_format="4" main_tree_to_execute="T0">)";
  for(int i = 0; i < length; i++)
  {
    xml += "<BehaviorTree ID=\"T" + std::to_string(i) + "\">";
    for(int j = 0; j < nesting; j++)
    {
      xml += "<Sequence>";
    }
    xml += "<SubTree ID=\"T" + std::to_string(i + 1) + "\"/>";
    for(int j = 0; j < nesting; j++)
    {
      xml += "</Sequence>";
    }
    xml += "</BehaviorTree>";
  }
  xml += "<BehaviorTree ID=\"T" + std::to_string(length) +
         "\"><AlwaysSuccess/></BehaviorTree></root>";
  return xml;
}

TEST(BehaviorTreeFactory, MalformedXML_DeepSubTreeChain)
{
  // A chain of distinct SubTree references deeper than the limit (each
  // SubTree counts as two levels of the 256) should throw a readable exception rather than overflow the stack.
  BehaviorTreeFactory factory;
  EXPECT_THROW((void)factory.createTreeFromText(makeSubTreeChainXML(300)), RuntimeError);
}

TEST(BehaviorTreeFactory, MalformedXML_DeepNestingAcrossSubTrees)
{
  // The nesting limit covers XML nesting and SubTree chaining together:
  // 20 trees each nested 20 levels deep exceed it, even though neither
  // the chain length nor the nesting of any single tree does.
  BehaviorTreeFactory factory;
  EXPECT_THROW((void)factory.createTreeFromText(makeSubTreeChainXML(20, 20)),
               RuntimeError);
}

TEST(BehaviorTreeFactory, MalformedXML_ModerateSubTreeChainIsOK)
{
  BehaviorTreeFactory factory;
  Tree tree;
  ASSERT_NO_THROW(tree = factory.createTreeFromText(makeSubTreeChainXML(10, 10)));
  EXPECT_EQ(tree.tickWhileRunning(), NodeStatus::SUCCESS);
}

TEST(BehaviorTreeFactory, MalformedXML_MultipleBTChildElements)
{
  // BehaviorTree with more than one child element
  const char* xml = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="Main">
      <AlwaysSuccess/>
      <AlwaysFailure/>
    </BehaviorTree>
  </root>)";

  BehaviorTreeFactory factory;
  EXPECT_THROW((void)factory.createTreeFromText(xml), RuntimeError);
}

TEST(BehaviorTreeFactory, MalformedXML_CompletelyEmpty)
{
  // Completely empty string
  BehaviorTreeFactory factory;
  EXPECT_ANY_THROW((void)factory.createTreeFromText(""));
}

TEST(BehaviorTreeFactory, MalformedXML_EmptyRoot)
{
  // Root element with no children at all
  const char* xml = R"(<root BTCPP_format="4"></root>)";

  BehaviorTreeFactory factory;
  // No BehaviorTree elements: registering succeeds but creating
  // a tree should fail because there is nothing to instantiate.
  factory.registerBehaviorTreeFromText(xml);
  EXPECT_ANY_THROW((void)factory.createTree("MainTree"));
}

TEST(BehaviorTreeFactory, MalformedXML_UnknownNodeType)
{
  // Reference to a node type that is not registered
  const char* xml = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="Main">
      <NonExistentNodeType/>
    </BehaviorTree>
  </root>)";

  BehaviorTreeFactory factory;
  EXPECT_THROW((void)factory.createTreeFromText(xml), RuntimeError);
}

// ---------------------------------------------------------------------------
// writeTreeXSD tests
// ---------------------------------------------------------------------------

TEST(WriteTreeXSD, WellFormedOutput)
{
  BehaviorTreeFactory factory;
  auto xsd = writeTreeXSD(factory);
  EXPECT_NE(xsd.find("<?xml"), std::string::npos);
  EXPECT_NE(xsd.find("<xs:schema"), std::string::npos);
  EXPECT_NE(xsd.find("</xs:schema>"), std::string::npos);
}

TEST(WriteTreeXSD, ContainsBuiltinNodes)
{
  BehaviorTreeFactory factory;
  auto xsd = writeTreeXSD(factory);
  EXPECT_NE(xsd.find("name=\"Sequence\""), std::string::npos);
  EXPECT_NE(xsd.find("name=\"Fallback\""), std::string::npos);
  EXPECT_NE(xsd.find("name=\"Inverter\""), std::string::npos);
}

TEST(WriteTreeXSD, CustomNodeAppearsInOutput)
{
  BehaviorTreeFactory factory;
  factory.registerNodeType<DummyNodes::SaySomething>("SaySomething");
  auto xsd = writeTreeXSD(factory);
  EXPECT_NE(xsd.find("name=\"SaySomething\""), std::string::npos);
  EXPECT_NE(xsd.find("name=\"message\""), std::string::npos);
}

TEST(WriteTreeXSD, GenericModeUsesXsAny)
{
  BehaviorTreeFactory factory;
  auto xsd_strict = writeTreeXSD(factory, false);
  auto xsd_generic = writeTreeXSD(factory, true);
  EXPECT_EQ(xsd_strict.find("processContents=\"lax\""), std::string::npos);
  EXPECT_NE(xsd_generic.find("processContents=\"lax\""), std::string::npos);
}

TEST(WriteTreeXSD, GenericModeExcludesCustomNodes)
{
  BehaviorTreeFactory factory;
  factory.registerNodeType<DummyNodes::SaySomething>("SaySomething");
  auto xsd_strict = writeTreeXSD(factory, false);
  auto xsd_generic = writeTreeXSD(factory, true);
  // Custom nodes must appear in strict but not in generic (generic accepts them via xs:any)
  EXPECT_NE(xsd_strict.find("SaySomething"), std::string::npos);
  EXPECT_EQ(xsd_generic.find("SaySomething"), std::string::npos);
}

TEST(WriteTreeXSD, Deterministic)
{
  BehaviorTreeFactory factory;
  factory.registerNodeType<DummyNodes::SaySomething>("SaySomething");
  auto xsd1 = writeTreeXSD(factory);
  auto xsd2 = writeTreeXSD(factory);
  EXPECT_EQ(xsd1, xsd2);
}

// ---------------------------------------------------------------------------
// writeTreeSchematron tests
// ---------------------------------------------------------------------------

TEST(WriteTreeSchematron, WellFormedOutput)
{
  BehaviorTreeFactory factory;
  auto sch = writeTreeSchematron(factory);
  EXPECT_NE(sch.find("<?xml"), std::string::npos);
  EXPECT_NE(sch.find("sch:schema"), std::string::npos);
  EXPECT_NE(sch.find("</sch:schema>"), std::string::npos);
}

TEST(WriteTreeSchematron, PlaceholderReplaced)
{
  BehaviorTreeFactory factory;
  const auto sch = writeTreeSchematron(factory);
  EXPECT_EQ(sch.find("##BUILTIN_PIPE##"), std::string::npos);
}

TEST(WriteTreeSchematron, BuiltinNodesInPipeList)
{
  BehaviorTreeFactory factory;
  auto sch = writeTreeSchematron(factory);
  EXPECT_NE(sch.find("|Sequence|"), std::string::npos);
  EXPECT_NE(sch.find("|Fallback|"), std::string::npos);
  EXPECT_NE(sch.find("|Inverter|"), std::string::npos);
}

TEST(WriteTreeSchematron, ContainsAllPatternIds)
{
  BehaviorTreeFactory factory;
  auto sch = writeTreeSchematron(factory);
  EXPECT_NE(sch.find("id=\"treeNodesModel\""), std::string::npos);
  EXPECT_NE(sch.find("id=\"explicitNodeStructure\""), std::string::npos);
  EXPECT_NE(sch.find("id=\"subtreeResolution\""), std::string::npos);
  EXPECT_NE(sch.find("id=\"rootStructure\""), std::string::npos);
}

TEST(WriteTreeSchematron, CustomNodeNotInBuiltinPipe)
{
  BehaviorTreeFactory factory;
  factory.registerNodeType<DummyNodes::SaySomething>("SaySomething");
  auto sch = writeTreeSchematron(factory);
  // Custom nodes must not appear in the builtin pipe exclusion list
  EXPECT_EQ(sch.find("|SaySomething|"), std::string::npos);
  // Builtins must still be present
  EXPECT_NE(sch.find("|Sequence|"), std::string::npos);
}

TEST(BehaviorTreeFactory, RejectedDocumentIsForgotten)
{
  // A document that failed to load used to stay in the parser as the "first
  // opened document", whose root element instantiateTree() reads
  // main_tree_to_execute from. For a document that did not even parse, that
  // root element is null.
  const char* valid_xml = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="Main">
      <AlwaysSuccess/>
    </BehaviorTree>
  </root>)";

  BehaviorTreeFactory factory;
  {
    XMLParser parser(factory);
    EXPECT_THROW(parser.loadFromText("this is not XML"), RuntimeError);
    parser.loadFromText(valid_xml);
    Tree tree = parser.instantiateTree(Blackboard::create());
    EXPECT_EQ(tree.tickOnce(), NodeStatus::SUCCESS);
  }
  {
    // the main_tree_to_execute of a rejected document must not be used either
    const char* rejected_xml = R"(
    <root BTCPP_format="4" main_tree_to_execute="Rejected">
      <BehaviorTree ID="Rejected">
        <NonExistentNodeType/>
      </BehaviorTree>
    </root>)";
    XMLParser parser(factory);
    EXPECT_THROW(parser.loadFromText(rejected_xml), RuntimeError);
    parser.loadFromText(valid_xml);
    Tree tree = parser.instantiateTree(Blackboard::create());
    EXPECT_EQ(tree.tickOnce(), NodeStatus::SUCCESS);
  }
  {
    // nothing loaded: an error, not an access to the front of an empty list
    XMLParser parser(factory);
    EXPECT_THROW((void)parser.instantiateTree(Blackboard::create()), RuntimeError);
  }

  // The factory keeps a single parser: a file rejected once poisoned every
  // later creation that has to fall back to the first document. Here two
  // trees and no main_tree_to_execute must be reported as such.
  EXPECT_THROW(factory.registerBehaviorTreeFromText("<root><BehaviorTree>"),
               RuntimeError);
  const char* two_trees_xml = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="A"><AlwaysSuccess/></BehaviorTree>
    <BehaviorTree ID="B"><AlwaysSuccess/></BehaviorTree>
  </root>)";
  EXPECT_THROW((void)factory.createTreeFromText(two_trees_xml), RuntimeError);
}

TEST(BehaviorTreeFactory, TooManyNodesForUID)
{
  // UIDs are 16 bits wide. Past 65535 nodes the counter used to wrap around
  // and the next nodes got the same UID (and path) as the first ones.
  Tree tree;
  std::set<uint16_t> uids;
  for(int i = 0; i < 65535; i++)
  {
    uids.insert(tree.getUID());
  }
  EXPECT_EQ(uids.size(), 65535u);
  EXPECT_EQ(uids.count(0), 0u);
  EXPECT_THROW((void)tree.getUID(), RuntimeError);
}

TEST(BehaviorTreeFactory, VerifyXMLReportsLineOfNestedError)
{
  // Each tree has one unregistered node, nested a few levels deep on line 6.
  const char* nested = R"(<root BTCPP_format="4">
  <BehaviorTree ID="Main">
    <Sequence>
      <Decorator ID="Inverter">
        <Control ID="Fallback">
          <Action ID="Missing"/>
        </Control>
      </Decorator>
    </Sequence>
  </BehaviorTree>
</root>)";
  const char* reactive = R"(<root BTCPP_format="4">
  <BehaviorTree ID="Main">
    <Sequence>
      <Inverter>
        <ReactiveSequence>
          <Missing/>
        </ReactiveSequence>
      </Inverter>
    </Sequence>
  </BehaviorTree>
</root>)";

  for(const char* xml : { nested, reactive })
  {
    BehaviorTreeFactory factory;
    try
    {
      factory.registerBehaviorTreeFromText(xml);
      FAIL() << "Expected an unknown node error";
    }
    catch(const RuntimeError& e)
    {
      EXPECT_NE(std::string(e.what()).find("line 6"), std::string::npos) << e.what();
    }
  }
}
