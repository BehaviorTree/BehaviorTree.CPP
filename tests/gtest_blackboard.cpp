/* Copyright (C) 2018-2023 Davide Faconti, Eurecat - All Rights Reserved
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

#include "behaviortree_cpp/blackboard.h"
#include "behaviortree_cpp/bt_factory.h"

#include <atomic>
#include <memory>
#include <thread>

#include <gtest/gtest.h>

#include "../sample_nodes/dummy_nodes.h"

using namespace BT;

class BB_TestNode : public SyncActionNode
{
public:
  BB_TestNode(const std::string& name, const NodeConfig& config)
    : SyncActionNode(name, config)
  {}

  NodeStatus tick()
  {
    int value = 0;
    auto res = getInput<int>("in_port");
    if(!res)
    {
      throw RuntimeError("BB_TestNode needs input: ", res.error());
    }
    value = res.value() * 2;
    if(!setOutput("out_port", value))
    {
      throw RuntimeError("BB_TestNode failed output");
    }
    return NodeStatus::SUCCESS;
  }

  static PortsList providedPorts()
  {
    return { BT::InputPort<int>("in_port"), BT::OutputPort<int>("out_port") };
  }
};

TEST(BlackboardTest, GetInputsFromBlackboard)
{
  auto bb = Blackboard::create();

  NodeConfig config;
  assignDefaultRemapping<BB_TestNode>(config);

  config.blackboard = bb;
  bb->set("in_port", 11);

  BB_TestNode node("good_one", config);

  // this should read and write "my_entry" in tick()
  node.executeTick();

  ASSERT_EQ(bb->get<int>("out_port"), 22);
}

TEST(BlackboardTest, BasicRemapping)
{
  auto bb = Blackboard::create();

  NodeConfig config;

  config.blackboard = bb;
  config.input_ports["in_port"] = "{my_input_port}";
  config.output_ports["out_port"] = "{my_output_port}";
  bb->set("my_input_port", 11);

  BB_TestNode node("good_one", config);
  node.executeTick();

  ASSERT_EQ(bb->get<int>("my_output_port"), 22);
}

TEST(BlackboardTest, GetInputsFromText)
{
  auto bb = Blackboard::create();

  NodeConfig config;
  config.input_ports["in_port"] = "11";

  BB_TestNode missing_out("missing_output", config);
  EXPECT_THROW(missing_out.executeTick(), RuntimeError);

  config.blackboard = bb;
  config.output_ports["out_port"] = "{=}";

  BB_TestNode node("good_one", config);
  node.executeTick();

  ASSERT_EQ(bb->get<int>("out_port"), 22);
}

TEST(BlackboardTest, SetOutputFromText)
{
  const char* xml_text = R"(

     <root BTCPP_format="4" >
         <BehaviorTree ID="MainTree">
            <Sequence>
                <BB_TestNode in_port="11" out_port="{my_port}"/>
                <Script code="my_port=-43" />
            </Sequence>
         </BehaviorTree>
     </root>
    )";

  BehaviorTreeFactory factory;
  factory.registerNodeType<BB_TestNode>("BB_TestNode");

  auto bb = Blackboard::create();

  auto tree = factory.createTreeFromText(xml_text, bb);
  tree.tickWhileRunning();
}

TEST(BlackboardTest, WithFactory)
{
  BehaviorTreeFactory factory;

  factory.registerNodeType<BB_TestNode>("BB_TestNode");

  const std::string xml_text = R"(

    <root BTCPP_format="4" >
        <BehaviorTree ID="MainTree">
            <Sequence>
                <BB_TestNode in_port="11"
                             out_port="{my_input_port}"/>

                <BB_TestNode in_port="{my_input_port}"
                             out_port="{my_input_port}" />

                <BB_TestNode in_port="{my_input_port}"
                             out_port="{my_output_port}" />
            </Sequence>
        </BehaviorTree>
    </root>)";

  auto bb = Blackboard::create();

  auto tree = factory.createTreeFromText(xml_text, bb);
  NodeStatus status = tree.tickWhileRunning();

  ASSERT_EQ(status, NodeStatus::SUCCESS);
  ASSERT_EQ(bb->get<int>("my_input_port"), 44);
  ASSERT_EQ(bb->get<int>("my_output_port"), 88);
}

TEST(BlackboardTest, TypoInPortName)
{
  BehaviorTreeFactory factory;
  factory.registerNodeType<BB_TestNode>("BB_TestNode");

  const std::string xml_text = R"(

    <root BTCPP_format="4" >
        <BehaviorTree ID="MainTree">
             <BB_TestNode inpuuuut_port="{value}" />
        </BehaviorTree>
    </root>)";

  ASSERT_THROW(auto tree = factory.createTreeFromText(xml_text), RuntimeError);
}

// NOTE: CheckPortType test moved to gtest_port_type_rules.cpp

class RefCountClass
{
public:
  RefCountClass(std::shared_ptr<int> value) : sptr_(std::move(value))
  {
    std::cout << "Constructor: ref_count " << sptr_.use_count() << std::endl;
  }

  RefCountClass(const RefCountClass& from) : sptr_(from.sptr_)
  {
    std::cout << "ctor copy: ref_count " << sptr_.use_count() << std::endl;
  }

  RefCountClass& operator=(const RefCountClass& from)
  {
    if(this != &from)
    {
      sptr_ = (from.sptr_);
      std::cout << "equal copied: ref_count " << sptr_.use_count() << std::endl;
    }
    return *this;
  }

  RefCountClass(RefCountClass&&) = default;
  RefCountClass& operator=(RefCountClass&&) = default;

  virtual ~RefCountClass()
  {
    std::cout << ("Destructor") << std::endl;
  }

  long refCount() const
  {
    return sptr_.use_count();
  }

private:
  std::shared_ptr<int> sptr_;
};

TEST(BlackboardTest, MoveVsCopy)
{
  auto blackboard = Blackboard::create();

  RefCountClass test(std::make_shared<int>());

  ASSERT_EQ(test.refCount(), 1);

  std::cout << ("----- before set -----") << std::endl;
  blackboard->set("testmove", test);
  std::cout << (" ----- after set -----") << std::endl;

  ASSERT_EQ(test.refCount(), 2);

  RefCountClass other(blackboard->get<RefCountClass>("testmove"));

  ASSERT_EQ(test.refCount(), 3);
}

TEST(BlackboardTest, CheckTypeSafety)
{
  //TODO check type safety when ports are created.
  // remember that std::string is considered a type erased type.

  bool is = std::is_constructible<BT::StringView, char*>::value;
  ASSERT_TRUE(is);

  is = std::is_constructible<BT::StringView, std::string>::value;
  ASSERT_TRUE(is);
}

#ifndef USE_SANITIZE_THREAD

TEST(BlackboardTest, AnyPtrLocked)
{
  auto blackboard = Blackboard::create();
  long value = 0;
  long* test_obj = &value;

  blackboard->set("testmove", test_obj);

  auto const timeout = std::chrono::milliseconds(250);

  // Safe way to access a pointer
  {
    std::atomic_llong cycles = 0;
    auto func = [&]() {
      auto start = std::chrono::system_clock::now();
      while((std::chrono::system_clock::now() - start) < timeout)
      {
        auto r1 = blackboard->getAnyLocked("testmove");
        auto value_ptr = (r1.get()->cast<long*>());
        (*value_ptr)++;
        cycles++;
      }
    };

    auto t1 = std::thread(func);  // other thread
    func();                       // this thread
    t1.join();

    // number of increments and cycles is expected to be the same
    ASSERT_EQ(cycles, value);
  }
  //------------------
  // UNSAFE way to access a pointer
  {
    std::atomic_llong cycles = 0;
    auto func = [&]() {
      auto start = std::chrono::system_clock::now();
      while((std::chrono::system_clock::now() - start) < timeout)
      {
        auto value_ptr = blackboard->get<long*>("testmove");
        (*value_ptr)++;
        cycles++;
      }
    };

    auto t1 = std::thread(func);
    func();
    t1.join();
    // since the operation value_ptr++ is not thread safe, cycle and value will unlikely be the same
    ASSERT_NE(cycles, value);
  }
}
#endif

// An entry removed from the blackboard must stay alive as long as an
// AnyPtrLocked refers to it, and removing it must never block, not even
// from the thread holding the lock.

TEST(BlackboardTest, AnyPtrLockedSurvivesUnset)
{
  auto blackboard = Blackboard::create();
  blackboard->set("value", 42);

  auto locked = blackboard->getAnyLocked("value");
  ASSERT_TRUE(bool(locked));

  blackboard->unset("value");
  ASSERT_TRUE(blackboard->getKeyNames().empty());

  // the entry must stay alive as long as we hold the lock
  ASSERT_EQ(locked.get()->cast<int>(), 42);

  locked = {};
  ASSERT_FALSE(bool(blackboard->getAnyLocked("value")));
}

TEST(BlackboardTest, AnyPtrLockedSurvivesClear)
{
  auto blackboard = Blackboard::create();
  blackboard->set("value", 42);

  auto locked = blackboard->getAnyLocked("value");
  ASSERT_TRUE(bool(locked));

#if defined(_MSC_VER)
#pragma warning(push)
#pragma warning(disable : 4996)
#else
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wdeprecated-declarations"
#endif
  blackboard->clear();  // deprecated, but still under test
#if defined(_MSC_VER)
#pragma warning(pop)
#else
#pragma GCC diagnostic pop
#endif
  ASSERT_TRUE(blackboard->getKeyNames().empty());
  ASSERT_EQ(locked.get()->cast<int>(), 42);
}

TEST(BlackboardTest, AnyPtrLockedSurvivesCloneInto)
{
  auto src = Blackboard::create();
  auto dst = Blackboard::create();
  dst->set("stale", 42);

  auto locked = dst->getAnyLocked("stale");
  ASSERT_TRUE(bool(locked));

  // "stale" doesn't exist in src, so cloneInto() removes it from dst
  src->cloneInto(*dst);
  ASSERT_TRUE(dst->getKeyNames().empty());
  ASSERT_EQ(locked.get()->cast<int>(), 42);
}

TEST(BlackboardTest, AnyPtrLockedSurvivesBlackboardDestruction)
{
  auto blackboard = Blackboard::create();
  blackboard->set("value", 42);

  auto locked = blackboard->getAnyLocked("value");
  ASSERT_TRUE(bool(locked));

  blackboard.reset();
  ASSERT_EQ(locked.get()->cast<int>(), 42);
}

TEST(BlackboardTest, AnyPtrLockedCrossUnsetDoesNotDeadlock)
{
  auto blackboard = Blackboard::create();
  blackboard->set("A", 1);
  blackboard->set("B", 2);

  // Each thread holds a lock on one entry and removes the other one, while
  // the other thread does the opposite.
  std::atomic<int> ready = 0;
  int values[2] = { 0, 0 };
  auto hold_and_unset = [&](const char* held, const char* removed, int& out) {
    auto locked = blackboard->getAnyLocked(held);
    ready++;
    while(ready < 2)
    {
      std::this_thread::yield();
    }
    blackboard->unset(removed);
    out = locked ? locked.get()->cast<int>() : 0;
  };

  std::thread t1(hold_and_unset, "A", "B", std::ref(values[0]));
  std::thread t2(hold_and_unset, "B", "A", std::ref(values[1]));
  t1.join();
  t2.join();

  ASSERT_EQ(values[0], 1);
  ASSERT_EQ(values[1], 2);
  ASSERT_TRUE(blackboard->getKeyNames().empty());
}

TEST(BlackboardTest, AnyPtrLockedDeferredEntryIsDestroyed)
{
  auto blackboard = Blackboard::create();
  auto value = std::make_shared<int>(42);
  std::weak_ptr<int> weak_value = value;
  blackboard->set("value", value);
  value.reset();

  {
    auto locked = blackboard->getAnyLocked("value");
    ASSERT_TRUE(bool(locked));
    blackboard->unset("value");
    // still alive, since we hold the lock
    ASSERT_FALSE(weak_value.expired());
  }
  // the lock was released: the entry is destroyed when the next one is
  // created (or removed)
  blackboard->set("other", 1);
  ASSERT_TRUE(weak_value.expired());
}

// Stress test, meaningful with ASan/TSan: readers hold an AnyPtrLocked while
// another thread keeps removing and re-creating the same entry.
TEST(BlackboardTest, AnyPtrLockedConcurrentUnsetStress)
{
  auto blackboard = Blackboard::create();
  std::atomic_bool stop = false;
  std::atomic_int reads = 0;

  auto reader = [&]() {
    while(!stop)
    {
      if(auto locked = blackboard->getAnyLocked("value"))
      {
        // set() inserts the entry before assigning the value: it may be empty.
        // Otherwise, read it while the writer may unset the key.
        if(!locked->empty())
        {
          ASSERT_EQ(locked->cast<int>(), 42);
          reads++;
        }
      }
    }
  };
  std::thread reader_a(reader);
  std::thread reader_b(reader);

  for(int i = 0; i < 5000; i++)
  {
    blackboard->set("value", 42);
    blackboard->unset("value");
  }
  // make sure that the readers had the chance to run
  blackboard->set("value", 42);
  while(reads == 0)
  {
    std::this_thread::yield();
  }
  stop = true;
  reader_a.join();
  reader_b.join();
}

TEST(BlackboardTest, SetStringView)
{
  auto bb = Blackboard::create();

  constexpr BT::StringView string_view_const = "BehaviorTreeCpp";
  bb->set("string_view", string_view_const);

  ASSERT_NO_THROW(bb->set("string_view", string_view_const));
}

TEST(ParserTest, Issue605_whitespaces)
{
  BT::BehaviorTreeFactory factory;

  const std::string xml_text = R"(
  <root BTCPP_format="4" >
    <BehaviorTree ID="MySubtree">
      <Script code=" sub_value:=false " />
    </BehaviorTree>

    <BehaviorTree ID="MainTree">
      <Sequence>
        <Script code=" my_value:=true " />
        <SubTree ID="MySubtree" sub_value="{my_value}  "/>
      </Sequence>
    </BehaviorTree>
  </root> )";

  factory.registerBehaviorTreeFromText(xml_text);
  auto tree = factory.createTree("MainTree");
  const auto status = tree.tickWhileRunning();

  for(auto const& subtree : tree.subtrees)
  {
    subtree->blackboard->debugMessage();
  }

  ASSERT_EQ(status, BT::NodeStatus::SUCCESS);
  ASSERT_EQ(false, tree.rootBlackboard()->get<bool>("my_value"));
}

class ComparisonNode : public BT::ConditionNode
{
public:
  ComparisonNode(const std::string& name, const BT::NodeConfiguration& config)
    : BT::ConditionNode(name, config)
  {}

  static BT::PortsList providedPorts()
  {
    return { BT::InputPort<int32_t>("first"), BT::InputPort<int32_t>("second"),
             BT::InputPort<std::string>("operator") };
  }

  BT::NodeStatus tick() override
  {
    int32_t firstValue = 0;
    int32_t secondValue = 0;
    std::string inputOperator;
    if(!getInput("first", firstValue) || !getInput("second", secondValue) ||
       !getInput("operator", inputOperator))
    {
      throw RuntimeError("can't access input");
    }
    if((inputOperator == "==" && firstValue == secondValue) ||
       (inputOperator == "!=" && firstValue != secondValue) ||
       (inputOperator == "<=" && firstValue <= secondValue) ||
       (inputOperator == ">=" && firstValue >= secondValue) ||
       (inputOperator == "<" && firstValue < secondValue) ||
       (inputOperator == ">" && firstValue > secondValue))
    {
      return BT::NodeStatus::SUCCESS;
    }
    // skipping the rest of the implementation
    return BT::NodeStatus::FAILURE;
  }
};

TEST(BlackboardTest, IssueSetBlackboard)
{
  BT::BehaviorTreeFactory factory;

  const std::string xml_text = R"(
  <root BTCPP_format="4" >
    <BehaviorTree ID="MySubtree">
      <ComparisonNode first="{value}" second="42" operator="==" />
    </BehaviorTree>

    <BehaviorTree ID="MainTree">
      <Sequence>
        <SetBlackboard value="42" output_key="value" />
        <SubTree ID="MySubtree" value="{value}  "/>
      </Sequence>
    </BehaviorTree>
  </root> )";

  factory.registerNodeType<ComparisonNode>("ComparisonNode");
  factory.registerBehaviorTreeFromText(xml_text);
  auto tree = factory.createTree("MainTree");
  const auto status = tree.tickWhileRunning();

  ASSERT_EQ(status, BT::NodeStatus::SUCCESS);
  ASSERT_EQ(42, tree.rootBlackboard()->get<int>("value"));
}

struct Point
{
  double x;
  double y;
};

// Template specialization to converts a string to Point.
namespace BT
{
template <>
[[nodiscard]] Point convertFromString(StringView str)
{
  // We expect real numbers separated by semicolons
  auto parts = splitString(str, ';');
  if(parts.size() != 2)
  {
    throw RuntimeError("invalid input)");
  }
  else
  {
    Point output{ 0.0, 0.0 };
    output.x = convertFromString<double>(parts[0]);
    output.y = convertFromString<double>(parts[1]);
    // std::cout << "Building a position 2d object " << output.x << "; " << output.y << "\n" << std::flush;
    return output;
  }
}
}  // end namespace BT

TEST(BlackboardTest, SetBlackboard_Issue725)
{
  BT::BehaviorTreeFactory factory;

  const std::string xml_text = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="MainTree">
      <SetBlackboard value="{first_point}" output_key="other_point" />
    </BehaviorTree>
  </root> )";

  factory.registerNodeType<DummyNodes::SaySomething>("SaySomething");
  factory.registerBehaviorTreeFromText(xml_text);
  auto tree = factory.createTree("MainTree");
  auto& blackboard = tree.subtrees.front()->blackboard;

  const Point point = { 2, 7 };
  blackboard->set("first_point", point);

  const auto status = tree.tickOnce();

  Point other_point = blackboard->get<Point>("other_point");

  ASSERT_EQ(status, BT::NodeStatus::SUCCESS);
  ASSERT_EQ(other_point.x, point.x);
  ASSERT_EQ(other_point.y, point.y);
}

TEST(BlackboardTest, NullOutputRemapping)
{
  auto bb = Blackboard::create();

  NodeConfig config;

  config.blackboard = bb;
  config.input_ports["in_port"] = "{my_input_port}";
  config.output_ports["out_port"] = "";
  bb->set("my_input_port", 11);

  BB_TestNode node("good_one", config);

  // This will throw because setOutput should fail in BB_TestNode::tick()
  ASSERT_ANY_THROW(node.executeTick());
}

TEST(BlackboardTest, BlackboardBackup)
{
  BT::BehaviorTreeFactory factory;

  const std::string xml_text = R"(
  <root BTCPP_format="4" >
    <BehaviorTree ID="MySubtree">
      <Sequence>
        <Script code=" important_value:= sub_value " />
        <Script code=" my_value=false " />
        <SaySomething message="{message}" />
      </Sequence>
    </BehaviorTree>
    <BehaviorTree ID="MainTree">
      <Sequence>
        <Script code=" my_value:=true; another_value:='hi' " />
        <SubTree ID="MySubtree" sub_value="true" message="{another_value}" _autoremap="true" />
      </Sequence>
    </BehaviorTree>
  </root> )";

  factory.registerNodeType<DummyNodes::SaySomething>("SaySomething");
  factory.registerBehaviorTreeFromText(xml_text);
  auto tree = factory.createTree("MainTree");

  // Blackboard Backup
  const auto bb_backup = BlackboardBackup(tree);

  std::vector<std::vector<std::string>> expected_keys;
  for(const auto& sub : tree.subtrees)
  {
    std::vector<std::string> keys;
    for(const auto& str_view : sub->blackboard->getKeyNames())
    {
      keys.push_back(std::string(str_view));
    }
    expected_keys.push_back(keys);
  }

  auto status = tree.tickWhileRunning();

  ASSERT_EQ(status, BT::NodeStatus::SUCCESS);

  // Restore Blackboard
  ASSERT_EQ(bb_backup.size(), tree.subtrees.size());
  BlackboardRestore(bb_backup, tree);

  for(size_t i = 0; i < tree.subtrees.size(); i++)
  {
    const auto keys = tree.subtrees[i]->blackboard->getKeyNames();
    ASSERT_EQ(expected_keys[i].size(), keys.size());
    for(size_t a = 0; a < keys.size(); a++)
    {
      ASSERT_EQ(expected_keys[i][a], keys[a]);
    }
  }
  status = tree.tickWhileRunning();
  ASSERT_EQ(status, BT::NodeStatus::SUCCESS);
}

TEST(BlackboardTest, BlackboardRestoreSizeMismatch)
{
  BT::BehaviorTreeFactory factory;

  const std::string one_subtree = R"(
  <root BTCPP_format="4" main_tree_to_execute="SmallTree">
    <BehaviorTree ID="SmallTree">
      <AlwaysSuccess />
    </BehaviorTree>
  </root> )";

  const std::string four_subtrees = R"(
  <root BTCPP_format="4" main_tree_to_execute="BigTree">
    <BehaviorTree ID="MySubtree">
      <AlwaysSuccess />
    </BehaviorTree>
    <BehaviorTree ID="BigTree">
      <Sequence>
        <SubTree ID="MySubtree" />
        <SubTree ID="MySubtree" name="second" />
        <SubTree ID="MySubtree" name="third" />
      </Sequence>
    </BehaviorTree>
  </root> )";

  auto small_tree = factory.createTreeFromText(one_subtree);
  const auto bb_backup = BlackboardBackup(small_tree);
  ASSERT_EQ(bb_backup.size(), 1u);

  auto big_tree = factory.createTreeFromText(four_subtrees);
  ASSERT_EQ(big_tree.subtrees.size(), 4u);

  // The backup is shorter than the number of subtrees: reject it instead of
  // indexing past the end of the vector.
  ASSERT_THROW(BlackboardRestore(bb_backup, big_tree), BT::RuntimeError);

  // A backup taken from the same tree must still be accepted.
  const auto big_backup = BlackboardBackup(big_tree);
  ASSERT_NO_THROW(BlackboardRestore(big_backup, big_tree));
}

TEST(BlackboardTest, ImportTreeFromJSONMatchesByName)
{
  BT::BehaviorTreeFactory factory;

  // The subtrees are created in the order [MainTree, Zeta, Alpha], but the
  // JSON object is sorted by name: [Alpha, MainTree, Zeta].
  const std::string xml_text = R"(
  <root BTCPP_format="4" main_tree_to_execute="MainTree">
    <BehaviorTree ID="MainTree">
      <Sequence>
        <Script code=" owner:='main' " />
        <SubTree ID="Zeta" />
        <SubTree ID="Alpha" />
      </Sequence>
    </BehaviorTree>
    <BehaviorTree ID="Zeta">
      <Script code=" owner:='zeta' " />
    </BehaviorTree>
    <BehaviorTree ID="Alpha">
      <Script code=" owner:='alpha'; only_in_alpha:=42 " />
    </BehaviorTree>
  </root> )";

  auto tree = factory.createTreeFromText(xml_text);
  ASSERT_EQ(tree.tickWhileRunning(), BT::NodeStatus::SUCCESS);
  ASSERT_EQ(tree.subtrees.size(), 3u);

  const std::vector<std::string> expected_owner = { "main", "zeta", "alpha" };

  // Each blackboard must be restored into the subtree it was exported from.
  const auto json = ExportTreeToJSON(tree);
  ImportTreeFromJSON(json, tree);

  for(size_t i = 0; i < tree.subtrees.size(); i++)
  {
    const auto& blackboard = tree.subtrees[i]->blackboard;
    ASSERT_EQ(blackboard->get<std::string>("owner"), expected_owner[i]);
  }
  // this entry exists only in the blackboard of the last subtree
  ASSERT_EQ(tree.subtrees[0]->blackboard->getEntry("only_in_alpha"), nullptr);
  ASSERT_EQ(tree.subtrees[1]->blackboard->getEntry("only_in_alpha"), nullptr);
  ASSERT_NE(tree.subtrees[2]->blackboard->getEntry("only_in_alpha"), nullptr);

  // A JSON that doesn't describe one of the subtrees is rejected, instead of
  // being imported into whichever subtree has the same position.
  auto renamed = json;
  renamed["Unknown"] = renamed["MainTree"];
  renamed.erase("MainTree");
  ASSERT_THROW(ImportTreeFromJSON(renamed, tree), std::runtime_error);
}

TEST(BlackboardTest, RootBlackboard)
{
  BT::BehaviorTreeFactory factory;

  const std::string xml_text = R"(
  <root BTCPP_format="4" >
    <BehaviorTree ID="SubA">
      <Sequence>
        <SubTree ID="SubB" />
        <Script code=" @var3:=3 " />
      </Sequence>
    </BehaviorTree>

    <BehaviorTree ID="SubB">
      <Sequence>
        <SaySomething message="{@msg}" />
        <Script code=" @var4:=4 " />
      </Sequence>
    </BehaviorTree>

    <BehaviorTree ID="Sub_Issue823">
      <BB_TestNode in_port="2" out_port="{@var5}" />
    </BehaviorTree>

    <BehaviorTree ID="MainTree">
      <Sequence>
        <Script code=" msg:='hello' " />
        <SubTree ID="SubA" />

        <Script code="@var5:=0" />
        <SubTree ID="Sub_Issue823" />

        <Script code=" var1:=1 " />
        <Script code=" @var2:=2 " />
      </Sequence>
    </BehaviorTree>
  </root> )";

  factory.registerNodeType<DummyNodes::SaySomething>("SaySomething");
  factory.registerNodeType<BB_TestNode>("BB_TestNode");
  factory.registerBehaviorTreeFromText(xml_text);
  auto tree = factory.createTree("MainTree");

  auto status = tree.tickWhileRunning();
  ASSERT_EQ(status, BT::NodeStatus::SUCCESS);

  ASSERT_EQ(1, tree.rootBlackboard()->get<int>("var1"));
  ASSERT_EQ(2, tree.rootBlackboard()->get<int>("var2"));
  ASSERT_EQ(3, tree.rootBlackboard()->get<int>("var3"));
  ASSERT_EQ(4, tree.rootBlackboard()->get<int>("var4"));
  ASSERT_EQ(4, tree.rootBlackboard()->get<int>("var5"));
}

TEST(BlackboardTest, RemapToRootBlackboard)
{
  // A subtree port remapped to a root key (XML: param="{@shared}") must resolve
  // to the "shared" entry in the root blackboard. createEntryImpl used to create
  // it as a literal "@shared" entry instead, so getEntry("param") -- which strips
  // the '@' and looks up "shared" in the root -- never found it again. That made
  // ImportBlackboardFromJSON dereference a null entry, and set()/get() disagree.
  auto root = Blackboard::create();
  auto child = Blackboard::create(root);
  child->addSubtreeRemapping("param", "@shared");

  nlohmann::json js;
  js["param"] = 42;
  ASSERT_NO_THROW(ImportBlackboardFromJSON(js, *child));

  ASSERT_EQ(42, child->get<int>("param"));
  ASSERT_EQ(42, root->get<int>("shared"));

  child->set("param", 7);
  ASSERT_EQ(7, child->get<int>("param"));
  ASSERT_EQ(7, root->get<int>("shared"));
}

TEST(BlackboardTest, TimestampedInterface)
{
  auto bb = BT::Blackboard::create();

  // still empty, expected to fail
  int value = 0;
  ASSERT_FALSE(bb->getStamped<int>("value"));
  ASSERT_FALSE(bb->getStamped("value", value));

  auto nsec_before = std::chrono::steady_clock::now().time_since_epoch().count();
  bb->set("value", 42);
  auto result = bb->getStamped<int>("value");
  auto stamp_opt = bb->getStamped<int>("value", value);

  ASSERT_EQ(result->value, 42);
  ASSERT_EQ(result->stamp.seq, 1);
  ASSERT_GE(result->stamp.time.count(), nsec_before);

  ASSERT_EQ(value, 42);
  ASSERT_TRUE(stamp_opt);
  ASSERT_EQ(stamp_opt->seq, 1);
  ASSERT_GE(stamp_opt->time.count(), nsec_before);

  //---------------------------------
  nsec_before = std::chrono::steady_clock::now().time_since_epoch().count();
  bb->set("value", 69);
  result = bb->getStamped<int>("value");
  stamp_opt = bb->getStamped<int>("value", value);

  ASSERT_EQ(result->value, 69);
  ASSERT_EQ(result->stamp.seq, 2);
  ASSERT_GE(result->stamp.time.count(), nsec_before);

  ASSERT_EQ(value, 69);
  ASSERT_TRUE(stamp_opt);
  ASSERT_EQ(stamp_opt->seq, 2);
  ASSERT_GE(stamp_opt->time.count(), nsec_before);
}

TEST(BlackboardTest, SetBlackboard_Upd_Ts_SeqId)
{
  BT::BehaviorTreeFactory factory;

  const std::string xml_text = R"(
  <root BTCPP_format="4">
    <BehaviorTree ID="MainTree">
      <Sequence>
        <Script code="other_point:=first_point" />
        <Sleep msec="5" />
        <SetBlackboard value="{second_point}" output_key="other_point" />
      </Sequence>
    </BehaviorTree>
  </root> )";

  factory.registerBehaviorTreeFromText(xml_text);
  auto tree = factory.createTree("MainTree");
  auto& blackboard = tree.subtrees.front()->blackboard;

  const Point point1 = { 2, 2 };
  const Point point2 = { 3, 3 };
  blackboard->set("first_point", point1);
  blackboard->set("second_point", point2);

  tree.tickExactlyOnce();
  const auto entry_ptr = blackboard->getEntry("other_point");
  const auto ts1 = entry_ptr->stamp;
  const auto seq_id1 = entry_ptr->sequence_id;
  tree.tickWhileRunning();
  const auto ts2 = entry_ptr->stamp;
  const auto seq_id2 = entry_ptr->sequence_id;

  ASSERT_GT(ts2.count(), ts1.count());
  ASSERT_GT(seq_id2, seq_id1);
}

// NOTE: SetBlackboard_ChangeType1 and SetBlackboard_ChangeType2 tests
// moved to gtest_port_type_rules.cpp

// Simple Action that updates an instance of Point in the blackboard
class UpdatePosition : public BT::SyncActionNode
{
public:
  UpdatePosition(const std::string& name, const BT::NodeConfig& config)
    : BT::SyncActionNode(name, config)
  {}

  BT::NodeStatus tick() override
  {
    const auto in_pos = getInput<Point>("pos_in");
    if(!in_pos.has_value())
      return BT::NodeStatus::FAILURE;
    Point _pos = in_pos.value();
    _pos.x += getInput<double>("x").value_or(0.0);
    _pos.y += getInput<double>("y").value_or(0.0);
    setOutput("pos_out", _pos);
    return BT::NodeStatus::SUCCESS;
  }

  static BT::PortsList providedPorts()
  {
    return { BT::InputPort<Point>("pos_in", { 0.0, 0.0 }, "Initial position"),
             BT::InputPort<double>("x"), BT::InputPort<double>("y"),
             BT::OutputPort<Point>("pos_out") };
  }

private:
};

TEST(BlackboardTest, SetBlackboard_WithPortRemapping)
{
  BT::BehaviorTreeFactory factory;

  const std::string xml_text = R"(
    <?xml version="1.0"?>
    <root BTCPP_format="4" main_tree_to_execute="MainTree">
      <BehaviorTree ID="MainTree">
          <Sequence>
              <SetBlackboard output_key="pos" value="0.0;0.0" />
              <Repeat num_cycles="3">
                  <Sequence>
                      <UpdatePosition pos_in="{pos}" x="0.1" y="0.2" pos_out="{pos}"/>
                      <SubTree ID="UpdPosPlus" _autoremap="true" new_pos="2.2;2.4" />
                      <Sleep msec="125"/>
                      <SetBlackboard output_key="pos" value="22.0;22.0" />
                  </Sequence>
              </Repeat>
          </Sequence>
      </BehaviorTree>
      <BehaviorTree ID="UpdPosPlus">
          <Sequence>
              <SetBlackboard output_key="pos" value="3.0;5.0" />
              <SetBlackboard output_key="pos" value="{new_pos}" />
          </Sequence>
      </BehaviorTree>
    </root>
  )";

  factory.registerNodeType<UpdatePosition>("UpdatePosition");
  factory.registerBehaviorTreeFromText(xml_text);
  auto tree = factory.createTree("MainTree");
  auto& blackboard = tree.subtrees.front()->blackboard;

  // First tick should succeed and update the value within the subtree
  ASSERT_NO_THROW(tree.tickExactlyOnce());

  const auto entry_ptr = blackboard->getEntry("pos");
  ASSERT_EQ(entry_ptr->value.type(), typeid(Point));

  const auto x = entry_ptr->value.cast<Point>().x;
  const auto y = entry_ptr->value.cast<Point>().y;
  ASSERT_EQ(x, 2.2);
  ASSERT_EQ(y, 2.4);

  // Tick till the end with no crashes
  ASSERT_NO_THROW(tree.tickWhileRunning(););
}

// Issue #408: debugMessage should show remapped entries from parent blackboard
TEST(BlackboardTest, DebugMessageShowsRemappedEntries_Issue408)
{
  // Create parent BB with a value
  auto parent_bb = Blackboard::create();
  parent_bb->set("parent_value", 42);

  // Create child BB with remapping
  auto child_bb = Blackboard::create(parent_bb);
  child_bb->addSubtreeRemapping("local_name", "parent_value");

  // Capture debugMessage output
  testing::internal::CaptureStdout();
  child_bb->debugMessage();
  std::string output = testing::internal::GetCapturedStdout();

  // The output should contain the remapped key with its type info from parent
  EXPECT_TRUE(output.find("local_name") != std::string::npos)
      << "debugMessage output should mention 'local_name'. Got: " << output;
  EXPECT_TRUE(output.find("parent_value") != std::string::npos)
      << "debugMessage output should mention 'parent_value'. Got: " << output;
  // The output should show the parent entry's type, not just the remapping
  EXPECT_TRUE(output.find("int") != std::string::npos) << "debugMessage output should "
                                                          "show the type of the remapped "
                                                          "entry. Got: "
                                                       << output;
}

// Issue #942: getLockedPortContent should return a valid locked reference
// even when the port is not explicitly declared in XML, as long as there is
// a default blackboard remapping (e.g., "{=}").
class ActionWithLockedPort : public SyncActionNode
{
public:
  ActionWithLockedPort(const std::string& name, const NodeConfig& config)
    : SyncActionNode(name, config)
  {}

  NodeStatus tick() override
  {
    auto any_locked = getLockedPortContent("value");
    if(!any_locked)
    {
      locked_valid = false;
      return NodeStatus::FAILURE;
    }
    locked_valid = true;
    // Assign a value through the locked reference
    any_locked.assign(42);
    return NodeStatus::SUCCESS;
  }

  static PortsList providedPorts()
  {
    return { BidirectionalPort<int>("value", "{=}", "A value with default BB remap") };
  }

  bool locked_valid = false;
};

TEST(BlackboardTest, GetLockedPortContentWithDefault_Issue942)
{
  // XML does NOT specify the "value" port — relies on default "{=}"
  std::string xml_txt = R"(
    <root BTCPP_format="4" >
      <BehaviorTree ID="Main">
        <ActionWithLockedPort/>
      </BehaviorTree>
    </root>)";

  BehaviorTreeFactory factory;
  factory.registerNodeType<ActionWithLockedPort>("ActionWithLockedPort");
  auto tree = factory.createTreeFromText(xml_txt);
  auto status = tree.tickWhileRunning();

  ASSERT_EQ(status, NodeStatus::SUCCESS);

  for(const auto& node : tree.subtrees.front()->nodes)
  {
    if(auto action = dynamic_cast<ActionWithLockedPort*>(node.get()))
    {
      ASSERT_TRUE(action->locked_valid);
    }
  }

  // The value should be accessible from the blackboard
  ASSERT_EQ(tree.rootBlackboard()->get<int>("value"), 42);
}

TEST(BlackboardTest, SetThroughSubtreeRemappingChecksType)
{
  // set() must apply the same type check and string conversion when the key
  // is remapped to the parent blackboard, like <SubTree local="{value}"> does.
  auto parent_bb = Blackboard::create();
  parent_bb->set("value", 42);  // strongly typed as int

  auto child_bb = Blackboard::create(parent_bb);
  child_bb->addSubtreeRemapping("local", "value");

  // a string that can't be converted to int is rejected, as it is on the parent
  ASSERT_ANY_THROW(parent_bb->set("value", std::string("garbage")));
  ASSERT_ANY_THROW(child_bb->set("local", std::string("garbage")));

  // the entry must keep both its declared type and its stored type
  const auto entry = parent_bb->getEntry("value");
  ASSERT_EQ(entry->info.type(), typeid(int));
  ASSERT_EQ(entry->value.type(), typeid(int));

  // a convertible string is parsed to the declared type, not stored as string
  child_bb->set("local", std::string("99"));
  ASSERT_EQ(entry->value.type(), typeid(int));
  ASSERT_EQ(parent_bb->get<int>("value"), 99);

  // a safe numeric conversion is accepted, as it is on the parent
  parent_bb->set("small", static_cast<uint8_t>(1));
  child_bb->addSubtreeRemapping("local_small", "small");
  ASSERT_NO_THROW(child_bb->set("local_small", 100));
  ASSERT_EQ(parent_bb->get<uint8_t>("small"), 100);
}

TEST(BlackboardTest, UnsetAutoRemappingKeepsPrivateKeysLocal)
{
  auto parent = Blackboard::create();
  auto child = Blackboard::create(parent);
  child->enableAutoRemapping(true);
  parent->set("shared", 42);
  parent->set("_private", 7);
  child->set("_private", 1);

  child->unset("shared");
  child->unset("_private");
  child->unset("_private");

  EXPECT_EQ(parent->getEntry("shared"), nullptr);
  EXPECT_EQ(child->getEntry("shared"), nullptr);
  EXPECT_EQ(child->getEntry("_private"), nullptr);
  EXPECT_EQ(parent->get<int>("_private"), 7);
}

TEST(BlackboardTest, UnsetFollowsNestedRemapping)
{
  auto root = Blackboard::create();
  auto middle = Blackboard::create(root);
  auto leaf = Blackboard::create(middle);
  middle->addSubtreeRemapping("middle_key", "root_key");
  leaf->addSubtreeRemapping("leaf_key", "middle_key");
  root->set("root_key", 42);

  leaf->unset("leaf_key");

  EXPECT_EQ(root->getEntry("root_key"), nullptr);
  EXPECT_EQ(middle->getEntry("middle_key"), nullptr);
  EXPECT_EQ(leaf->getEntry("leaf_key"), nullptr);
}

TEST(BlackboardTest, UnsetBlackboardNodeClearsRemappedSubtreeVariable)
{
  // clang-format off

  static const char* xml_text = R"(
<root BTCPP_format="4" main_tree_to_execute="Main">
  <BehaviorTree ID="Main">
    <Sequence>
      <Script code="remapped := 1; autoremapped := 2; root_key := 3"/>
      <SubTree ID="ClearRemapped" inner="{remapped}"/>
      <SubTree ID="ClearAutoremapped" _autoremap="true"/>
      <SubTree ID="ClearRoot"/>
    </Sequence>
  </BehaviorTree>

  <BehaviorTree ID="ClearRemapped">
    <UnsetBlackboard key="inner"/>
  </BehaviorTree>

  <BehaviorTree ID="ClearAutoremapped">
    <UnsetBlackboard key="autoremapped"/>
  </BehaviorTree>

  <BehaviorTree ID="ClearRoot">
    <UnsetBlackboard key="@root_key"/>
  </BehaviorTree>
</root>
)";

  // clang-format on

  BehaviorTreeFactory factory;
  auto tree = factory.createTreeFromText(xml_text);
  ASSERT_EQ(tree.tickWhileRunning(), NodeStatus::SUCCESS);

  auto root = tree.rootBlackboard();
  EXPECT_EQ(root->getEntry("remapped"), nullptr);
  EXPECT_EQ(root->getEntry("autoremapped"), nullptr);
  EXPECT_EQ(root->getEntry("root_key"), nullptr);
}

TEST(BlackboardTest, MultipleRootPrefixInKeyIsRejected)
{
  auto root = Blackboard::create();
  auto child = Blackboard::create(root);
  root->set("x", 42);

  ASSERT_EQ(child->get<int>("@x"), 42);
  ASSERT_NE(child->getEntry("@x"), nullptr);
  EXPECT_THROW(child->getEntry("@@x"), LogicError);
  EXPECT_THROW(child->set("@@x", 1), LogicError);
  EXPECT_THROW(child->unset("@@x"), LogicError);

  const std::string xml_text =
      "<root BTCPP_format=\"4\" main_tree_to_execute=\"Main\">"
      "<BehaviorTree ID=\"Main\"><UnsetBlackboard key=\"" +
      std::string(50000, '@') +
      "x\"/></BehaviorTree></root>";
  BehaviorTreeFactory factory;
  auto tree = factory.createTreeFromText(xml_text);
  EXPECT_THROW(tree.tickOnce(), std::exception);
}
