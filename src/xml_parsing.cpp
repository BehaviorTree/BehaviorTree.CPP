/*  Copyright (C) 2018-2025 Davide Faconti, Eurecat -  All Rights Reserved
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

#include "behaviortree_cpp/basic_types.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <functional>
#include <iostream>
#include <list>
#include <sstream>
#include <string>
#include <tuple>
#include <typeindex>
#include <unordered_set>

#if defined(_MSVC_LANG) && !defined(__clang__)
#define __bt_cplusplus (_MSC_VER == 1900 ? 201103L : _MSVC_LANG)
#else
#define __bt_cplusplus __cplusplus
#endif

#if defined(__linux) || defined(__linux__)
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wattributes"
#pragma GCC diagnostic ignored "-Wtype-limits"
#endif

#include "tinyxml2.h"

#if defined(__linux) || defined(__linux__)
#pragma GCC diagnostic pop
#endif

#include "behaviortree_cpp/utils/polymorphic_cast_registry.hpp"
#include "behaviortree_cpp/xml_parsing.h"

#include <filesystem>
#include <iterator>
#include <map>
#include <unordered_map>

#ifdef USING_ROS2
#include "ament_index_cpp/version.h"
#if AMENT_INDEX_CPP_VERSION_GTE(1, 13, 2)
#include <ament_index_cpp/get_package_share_path.hpp>
#else
#include <ament_index_cpp/get_package_share_directory.hpp>
#endif
#endif

#include "schematron_template.gen.h"

#include "behaviortree_cpp/blackboard.h"
#include "behaviortree_cpp/tree_node.h"
#include "behaviortree_cpp/utils/demangle_util.h"

namespace
{
std::string xsdAttributeType(const BT::PortInfo& port_info)
{
  if(port_info.direction() == BT::PortDirection::OUTPUT)
  {
    return "blackboardType";
  }
  const auto& type_info = port_info.type();
  if((type_info == typeid(int)) || (type_info == typeid(unsigned int)))
  {
    return "integerOrBlackboardType";
  }
  else if(type_info == typeid(double))
  {
    return "decimalOrBlackboardType";
  }
  else if(type_info == typeid(bool))
  {
    return "booleanOrBlackboardType";
  }
  else if(type_info == typeid(std::string))
  {
    return "stringOrBlackboardType";
  }

  return std::string();
}

}  // namespace

namespace BT
{
using namespace tinyxml2;

namespace
{
auto StrEqual = [](const char* str1, const char* str2) -> bool {
  return strcmp(str1, str2) == 0;
};

// Normalized form of an included file path, so that different spellings of
// the same file ("a.xml", "./a.xml", "dir/../a.xml") compare equal.
std::filesystem::path IncludeKey(const std::filesystem::path& absolute_path)
{
  std::error_code err;
  auto canonical = std::filesystem::weakly_canonical(absolute_path, err);
  return err ? absolute_path.lexically_normal() : canonical;
}

void validateModelName(const std::string& name, int line_number)
{
  const auto line_str = std::to_string(line_number);
  if(name.empty())
  {
    throw RuntimeError("Error at line ", line_str,
                       ": Model/Node type name cannot be empty");
  }
  if(name == "Root" || name == "root")
  {
    throw RuntimeError("Error at line ", line_str,
                       ": 'Root' is a reserved name and cannot be used as a node type");
  }
  if(char c = findForbiddenChar(name); c != '\0')
  {
    throw RuntimeError("Error at line ", line_str, ": Model name '", name,
                       "' contains forbidden character ", formatForbiddenChar(c));
  }
}

void validatePortName(const std::string& name, int line_number)
{
  const auto line_str = std::to_string(line_number);
  if(name.empty())
  {
    throw RuntimeError("Error at line ", line_str, ": Port name cannot be empty");
  }
  if(std::isdigit(static_cast<unsigned char>(name[0])) != 0)
  {
    throw RuntimeError("Error at line ", line_str, ": Port name '", name,
                       "' cannot start with a digit");
  }
  if(char c = findForbiddenChar(name); c != '\0')
  {
    throw RuntimeError("Error at line ", line_str, ": Port name '", name,
                       "' contains forbidden character ", formatForbiddenChar(c));
  }
  if(IsReservedAttribute(name))
  {
    throw RuntimeError("Error at line ", line_str, ": Port name '", name,
                       "' is a reserved attribute name");
  }
}

void validateInstanceName(const std::string& name, int line_number)
{
  // Instance name CAN be empty (defaults to model name)
  // Instance names are XML attribute VALUES, so they can contain spaces,
  // periods, and most characters. We only reject control characters that
  // are invalid in XML.
  if(name.empty())
  {
    return;
  }
  for(const char c : name)
  {
    const auto uc = static_cast<unsigned char>(c);
    // Only reject control characters that are invalid in XML
    // (XML allows tab=0x09, newline=0x0A, carriage return=0x0D)
    if(uc < 32 && uc != 0x09 && uc != 0x0A && uc != 0x0D)
    {
      const auto line_str = std::to_string(line_number);
      throw RuntimeError("Error at line ", line_str, ": Instance name '", name,
                         "' contains invalid control character (ASCII ",
                         std::to_string(static_cast<int>(uc)), ")");
    }
    if(uc == 127)
    {
      const auto line_str = std::to_string(line_number);
      throw RuntimeError("Error at line ", line_str, ": Instance name '", name,
                         "' contains invalid control character (ASCII 127)");
    }
  }
}

struct SubtreeModel
{
  std::unordered_map<std::string, BT::PortInfo> ports;
};

void parseSubtreeModelPorts(const XMLElement* sub_node, SubtreeModel& subtree_model)
{
  const std::pair<const char*, PortDirection> port_types[3] = {
    { "input_port", PortDirection::INPUT },
    { "output_port", PortDirection::OUTPUT },
    { "inout_port", PortDirection::INOUT }
  };

  for(const auto& [name, direction] : port_types)
  {
    for(auto port_node = sub_node->FirstChildElement(name); port_node != nullptr;
        port_node = port_node->NextSiblingElement(name))
    {
      PortInfo port(direction);
      auto port_name = port_node->Attribute("name");
      if(port_name == nullptr)
      {
        throw RuntimeError("Missing attribute [name] in port (SubTree model)");
      }
      validatePortName(port_name, port_node->GetLineNum());
      if(auto default_value = port_node->Attribute("default"))
      {
        port.setDefaultValue(default_value);
      }
      if(auto description = port_node->Attribute("description"))
      {
        port.setDescription(description);
      }
      subtree_model.ports[port_name] = std::move(port);
    }
  }
}

}  // namespace

struct XMLParser::PImpl
{
  TreeNode::Ptr createNodeFromXML(const XMLElement* element,
                                  const Blackboard::Ptr& blackboard,
                                  const TreeNode::Ptr& node_parent,
                                  const std::string& prefix_path, Tree& output_tree);

  void recursivelyCreateSubtree(const std::string& tree_ID, const std::string& tree_path,
                                const std::string& prefix_path, Tree& output_tree,
                                Blackboard::Ptr blackboard,
                                const TreeNode::Ptr& root_node,
                                std::unordered_set<std::string>& ancestors,
                                std::unordered_set<std::string>& subtree_paths,
                                int initial_depth);

  void getPortsRecursively(const XMLElement* element,
                           std::vector<std::string>& output_ports);

  void loadDocImpl(XMLDocument* doc, bool add_includes);

  // Load the document just appended to opened_documents, all or nothing.
  // Through <include>, one call loads several documents: on failure restore
  // the state from before the call and drop every document it opened, so none
  // stays the "first opened document" instantiateTree() reads
  // main_tree_to_execute from (issues #1266, #1282).
  void loadLastDocImpl(bool add_includes)
  {
    const auto doc_it = std::prev(opened_documents.end());
    auto roots_before = tree_roots;
    auto sources_before = tree_sources;
    auto models_before = subtree_models;
    auto path_before = current_path;
    const int suffix_before = suffix_count;
    try
    {
      loadDocImpl(doc_it->get(), add_includes);
    }
    catch(...)
    {
      tree_roots = std::move(roots_before);
      tree_sources = std::move(sources_before);
      subtree_models = std::move(models_before);
      current_path = std::move(path_before);
      suffix_count = suffix_before;
      opened_documents.erase(doc_it, opened_documents.end());
      throw;
    }
  }

  std::list<std::unique_ptr<XMLDocument> > opened_documents;
  std::map<std::string, const XMLElement*> tree_roots;
  std::unordered_map<std::string, std::string> tree_sources;

  const BehaviorTreeFactory* factory = nullptr;

  std::filesystem::path current_path;
  // files currently being loaded through <include>, used to detect cycles
  std::vector<std::filesystem::path> include_stack;
  std::map<std::string, SubtreeModel> subtree_models;

  int suffix_count = 0;

  explicit PImpl(const BehaviorTreeFactory& fact)
    : factory(&fact), current_path(std::filesystem::current_path())
  {}

  void clear()
  {
    suffix_count = 0;
    current_path = std::filesystem::current_path();
    opened_documents.clear();
    tree_roots.clear();
    tree_sources.clear();
  }

private:
  void loadSubtreeModel(const XMLElement* xml_root);
};

XMLParser::XMLParser(const BehaviorTreeFactory& factory) : _p(new PImpl(factory))
{}

XMLParser::XMLParser(XMLParser&& other) noexcept : _p(std::move(other._p))
{}

XMLParser& XMLParser::operator=(XMLParser&& other) noexcept
{
  this->_p = std::move(other._p);
  return *this;
}

XMLParser::~XMLParser()
{}

void XMLParser::loadFromFile(const std::filesystem::path& filepath, bool add_includes)
{
  _p->opened_documents.push_back(std::make_unique<XMLDocument>());

  XMLDocument* doc = _p->opened_documents.back().get();
  doc->LoadFile(filepath.string().c_str());

  _p->current_path = std::filesystem::absolute(filepath.parent_path());
  _p->include_stack = { IncludeKey(std::filesystem::absolute(filepath)) };

  _p->loadLastDocImpl(add_includes);
}

void XMLParser::loadFromText(const std::string& xml_text, bool add_includes)
{
  _p->opened_documents.push_back(std::make_unique<XMLDocument>());

  XMLDocument* doc = _p->opened_documents.back().get();
  doc->Parse(xml_text.c_str(), xml_text.size());

  _p->include_stack.clear();
  _p->loadLastDocImpl(add_includes);
}

std::vector<std::string> XMLParser::registeredBehaviorTrees() const
{
  std::vector<std::string> out;
  for(const auto& it : _p->tree_roots)
  {
    out.push_back(it.first);
  }
  return out;
}

void BT::XMLParser::PImpl::loadSubtreeModel(const XMLElement* xml_root)
{
  for(auto models_node = xml_root->FirstChildElement("TreeNodesModel");
      models_node != nullptr; models_node = models_node->NextSiblingElement("TreeNodesMo"
                                                                            "del"))
  {
    for(auto sub_node = models_node->FirstChildElement("SubTree"); sub_node != nullptr;
        sub_node = sub_node->NextSiblingElement("SubTree"))
    {
      auto subtree_id = sub_node->Attribute("ID");
      if(subtree_id == nullptr)
      {
        throw RuntimeError("Missing attribute 'ID' in SubTree element "
                           "within TreeNodesModel");
      }
      parseSubtreeModelPorts(sub_node, subtree_models[subtree_id]);
    }
  }
}

void XMLParser::PImpl::loadDocImpl(XMLDocument* doc, bool add_includes)
{
  if(doc->Error())
  {
    char buffer[512];
    std::ignore =
        snprintf(buffer, sizeof buffer, "Error parsing the XML: %s", doc->ErrorStr());
    throw RuntimeError(buffer);
  }

  const XMLElement* xml_root = doc->RootElement();
  if(xml_root == nullptr)
  {
    throw RuntimeError("Invalid XML: missing root element");
  }

  auto format = xml_root->Attribute("BTCPP_format");
  if(format == nullptr)
  {
    std::cout << "Warnings: The first tag of the XML (<root>) should contain the "
                 "attribute [BTCPP_format=\"4\"]\n"
              << "Please check if your XML is compatible with version 4.x of BT.CPP"
              << std::endl;
  }

  // recursively include other files
  for(auto incl_node = xml_root->FirstChildElement("include"); incl_node != nullptr;
      incl_node = incl_node->NextSiblingElement("include"))
  {
    if(!add_includes)
    {
      break;
    }

    const char* path_attr = incl_node->Attribute("path");
    if(path_attr == nullptr)
    {
      throw RuntimeError("Invalid <include> tag: missing 'path' attribute");
    }

#if __bt_cplusplus >= 202002L
    auto file_path{ std::filesystem::path(path_attr) };
#else
    auto file_path{ std::filesystem::u8path(path_attr) };
#endif

    const char* ros_pkg_relative_path = incl_node->Attribute("ros_pkg");

    if(ros_pkg_relative_path != nullptr)
    {
      if(file_path.is_absolute())
      {
        std::cout << "WARNING: <include path=\"...\"> contains an absolute path.\n"
                  << "Attribute [ros_pkg] will be ignored." << std::endl;
      }
      else
      {
        std::string ros_pkg_path;  // NOLINT(misc-const-correctness)
#if defined USING_ROS2
#if AMENT_INDEX_CPP_VERSION_GTE(1, 13, 2)
        std::filesystem::path pkg_share_dir =
            ament_index_cpp::get_package_share_path(ros_pkg_relative_path);
        ros_pkg_path = pkg_share_dir.string();
#else
        ros_pkg_path =
            ament_index_cpp::get_package_share_directory(ros_pkg_relative_path);
#endif
#else
        throw RuntimeError("Using attribute [ros_pkg] in <include>, but this library was "
                           "compiled without ROS support. Recompile the BehaviorTree.CPP "
                           "using catkin");
#endif
        file_path = std::filesystem::path(ros_pkg_path) / file_path;
      }
    }

    if(!file_path.is_absolute())
    {
      file_path = current_path / file_path;
    }

    // A file that includes itself, directly or through other files, would
    // otherwise recurse until the stack overflows.
    auto include_key = IncludeKey(file_path);
    if(std::find(include_stack.begin(), include_stack.end(), include_key) !=
       include_stack.end())
    {
      throw RuntimeError("Cyclic <include> detected: the file [", include_key.string(),
                         "] includes itself, directly or through other files");
    }

    opened_documents.push_back(std::make_unique<XMLDocument>());
    XMLDocument* next_doc = opened_documents.back().get();

    // change current path to the included file for handling additional relative paths
    const auto previous_path = current_path;
    current_path = std::filesystem::absolute(file_path.parent_path());

    include_stack.push_back(std::move(include_key));
    next_doc->LoadFile(file_path.string().c_str());
    // no rollback here: the top-level load call undoes the whole load
    loadDocImpl(next_doc, add_includes);
    include_stack.pop_back();

    // reset current path to the previous value
    current_path = previous_path;
  }

  // Collect the names of all nodes registered with the behavior tree factory
  std::unordered_map<std::string, BT::NodeType> registered_nodes;
  for(const auto& it : factory->manifests())
  {
    registered_nodes.insert({ it.first, it.second.type });
  }

  XMLPrinter printer;
  doc->Print(&printer);
  auto xml_text = std::string(printer.CStr(), size_t(printer.CStrSize()));

  // Verify the validity of the XML before adding any behavior trees to the parser's list of registered trees
  VerifyXML(xml_text, registered_nodes);

  loadSubtreeModel(xml_root);

  // Register each BehaviorTree within the XML
  const std::string source =
      include_stack.empty() ? "<inline XML>" : include_stack.back().string();
  std::unordered_set<std::string> ids_in_document;
  for(auto bt_node = xml_root->FirstChildElement("BehaviorTree"); bt_node != nullptr;
      bt_node = bt_node->NextSiblingElement("BehaviorTree"))
  {
    std::string tree_name;
    if(bt_node->Attribute("ID") != nullptr)
    {
      tree_name = bt_node->Attribute("ID");
    }
    else
    {
      tree_name = "BehaviorTree_" + std::to_string(suffix_count++);
    }

    // An ID that is already registered is replaced by the new definition.
    // Warn when the previous one came from another source, or from this same
    // document; reloading a file, or including it twice, stays silent.
    const auto previous = tree_sources.find(tree_name);
    const bool repeated_in_document = !ids_in_document.insert(tree_name).second;
    if(repeated_in_document ||
       (previous != tree_sources.end() && previous->second != source))
    {
      std::cout << "Warning: BehaviorTree ID [" << tree_name << "] in [" << source
                << "] replaces the one previously registered from ["
                << (repeated_in_document ? source : previous->second) << "]" << std::endl;
    }
    tree_roots[tree_name] = bt_node;
    tree_sources[tree_name] = source;
  }
}

void VerifyXML(const std::string& xml_text,
               const std::unordered_map<std::string, BT::NodeType>& registered_nodes)
{
  XMLDocument doc;
  auto xml_error = doc.Parse(xml_text.c_str(), xml_text.size());
  if(xml_error != tinyxml2::XML_SUCCESS)
  {
    char buffer[512];
    std::ignore =
        snprintf(buffer, sizeof buffer, "Error parsing the XML: %s", doc.ErrorName());
    throw RuntimeError(buffer);
  }

  //-------- Helper functions (lambdas) -----------------
  auto ThrowError = [&](int line_num, const std::string& text) {
    char buffer[512];
    std::ignore = snprintf(buffer, sizeof buffer, "Error at line %d: -> %s", line_num,
                           text.c_str());
    throw RuntimeError(buffer);
  };

  auto ChildrenCount = [](const XMLElement* parent_node) {
    int count = 0;
    for(auto node = parent_node->FirstChildElement(); node != nullptr;
        node = node->NextSiblingElement())
    {
      count++;
    }
    return count;
  };
  //-----------------------------

  const XMLElement* xml_root = doc.RootElement();

  if(xml_root == nullptr || !StrEqual(xml_root->Name(), "root"))
  {
    throw RuntimeError("The XML must have a root node called <root>");
  }
  //-------------------------------------------------
  auto models_root = xml_root->FirstChildElement("TreeNodesModel");
  auto meta_sibling = models_root != nullptr ? models_root->NextSiblingElement("TreeNodes"
                                                                               "Model") :
                                               nullptr;

  if(meta_sibling != nullptr)
  {
    ThrowError(meta_sibling->GetLineNum(), " Only a single node <TreeNodesModel> is "
                                           "supported");
  }
  if(models_root != nullptr)
  {
    // not having a MetaModel is not an error. But consider that the
    // Graphical editor needs it.
    for(auto node = xml_root->FirstChildElement(); node != nullptr;
        node = node->NextSiblingElement())
    {
      const std::string name = node->Name();
      if(name == "Action" || name == "Decorator" || name == "SubTree" ||
         name == "Condition" || name == "Control")
      {
        const char* ID = node->Attribute("ID");
        if(ID == nullptr)
        {
          ThrowError(node->GetLineNum(), "Error at line %d: -> The attribute "
                                         "[ID] is mandatory");
        }
      }
    }
  }
  //-------------------------------------------------

  int behavior_tree_count = 0;
  for(auto child = xml_root->FirstChildElement(); child != nullptr;
      child = child->NextSiblingElement())
  {
    behavior_tree_count++;
  }

  // function to be called recursively
  constexpr int kMaxNestingDepth = 256;
  std::function<void(const XMLElement*, int)> recursiveStep;

  recursiveStep = [&](const XMLElement* node, int depth) {
    if(depth > kMaxNestingDepth)
    {
      ThrowError(node->GetLineNum(), "Maximum XML nesting depth exceeded (limit: " +
                                         std::to_string(kMaxNestingDepth) +
                                         "). The XML is too deeply nested.");
    }
    const int children_count = ChildrenCount(node);
    const std::string name = node->Name();
    const std::string ID = node->Attribute("ID") != nullptr ? node->Attribute("ID") : "";
    const int line_number = node->GetLineNum();

    // Precondition: built-in XML element types must define attribute [ID]
    const bool is_builtin =
        (name == "Decorator" || name == "Action" || name == "Condition" ||
         name == "Control" || name == "SubTree");
    if(is_builtin && ID.empty())
    {
      ThrowError(line_number,
                 std::string("The tag <") + name + "> must have the attribute [ID]");
    }

    if(name == "BehaviorTree")
    {
      if(ID.empty() && behavior_tree_count > 1)
      {
        ThrowError(line_number, "The tag <BehaviorTree> must have the attribute [ID]");
      }
      // Validate BehaviorTree ID as a model name
      if(!ID.empty())
      {
        validateModelName(ID, line_number);
      }
      if(registered_nodes.count(ID) != 0)
      {
        ThrowError(line_number, "The attribute [ID] of tag <BehaviorTree> must not use "
                                "the name of a registered Node");
      }
      if(children_count != 1)
      {
        ThrowError(line_number, "The tag <BehaviorTree> with ID '" + ID +
                                    "' must have exactly 1 child");
      }
    }
    else if(name == "SubTree")
    {
      if(children_count != 0)
      {
        ThrowError(line_number,
                   "<SubTree> with ID '" + ID + "' should not have any child");
      }
      // Validate SubTree ID as a model name
      validateModelName(ID, line_number);
      if(registered_nodes.count(ID) != 0)
      {
        ThrowError(line_number, "The attribute [ID] of tag <SubTree> must not use the "
                                "name of a registered Node");
      }
    }
    else
    {
      // use ID for builtin node types, otherwise use the element name
      const auto lookup_name = is_builtin ? ID : name;
      // Validate the resolved node type name for both compact and explicit forms.
      validateModelName(lookup_name, line_number);
      const auto search = registered_nodes.find(lookup_name);
      const bool found = (search != registered_nodes.end());
      if(!found)
      {
        ThrowError(line_number, std::string("Node not recognized: ") + lookup_name);
      }

      const auto node_type = search->second;
      const std::string& registered_name = search->first;

      if(node_type == NodeType::DECORATOR)
      {
        if(children_count != 1)
        {
          ThrowError(line_number, std::string("The node '") + registered_name +
                                      "' must have exactly 1 child");
        }
      }
      else if(node_type == NodeType::CONTROL)
      {
        if(children_count == 0)
        {
          ThrowError(line_number, std::string("The node '") + registered_name +
                                      "' must have 1 or more children");
        }
        if(registered_name == "TryCatch" && children_count < 2)
        {
          ThrowError(line_number, std::string("The node 'TryCatch' must have "
                                              "at least 2 children"));
        }
        if(registered_name == "Finally" && children_count != 2)
        {
          ThrowError(line_number, std::string("The node 'Finally' must have "
                                              "exactly 2 children"));
        }
        if(registered_name == "ReactiveSequence")
        {
          size_t async_count = 0;
          for(auto child = node->FirstChildElement(); child != nullptr;
              child = child->NextSiblingElement())
          {
            std::string child_name = child->Name();
            // Generic node tags carry their registered name in ID, just as in
            // the recursive validation below. SubTree keeps its own node type.
            if(child_name == "Action" || child_name == "Condition" ||
               child_name == "Control" || child_name == "Decorator")
            {
              const char* child_id = child->Attribute("ID");
              if(child_id != nullptr && child_id[0] != '\0')
              {
                child_name = child_id;
              }
            }
            const auto child_search = registered_nodes.find(child_name);
            if(child_search == registered_nodes.end())
            {
              ThrowError(child->GetLineNum(),
                         std::string("Unknown node type: ") + child_name);
            }
            const auto child_type = child_search->second;
            // Only the asynchronous CONTROL nodes can be detected here: the
            // manifest does not record whether an ACTION is asynchronous, so
            // async leaf actions are not caught.
            if(child_type == NodeType::CONTROL &&
               ((child_name == "AsyncSequence") || (child_name == "AsyncFallback")))
            {
              ++async_count;
              if(async_count > 1)
              {
                ThrowError(line_number, std::string("A ReactiveSequence cannot have "
                                                    "more than one async child."));
              }
            }
          }
        }
      }
      else if(node_type == NodeType::ACTION || node_type == NodeType::CONDITION)
      {
        if(children_count != 0)
        {
          ThrowError(line_number, std::string("The node '") + registered_name +
                                      "' must not have any child");
        }
      }
    }
    //recursion
    for(auto child = node->FirstChildElement(); child != nullptr;
        child = child->NextSiblingElement())
    {
      recursiveStep(child, depth + 1);
    }
  };

  for(auto bt_root = xml_root->FirstChildElement("BehaviorTree"); bt_root != nullptr;
      bt_root = bt_root->NextSiblingElement("BehaviorTree"))
  {
    recursiveStep(bt_root, 0);
  }
}

Tree XMLParser::instantiateTree(const Blackboard::Ptr& root_blackboard,
                                std::string main_tree_ID)
{
  Tree output_tree;

  // use the main_tree_to_execute argument if it was provided by the user
  // or the one in the FIRST document opened
  if(main_tree_ID.empty())
  {
    if(_p->opened_documents.empty())
    {
      throw RuntimeError("XMLParser::instantiateTree: no XML document was loaded");
    }
    XMLElement* first_xml_root = _p->opened_documents.front()->RootElement();

    if(auto main_tree_attribute = first_xml_root->Attribute("main_tree_to_execute"))
    {
      main_tree_ID = main_tree_attribute;
    }
    else if(_p->tree_roots.size() == 1)
    {
      // special case: there is only one registered BT.
      main_tree_ID = _p->tree_roots.begin()->first;
    }
    else
    {
      throw RuntimeError("[main_tree_to_execute] was not specified correctly");
    }
  }

  //--------------------------------------
  if(!root_blackboard)
  {
    throw RuntimeError("XMLParser::instantiateTree needs a non-empty "
                       "root_blackboard");
  }

  std::unordered_set<std::string> ancestors;
  std::unordered_set<std::string> subtree_paths;
  _p->recursivelyCreateSubtree(main_tree_ID, {}, {}, output_tree, root_blackboard,
                               TreeNode::Ptr(), ancestors, subtree_paths, 0);
  output_tree.initialize();
  return output_tree;
}

void XMLParser::clearInternalState()
{
  _p->clear();
}

TreeNode::Ptr XMLParser::PImpl::createNodeFromXML(const XMLElement* element,
                                                  const Blackboard::Ptr& blackboard,
                                                  const TreeNode::Ptr& node_parent,
                                                  const std::string& prefix_path,
                                                  Tree& output_tree)
{
  const auto element_name = element->Name();
  const auto element_ID = element->Attribute("ID");

  auto node_type = convertFromString<NodeType>(element_name);
  // name used by the factory
  std::string type_ID;

  if(node_type == NodeType::UNDEFINED)
  {
    // This is the case of nodes like <MyCustomAction>
    // check if the factory has this name
    if(factory->builders().count(element_name) == 0)
    {
      throw RuntimeError(element_name, " is not a registered node");
    }
    type_ID = element_name;

    if(element_ID != nullptr)
    {
      throw RuntimeError("Attribute [ID] is not allowed in <", type_ID, ">");
    }
  }
  else
  {
    // in this case, it is mandatory to have a field "ID"
    if(element_ID == nullptr)
    {
      throw RuntimeError("Attribute [ID] is mandatory in <", type_ID, ">");
    }
    type_ID = element_ID;
  }

  // By default, the instance name is equal to ID, unless the
  // attribute [name] is present.
  const char* attr_name = element->Attribute("name");
  const std::string instance_name = (attr_name != nullptr) ? attr_name : type_ID;

  // Validate instance name if explicitly provided
  if(attr_name != nullptr)
  {
    validateInstanceName(instance_name, element->GetLineNum());
  }

  const TreeNodeManifest* manifest = nullptr;

  auto manifest_it = factory->manifests().find(type_ID);
  if(manifest_it != factory->manifests().end())
  {
    manifest = &manifest_it->second;
  }

  PortsRemapping port_remap;
  NonPortAttributes other_attributes;

  for(const XMLAttribute* att = element->FirstAttribute(); att != nullptr;
      att = att->Next())
  {
    const std::string port_name = att->Name();
    const std::string port_value = att->Value();
    if(IsAllowedPortName(port_name))
    {
      if(manifest != nullptr)
      {
        auto port_model_it = manifest->ports.find(port_name);
        if(port_model_it == manifest->ports.end())
        {
          throw RuntimeError(StrCat("a port with name [", port_name,
                                    "] is found in the XML (<", element->Name(),
                                    ">, line ", std::to_string(att->GetLineNum()),
                                    ") but not in the providedPorts() of its "
                                    "registered node type."));
        }
        else
        {
          const auto& port_model = port_model_it->second;
          const bool is_blackboard = port_value.size() >= 3 &&
                                     port_value.front() == '{' &&
                                     port_value.back() == '}';
          // let's test already if conversion is possible
          if(!is_blackboard && port_model.converter() && port_model.isStronglyTyped())
          {
            // This may throw
            try
            {
              port_model.converter()(port_value);
            }
            catch(const std::exception&)
            {
              auto msg = StrCat("The port with name \"", port_name, "\" and value \"",
                                port_value, "\" can not be converted to ",
                                port_model.typeName());
              throw LogicError(msg);
            }
          }
        }
      }

      port_remap[port_name] = port_value;
    }
    else if(!IsReservedAttribute(port_name))
    {
      // The name may still match a declared port. validatePortName only rejects
      // a leading digit, so a SubTree model can declare
      // <input_port name="_myPort"/>, a name IsAllowedPortName refuses and no
      // C++ InputPort() can create. Falling through to other_attributes would
      // drop the remapping without a word and leave the node on its declared
      // default, so report it instead.
      bool is_declared_port = manifest != nullptr && manifest->ports.count(port_name) > 0;
      if(!is_declared_port && node_type == NodeType::SUBTREE)
      {
        auto model_it = subtree_models.find(type_ID);
        is_declared_port = model_it != subtree_models.end() &&
                           model_it->second.ports.count(port_name) > 0;
      }
      if(is_declared_port)
      {
        const std::string reason = " and is declared, but the name cannot be used"
                                   " as a port. A port name must begin with an"
                                   " alphabetic character. Rename the port, for"
                                   " example [_my_port] to [my_port].";
        throw RuntimeError(StrCat("A port with name [", port_name,
                                  "] is found in the XML (", type_ID, ", line ",
                                  std::to_string(element->GetLineNum()), ")", reason));
      }
      other_attributes[port_name] = port_value;
    }
  }

  NodeConfig config;
  config.blackboard = blackboard;
  config.path = prefix_path + instance_name;
  config.uid = output_tree.getUID();
  config.manifest = manifest;

  if(type_ID == instance_name)
  {
    config.path += std::string("::") + std::to_string(config.uid);
  }

  auto AddCondition = [&](auto& conditions, const char* attr_name, auto ID) {
    if(auto script = element->Attribute(attr_name))
    {
      conditions.insert({ ID, std::string(script) });
      other_attributes.erase(attr_name);
    }
  };

  for(int i = 0; i < int(PreCond::COUNT_); i++)
  {
    auto pre = static_cast<PreCond>(i);
    AddCondition(config.pre_conditions, toStr(pre).c_str(), pre);
  }
  for(int i = 0; i < int(PostCond::COUNT_); i++)
  {
    auto post = static_cast<PostCond>(i);
    AddCondition(config.post_conditions, toStr(post).c_str(), post);
  }

  config.other_attributes = other_attributes;
  //---------------------------------------------
  TreeNode::Ptr new_node;

  if(node_type == NodeType::SUBTREE)
  {
    config.input_ports = port_remap;
    new_node =
        factory->instantiateTreeNode(instance_name, toStr(NodeType::SUBTREE), config);
    // If a substitution rule replaced the SubTree with a different node
    // (e.g. a TestNode), the dynamic_cast will return nullptr.
    auto subtree_node = dynamic_cast<SubTreeNode*>(new_node.get());
    if(subtree_node != nullptr)
    {
      subtree_node->setSubtreeID(type_ID);
    }
  }
  else
  {
    if(manifest == nullptr)
    {
      auto msg = StrCat("Missing manifest for element_ID: ", element_ID,
                        ". It shouldn't happen. Please report this issue.");
      throw RuntimeError(msg);
    }

    //Check that name in remapping can be found in the manifest
    for(const auto& [name_in_subtree, remap_value] : port_remap)
    {
      std::ignore = remap_value;  // unused in this loop
      if(manifest->ports.count(name_in_subtree) == 0)
      {
        throw RuntimeError("Possible typo? In the XML, you tried to remap port \"",
                           name_in_subtree, "\" in node [", config.path, "(type ",
                           type_ID,
                           ")], but the manifest/model of this node does not contain a "
                           "port "
                           "with this name.");
      }
    }

    // Initialize the ports in the BB to set the type
    for(const auto& [port_name, port_info] : manifest->ports)
    {
      auto remap_it = port_remap.find(port_name);
      if(remap_it == port_remap.end())
      {
        continue;
      }
      const StringView remapped_port = remap_it->second;

      if(auto param_res = TreeNode::getRemappedKey(port_name, remapped_port))
      {
        // port_key will contain the key to find the entry in the blackboard
        const auto port_key = static_cast<std::string>(param_res.value());

        // if the entry already exists, check that the type is the same
        if(auto prev_info = blackboard->entryInfo(port_key))
        {
          // Check consistency of types.
          bool port_type_mismatch =
              (prev_info->isStronglyTyped() && port_info.isStronglyTyped() &&
               prev_info->type() != port_info.type());

          // Allow polymorphic cast for INPUT ports (Issue #943)
          // If a registered conversion exists (upcast or downcast), allow the
          // connection. Downcasts use dynamic_pointer_cast and may fail at runtime.
          if(port_type_mismatch && port_info.direction() == PortDirection::INPUT)
          {
            if(factory->polymorphicCastRegistry().isConvertible(prev_info->type(),
                                                                port_info.type()))
            {
              port_type_mismatch = false;
            }
          }

          // special case related to convertFromString
          bool const string_input = (prev_info->type() == typeid(std::string));

          if(port_type_mismatch && !string_input)
          {
            blackboard->debugMessage();

            throw RuntimeError("The creation of the tree failed because the port [",
                               port_key, "] was initially created with type [",
                               demangle(prev_info->type()), "] and, later type [",
                               demangle(port_info.type()), "] was used somewhere else.");
          }
        }
        else
        {
          // not found, insert for the first time.
          blackboard->createEntry(port_key, port_info);
        }
      }
    }

    // Set the port direction in config
    for(const auto& remap_it : port_remap)
    {
      const auto& port_name = remap_it.first;
      auto port_it = manifest->ports.find(port_name);
      if(port_it != manifest->ports.end())
      {
        auto direction = port_it->second.direction();
        if(direction != PortDirection::OUTPUT)
        {
          config.input_ports.insert(remap_it);
        }
        if(direction != PortDirection::INPUT)
        {
          config.output_ports.insert(remap_it);
        }
      }
    }

    // use default value if available for empty ports. Only inputs
    for(const auto& port_it : manifest->ports)
    {
      const std::string& port_name = port_it.first;
      const PortInfo& port_info = port_it.second;

      const auto direction = port_info.direction();
      const auto& default_string = port_info.defaultValueString();
      if(!default_string.empty())
      {
        if(direction != PortDirection::OUTPUT && config.input_ports.count(port_name) == 0)
        {
          config.input_ports.insert({ port_name, default_string });
        }

        if(direction != PortDirection::INPUT &&
           config.output_ports.count(port_name) == 0 &&
           TreeNode::isBlackboardPointer(default_string))
        {
          config.output_ports.insert({ port_name, default_string });
        }
      }
    }

    new_node = factory->instantiateTreeNode(instance_name, type_ID, config);
  }

  // add the pointer of this node to the parent
  if(node_parent != nullptr)
  {
    if(auto* control_parent = dynamic_cast<ControlNode*>(node_parent.get()))
    {
      control_parent->addChild(new_node.get());
    }
    else if(auto* decorator_parent = dynamic_cast<DecoratorNode*>(node_parent.get()))
    {
      decorator_parent->setChild(new_node.get());
    }
  }

  return new_node;
}

void BT::XMLParser::PImpl::recursivelyCreateSubtree(
    const std::string& tree_ID, const std::string& tree_path,
    const std::string& prefix_path, Tree& output_tree, Blackboard::Ptr blackboard,
    const TreeNode::Ptr& root_node, std::unordered_set<std::string>& ancestors,
    std::unordered_set<std::string>& subtree_paths, int initial_depth)
{
  if(!ancestors.insert(tree_ID).second)
  {
    throw RuntimeError("Recursive behavior tree cycle detected: tree '", tree_ID,
                       "' references itself (directly or indirectly)");
  }
  // The limit covers the total depth: the XML nesting inside each tree plus
  // the chain of nested SubTrees, because both recurse on the stack.
  // A SubTree adds one more stack frame (this function), so it counts as
  // two levels.
  constexpr int kMaxNestingDepth = 256;
  std::function<void(const TreeNode::Ptr&, Tree::Subtree::Ptr, std::string,
                     const XMLElement*, int)>
      recursiveStep;

  recursiveStep = [&](TreeNode::Ptr parent_node, Tree::Subtree::Ptr subtree,
                      std::string prefix, const XMLElement* element, int depth) {
    if(depth > kMaxNestingDepth)
    {
      throw RuntimeError("Maximum XML nesting depth exceeded during tree "
                         "instantiation (limit: ",
                         std::to_string(kMaxNestingDepth),
                         "). The XML, including nested SubTrees, is too deeply "
                         "nested.");
    }
    // create the node
    auto node = createNodeFromXML(element, blackboard, parent_node, prefix, output_tree);
    subtree->nodes.push_back(node);

    // common case: iterate through all children
    if(node->type() != NodeType::SUBTREE)
    {
      for(auto child_element = element->FirstChildElement(); child_element != nullptr;
          child_element = child_element->NextSiblingElement())
      {
        recursiveStep(node, subtree, prefix, child_element, depth + 1);
      }
    }
    else  // special case: SubTreeNode
    {
      auto new_bb = Blackboard::create(blackboard);
      // Inherit polymorphic cast registry from factory (Issue #943)
      new_bb->setPolymorphicCastRegistry(factory->polymorphicCastRegistryPtr());
      const std::string subtree_ID = element->Attribute("ID");
      std::unordered_map<std::string, std::string> subtree_remapping;
      bool do_autoremap = false;

      for(auto attr = element->FirstAttribute(); attr != nullptr; attr = attr->Next())
      {
        const std::string attr_name = attr->Name();
        std::string attr_value = attr->Value();
        if(attr_value == "{=}")
        {
          attr_value = StrCat("{", attr_name, "}");
        }

        if(attr_name == "_autoremap")
        {
          do_autoremap = convertFromString<bool>(attr_value);
          new_bb->enableAutoRemapping(do_autoremap);
          continue;
        }
        if(!IsAllowedPortName(attr->Name()))
        {
          continue;
        }
        subtree_remapping.insert({ attr_name, attr_value });
      }
      // check if this subtree has a model. If it does,
      // we want to check if all the mandatory ports were remapped and
      // add default ones, if necessary
      auto subtree_model_it = subtree_models.find(subtree_ID);
      if(subtree_model_it != subtree_models.end())
      {
        const auto& subtree_model_ports = subtree_model_it->second.ports;
        // check if:
        // - remapping contains mondatory ports
        // - if any of these has default value
        for(const auto& [port_name, port_info] : subtree_model_ports)
        {
          auto it = subtree_remapping.find(port_name);
          const auto& default_value = port_info.defaultValueString();
          // _autoremap shares the port with the parent key of the same name; if
          // that key doesn't exist (yet), an input port gets its literal default
          // (#1271). NOTE: checked at creation time, so a parent key created
          // later (e.g. by a Script) is shadowed by the default.
          if(it == subtree_remapping.end() && do_autoremap &&
             port_info.direction() == PortDirection::INPUT && !default_value.empty() &&
             !TreeNode::isBlackboardPointer(default_value) &&
             !new_bb->getEntry(port_name))
          {
            subtree_remapping.insert({ port_name, default_value });
          }
          // don't override existing remapping
          if(it == subtree_remapping.end() && !do_autoremap)
          {
            // remapping is not explicitly defined in the XML: use the model
            if(port_info.defaultValue().empty())
            {
              auto msg = StrCat("In the <TreeNodesModel> the <Subtree ID=\"", subtree_ID,
                                "\"> is defining a mandatory port called [", port_name,
                                "], but you are not remapping it");
              throw RuntimeError(msg);
            }
            else
            {
              subtree_remapping.insert({ port_name, port_info.defaultValueString() });
            }
          }
        }
      }

      for(const auto& [attr_name, attr_value] : subtree_remapping)
      {
        if(TreeNode::isBlackboardPointer(attr_value))
        {
          // do remapping
          const StringView port_name = TreeNode::stripBlackboardPointer(attr_value);
          new_bb->addSubtreeRemapping(attr_name, port_name);
        }
        else
        {
          // constant string: just set that constant value into the BB.
          // It must stay a string, so that each port converts it to its own type
          // (#1246); Script arithmetic converts numeric strings when needed.
          // IMPORTANT: this must not be autoremapped!!!
          new_bb->enableAutoRemapping(false);
          new_bb->set(attr_name, static_cast<std::string>(attr_value));
          new_bb->enableAutoRemapping(do_autoremap);
        }
      }

      std::string subtree_path = subtree->instance_name;
      if(!subtree_path.empty())
      {
        subtree_path += "/";
      }
      if(auto name = element->Attribute("name"))
      {
        subtree_path += name;
      }
      else
      {
        subtree_path += subtree_ID + "::" + std::to_string(node->UID());
      }

      // Check if the path already exists - duplicate paths cause issues in Groot2
      // and TreeObserver (see Groot2 issue #56). The set mirrors the
      // instance_name of every Subtree appended to output_tree so far, which
      // keeps this check O(1) instead of rescanning all previous subtrees
      // for every new one (quadratic in the number of SubTree instances,
      // which a small XML can amplify through nested SubTree references).
      if(subtree_paths.count(subtree_path) != 0)
      {
        throw RuntimeError("Duplicate SubTree path detected: '", subtree_path,
                           "'. SubTree nodes in the same tree cannot share a 'name' "
                           "attribute, even under different parent nodes. "
                           "Please use unique names or omit the 'name' attribute "
                           "to auto-generate unique paths.");
      }

      recursivelyCreateSubtree(subtree_ID,
                               subtree_path,        // name
                               subtree_path + "/",  //prefix
                               output_tree, new_bb, node, ancestors, subtree_paths,
                               depth + 2);
    }
  };

  auto it = tree_roots.find(tree_ID);
  if(it == tree_roots.end())
  {
    throw std::runtime_error(std::string("Can't find a tree with name: ") + tree_ID);
  }

  auto root_element = it->second->FirstChildElement();

  //-------- start recursion -----------

  // Append a new subtree to the list
  auto new_tree = std::make_shared<Tree::Subtree>();
  new_tree->blackboard = blackboard;
  new_tree->instance_name = tree_path;
  new_tree->tree_ID = tree_ID;
  output_tree.subtrees.push_back(new_tree);
  subtree_paths.insert(tree_path);

  recursiveStep(root_node, new_tree, prefix_path, root_element, initial_depth);
  ancestors.erase(tree_ID);
}

void XMLParser::PImpl::getPortsRecursively(const XMLElement* element,
                                           std::vector<std::string>& output_ports)
{
  for(const XMLAttribute* attr = element->FirstAttribute(); attr != nullptr;
      attr = attr->Next())
  {
    const char* attr_name = attr->Name();
    const char* attr_value = attr->Value();
    if(IsAllowedPortName(attr_name) && TreeNode::isBlackboardPointer(attr_value))
    {
      auto port_name = TreeNode::stripBlackboardPointer(attr_value);
      output_ports.push_back(static_cast<std::string>(port_name));
    }
  }

  for(auto child_element = element->FirstChildElement(); child_element != nullptr;
      child_element = child_element->NextSiblingElement())
  {
    getPortsRecursively(child_element, output_ports);
  }
}

namespace
{
void addNodeModelToXML(const TreeNodeManifest& model, XMLDocument& doc,
                       XMLElement* model_root)
{
  XMLElement* element = doc.NewElement(toStr(model.type).c_str());
  element->SetAttribute("ID", model.registration_ID.c_str());

  // PortsList is unordered: sort by direction, then by name, so that the
  // output (and the order shown in Groot2) is deterministic.
  std::vector<const PortsList::value_type*> sorted_ports;
  sorted_ports.reserve(model.ports.size());
  for(const auto& port : model.ports)
  {
    sorted_ports.push_back(&port);
  }
  std::sort(sorted_ports.begin(), sorted_ports.end(),
            [](const auto* lhs, const auto* rhs) {
              const auto lhs_dir = lhs->second.direction();
              const auto rhs_dir = rhs->second.direction();
              return lhs_dir != rhs_dir ? lhs_dir < rhs_dir : lhs->first < rhs->first;
            });

  for(const auto* port : sorted_ports)
  {
    const auto& [port_name, port_info] = *port;
    XMLElement* port_element = nullptr;
    switch(port_info.direction())
    {
      case PortDirection::INPUT:
        port_element = doc.NewElement("input_port");
        break;
      case PortDirection::OUTPUT:
        port_element = doc.NewElement("output_port");
        break;
      case PortDirection::INOUT:
        port_element = doc.NewElement("inout_port");
        break;
    }

    port_element->SetAttribute("name", port_name.c_str());
    if(port_info.type() != typeid(void))
    {
      port_element->SetAttribute("type", BT::demangle(port_info.type()).c_str());
    }
    if(!port_info.defaultValue().empty())
    {
      port_element->SetAttribute("default", port_info.defaultValueString().c_str());
    }

    if(!port_info.description().empty())
    {
      port_element->SetText(port_info.description().c_str());
    }
    element->InsertEndChild(port_element);
  }

  if(!model.metadata.empty())
  {
    auto metadata_root = doc.NewElement("MetadataFields");

    for(const auto& [name, value] : model.metadata)
    {
      auto metadata_element = doc.NewElement("Metadata");
      metadata_element->SetAttribute(name.c_str(), value.c_str());
      metadata_root->InsertEndChild(metadata_element);
    }

    element->InsertEndChild(metadata_root);
  }

  model_root->InsertEndChild(element);
}

void addTreeToXML(const Tree& tree, XMLDocument& doc, XMLElement* rootXML,
                  bool add_metadata, bool add_builtin_models)
{
  std::function<void(const TreeNode&, XMLElement*)> addNode;
  addNode = [&](const TreeNode& node, XMLElement* parent_elem) {
    XMLElement* elem = doc.NewElement(node.registrationName().c_str());

    if(const auto* subtree = dynamic_cast<const SubTreeNode*>(&node))
    {
      elem->SetAttribute("ID", subtree->subtreeID().c_str());
      // Without [name], the parser uses the ID as instance name and generates a
      // unique path. Write [name] only when it differs from the ID: writing it
      // always would make SubTrees with the same ID collide when reloaded.
      if(node.name() != subtree->subtreeID())
      {
        elem->SetAttribute("name", node.name().c_str());
      }
      if(add_metadata)
      {
        elem->SetAttribute("_fullpath", subtree->config().path.c_str());
      }
    }
    else
    {
      elem->SetAttribute("name", node.name().c_str());
    }

    if(add_metadata)
    {
      elem->SetAttribute("_uid", node.UID());
    }

    for(const auto& [name, value] : node.config().input_ports)
    {
      elem->SetAttribute(name.c_str(), value.c_str());
    }
    for(const auto& [name, value] : node.config().output_ports)
    {
      // avoid duplicates, in the case of INOUT ports
      if(node.config().input_ports.count(name) == 0)
      {
        elem->SetAttribute(name.c_str(), value.c_str());
      }
    }

    for(const auto& [pre, script] : node.config().pre_conditions)
    {
      elem->SetAttribute(toStr(pre).c_str(), script.c_str());
    }
    for(const auto& [post, script] : node.config().post_conditions)
    {
      elem->SetAttribute(toStr(post).c_str(), script.c_str());
    }

    parent_elem->InsertEndChild(elem);

    if(const auto* control = dynamic_cast<const ControlNode*>(&node))
    {
      for(const auto& child : control->children())
      {
        addNode(*child, elem);
      }
    }
    else if(const auto* decorator = dynamic_cast<const DecoratorNode*>(&node))
    {
      if(decorator->type() != NodeType::SUBTREE)
      {
        addNode(*decorator->child(), elem);
      }
    }
  };

  for(const auto& subtree : tree.subtrees)
  {
    XMLElement* subtree_elem = doc.NewElement("BehaviorTree");
    subtree_elem->SetAttribute("ID", subtree->tree_ID.c_str());
    subtree_elem->SetAttribute("_fullpath", subtree->instance_name.c_str());
    rootXML->InsertEndChild(subtree_elem);
    addNode(*subtree->nodes.front(), subtree_elem);
  }

  XMLElement* model_root = doc.NewElement("TreeNodesModel");
  rootXML->InsertEndChild(model_root);

  static const BehaviorTreeFactory temp_factory;

  std::map<std::string, const TreeNodeManifest*> ordered_models;
  for(const auto& [registration_ID, model] : tree.manifests)
  {
    if(add_builtin_models || temp_factory.builtinNodes().count(registration_ID) == 0)
    {
      ordered_models.insert({ registration_ID, &model });
    }
  }

  for(const auto& [registration_ID, model] : ordered_models)
  {
    addNodeModelToXML(*model, doc, model_root);
  }
}

// "major.minor" of this library, written in the [BTCPP_version] attribute of <root>.
// It is informative only (e.g. for Groot2): the parser ignores it.
std::string libraryMajorMinorVersion()
{
  const std::string version = LibraryVersionString();
  return version.substr(0, version.rfind('.'));
}
}  // namespace

std::string writeTreeNodesModelXML(const BehaviorTreeFactory& factory,
                                   bool include_builtin)
{
  XMLDocument doc;

  XMLElement* rootXML = doc.NewElement("root");
  rootXML->SetAttribute("BTCPP_format", "4");
  rootXML->SetAttribute("BTCPP_version", libraryMajorMinorVersion().c_str());
  doc.InsertFirstChild(rootXML);

  XMLElement* model_root = doc.NewElement("TreeNodesModel");
  rootXML->InsertEndChild(model_root);

  std::map<std::string, const TreeNodeManifest*> ordered_models;

  for(const auto& [registration_ID, model] : factory.manifests())
  {
    if(include_builtin || factory.builtinNodes().count(registration_ID) == 0)
    {
      ordered_models.insert({ registration_ID, &model });
    }
  }

  for(const auto& [registration_ID, model] : ordered_models)
  {
    addNodeModelToXML(*model, doc, model_root);
  }

  XMLPrinter printer;
  doc.Print(&printer);
  return std::string(printer.CStr(), size_t(printer.CStrSize() - 1));
}

std::string writeTreeXSD(const BehaviorTreeFactory& factory)
{
  return writeTreeXSD(factory, false);
}

std::string writeTreeXSD(const BehaviorTreeFactory& factory, bool generic)
{
  // There are 2 forms of representation for a node:
  // compact: <Sequence .../>  and explicit: <Control ID="Sequence" ... />
  // Only the compact form is supported because the explicit form doesn't
  // make sense with XSD since we would need to allow any attribute.
  // Prepare the data

  const auto& builtin_set = factory.builtinNodes();
  std::map<std::string, const TreeNodeManifest*> ordered_models;
  for(const auto& [registration_id, model] : factory.manifests())
  {
    if(!generic || builtin_set.count(registration_id) != 0)
      ordered_models.insert({ registration_id, &model });
  }

  XMLDocument doc;

  // Add the XML declaration
  XMLDeclaration* declaration = doc.NewDeclaration("xml version=\"1.0\" "
                                                   "encoding=\"UTF-8\"");
  doc.InsertFirstChild(declaration);

  // Create the root element with namespace and attributes
  // To validate a BT XML file with `schema.xsd` in the same directory:
  // <root BTCPP_format="4" main_tree_to_execute="MainTree"
  //   xmlns:xsi="http://www.w3.org/2001/XMLSchema-instance"
  //   xsi:noNamespaceSchemaLocation="schema.xsd">
  XMLElement* schema_element = doc.NewElement("xs:schema");
  schema_element->SetAttribute("xmlns:xs", "http://www.w3.org/2001/XMLSchema");
  schema_element->SetAttribute("elementFormDefault", "qualified");
  doc.InsertEndChild(schema_element);

  auto parse_and_insert = [&doc](XMLElement* parent_elem, const char* str) {
    XMLDocument tmp_doc;
    tmp_doc.Parse(str);
    if(tmp_doc.Error())
    {
      std::cerr << "Internal error parsing existing XML: " << tmp_doc.ErrorStr()
                << std::endl;
      return;
    }
    for(auto child = tmp_doc.FirstChildElement(); child != nullptr;
        child = child->NextSiblingElement())
    {
      parent_elem->InsertEndChild(child->DeepClone(&doc));
    }
  };

  // Common elements.
  XMLComment* comment = doc.NewComment("Define the common elements");
  schema_element->InsertEndChild(comment);

  // TODO: add <xs:whiteSpace value="preserve"/> for `inputPortType` and `outputPortType`.
  parse_and_insert(schema_element, R"(
    <xs:simpleType name="blackboardType">
        <xs:restriction base="xs:string">
            <xs:pattern value="\{.*\}"/>
        </xs:restriction>
    </xs:simpleType>
    <xs:simpleType name="booleanOrBlackboardType">
      <xs:union memberTypes="xs:boolean blackboardType"/>
    </xs:simpleType>
    <xs:simpleType name="integerOrBlackboardType">
      <xs:union memberTypes="xs:integer blackboardType"/>
    </xs:simpleType>
    <xs:simpleType name="decimalOrBlackboardType">
      <xs:union memberTypes="xs:decimal blackboardType"/>
    </xs:simpleType>
    <xs:simpleType name="stringOrBlackboardType">
      <xs:union memberTypes="xs:string blackboardType"/>
    </xs:simpleType>
    <xs:simpleType name="descriptionType">
        <xs:restriction base="xs:string">
          <xs:whiteSpace value="preserve"/>
        </xs:restriction>
    </xs:simpleType>
    <xs:complexType name="inputPortType">
      <xs:simpleContent>
        <xs:extension base="xs:string">
          <xs:attribute name="name" type="xs:string" use="required"/>
          <xs:attribute name="type" type="xs:string" use="optional"/>
          <xs:attribute name="default" type="xs:string" use="optional"/>
        </xs:extension>
      </xs:simpleContent>
    </xs:complexType>
    <xs:complexType name="outputPortType">
      <xs:simpleContent>
        <xs:extension base="xs:string">
          <xs:attribute name="name" type="xs:string" use="required"/>
          <xs:attribute name="type" type="xs:string" use="optional"/>
        </xs:extension>
      </xs:simpleContent>
    </xs:complexType>
    <xs:complexType name="inoutPortType">
      <xs:simpleContent>
        <xs:extension base="xs:string">
          <xs:attribute name="name" type="xs:string" use="required"/>
          <xs:attribute name="type" type="xs:string" use="optional"/>
          <xs:attribute name="default" type="xs:string" use="optional"/>
        </xs:extension>
      </xs:simpleContent>
    </xs:complexType>
    <xs:attributeGroup name="preconditionAttributeGroup">
      <xs:attribute name="_failureIf" type="xs:string" use="optional"/>
      <xs:attribute name="_onlyIf" type="xs:string" use="optional"/>
      <xs:attribute name="_onStart" type="xs:string" use="optional"/>
      <xs:attribute name="_skipIf" type="xs:string" use="optional"/>
      <xs:attribute name="_successIf" type="xs:string" use="optional"/>
      <xs:attribute name="_while" type="xs:string" use="optional"/>
    </xs:attributeGroup>
    <xs:attributeGroup name="postconditionAttributeGroup">
      <xs:attribute name="_onSuccess" type="xs:string" use="optional"/>
      <xs:attribute name="_onFailure" type="xs:string" use="optional"/>
      <xs:attribute name="_post" type="xs:string" use="optional"/>
      <xs:attribute name="_onHalted" type="xs:string" use="optional"/>
    </xs:attributeGroup>)");

  // Common attributes
  // Note that we do not add the `ID` attribute because we do not
  // support the explicit notation (e.g. <Action ID="Saysomething">).
  // Cf. https://www.behaviortree.dev/docs/learn-the-basics/xml_format/#compact-vs-explicit-representation
  // There is no way to check attribute validity with the explicit notation with XSD.
  // The `ID` attribute for `<SubTree>` is handled separately.
  parse_and_insert(schema_element, R"(
    <xs:attributeGroup name="commonAttributeGroup">
      <xs:attribute name="name" type="xs:string" use="optional"/>
      <xs:attributeGroup ref="preconditionAttributeGroup"/>
      <xs:attributeGroup ref="postconditionAttributeGroup"/>
    </xs:attributeGroup>)");

  // Basic node types
  parse_and_insert(schema_element, R"(
    <xs:complexType name="treeNodesModelNodeType">
      <xs:sequence>
        <xs:choice minOccurs="0" maxOccurs="unbounded">
          <xs:element name="input_port" type="inputPortType"/>
          <xs:element name="output_port" type="outputPortType"/>
          <xs:element name="inout_port" type="inoutPortType"/>
        </xs:choice>
        <xs:element name="description" type="descriptionType" minOccurs="0" maxOccurs="1"/>
      </xs:sequence>
      <xs:attribute name="ID" type="xs:string" use="required"/>
    </xs:complexType>
    <xs:group name="treeNodesModelNodeGroup">
      <xs:choice>
        <xs:element name="Action" type="treeNodesModelNodeType"/>
        <xs:element name="Condition" type="treeNodesModelNodeType"/>
        <xs:element name="Control" type="treeNodesModelNodeType"/>
        <xs:element name="Decorator" type="treeNodesModelNodeType"/>
      </xs:choice>
    </xs:group>
    )");

  // `root` element
  const auto root_element_xsd = R"(
    <xs:element name="root">
      <xs:complexType>
        <xs:sequence>
          <xs:choice minOccurs="0" maxOccurs="unbounded">
            <xs:element ref="include"/>
            <xs:element ref="BehaviorTree"/>
          </xs:choice>
          <xs:element ref="TreeNodesModel" minOccurs="0" maxOccurs="1"/>
        </xs:sequence>
        <xs:attribute name="BTCPP_format" type="xs:string" use="required"/>
        <xs:attribute name="main_tree_to_execute" type="xs:string" use="optional"/>
        <xs:attribute name="BTCPP_version" type="xs:string" use="optional"/>
      </xs:complexType>
    </xs:element>
  )";
  parse_and_insert(schema_element, root_element_xsd);

  // Group definition for a single node of any of the existing node types.
  XMLElement* one_node_group = doc.NewElement("xs:group");
  {
    one_node_group->SetAttribute("name", "oneNodeGroup");
    if(generic)
    {
      // Generic: accept any element; lax processing validates known built-ins
      // via the top-level xs:element declarations emitted at the end of this function.
      parse_and_insert(one_node_group, "<xs:choice>"
                                       "<xs:any namespace=\"##any\" "
                                       "processContents=\"lax\"/>"
                                       "</xs:choice>");
    }
    else
    {
      std::ostringstream xsd;
      xsd << "<xs:choice>";
      for(const auto& [registration_id, model] : ordered_models)
      {
        xsd << "<xs:element name=\"" << registration_id << "\" type=\"" << registration_id
            << "Type\"/>";
      }
      xsd << "</xs:choice>";
      parse_and_insert(one_node_group, xsd.str().c_str());
    }
    schema_element->InsertEndChild(one_node_group);
  }

  // `include` element
  parse_and_insert(schema_element, R"(
    <xs:element name="include">
      <xs:complexType>
        <xs:attribute name="path" type="xs:string" use="required"/>
        <xs:attribute name="ros_pkg" type="xs:string" use="optional"/>
      </xs:complexType>
    </xs:element>
  )");

  // `BehaviorTree` element
  parse_and_insert(schema_element, R"(
  <xs:element name="BehaviorTree">
    <xs:complexType>
      <xs:group ref="oneNodeGroup"/>
      <xs:attribute name="ID" type="xs:string" use="required"/>
    </xs:complexType>
  </xs:element>
  )");

  // `TreeNodesModel` element
  parse_and_insert(schema_element, R"(
    <xs:element name="TreeNodesModel">
      <xs:complexType>
          <xs:group ref="treeNodesModelNodeGroup" minOccurs="0" maxOccurs="unbounded"/>
      </xs:complexType>
    </xs:element>
  )");

  // Definitions for all node types.
  for(const auto& [registration_id, model] : ordered_models)
  {
    XMLElement* type = doc.NewElement("xs:complexType");
    type->SetAttribute("name", (model->registration_ID + "Type").c_str());
    if((model->type == NodeType::ACTION) || (model->type == NodeType::CONDITION) ||
       (model->type == NodeType::SUBTREE))
    {
      /* No children, nothing to add. */
    }
    else if(model->type == NodeType::DECORATOR)
    {
      /* One child. */
      // <xs:group ref="oneNodeGroup" minOccurs="1" maxOccurs="1"/>
      XMLElement* group = doc.NewElement("xs:group");
      group->SetAttribute("ref", "oneNodeGroup");
      group->SetAttribute("minOccurs", "1");
      group->SetAttribute("maxOccurs", "1");
      type->InsertEndChild(group);
    }
    else
    {
      /* NodeType::CONTROL. */
      // TODO: check the code, the doc says 1..N but why not 0..N?
      // <xs:group ref="oneNodeGroup" minOccurs="0" maxOccurs="unbounded"/>
      XMLElement* group = doc.NewElement("xs:group");
      group->SetAttribute("ref", "oneNodeGroup");
      group->SetAttribute("minOccurs", "0");
      group->SetAttribute("maxOccurs", "unbounded");
      type->InsertEndChild(group);
    }
    XMLElement* common_attr_group = doc.NewElement("xs:attributeGroup");
    common_attr_group->SetAttribute("ref", "commonAttributeGroup");
    type->InsertEndChild(common_attr_group);
    std::map<std::string, const BT::PortInfo*> ordered_ports;
    for(const auto& [port_name, port_info] : model->ports)
      ordered_ports.insert({ port_name, &port_info });
    for(const auto& [port_name, port_info_ptr] : ordered_ports)
    {
      const auto& port_info = *port_info_ptr;
      XMLElement* attr = doc.NewElement("xs:attribute");
      attr->SetAttribute("name", port_name.c_str());
      const auto xsd_attribute_type = xsdAttributeType(port_info);
      if(!xsd_attribute_type.empty())
      {
        attr->SetAttribute("type", xsd_attribute_type.c_str());
      }
      if(!port_info.defaultValue().empty())
      {
        attr->SetAttribute("default", port_info.defaultValueString().c_str());
      }
      else
      {
        attr->SetAttribute("use", "required");
      }
      type->InsertEndChild(attr);
    }
    if(model->registration_ID == "SubTree")
    {
      parse_and_insert(type, R"(
        <xs:attribute name="ID" type="xs:string" use="required"/>
        <xs:anyAttribute processContents="skip"/>
      )");
    }
    schema_element->InsertEndChild(type);
  }

  // Generic mode: emit top-level xs:element declarations so that
  // processContents="lax" in oneNodeGroup can resolve and validate
  // known built-in node elements by name.
  if(generic)
  {
    for(const auto& [registration_id, model] : ordered_models)
    {
      XMLElement* elem = doc.NewElement("xs:element");
      elem->SetAttribute("name", registration_id.c_str());
      elem->SetAttribute("type", (registration_id + "Type").c_str());
      schema_element->InsertEndChild(elem);
    }
  }

  XMLPrinter printer;
  doc.Print(&printer);
  return std::string(printer.CStr(), size_t(printer.CStrSize() - 1));
}

std::string writeTreeSchematron(const BehaviorTreeFactory& factory)
{
  // Build the pipe-delimited builtin node list, e.g. "|AlwaysFailure|Fallback|...|",
  // then substitute the ##BUILTIN_PIPE## placeholder in the embedded template.
  // The template itself lives in src/btcpp4_schematron.sch (human-readable);
  // schematron_template.gen.h is generated from it by CMake.
  std::ostringstream builtin_pipe_ss;
  builtin_pipe_ss << "|";
  for(const auto& name : factory.builtinNodes())
    builtin_pipe_ss << name << "|";

  std::string result = BT::detail::schematron_template;
  const std::string placeholder = "##BUILTIN_PIPE##";
  const std::string builtin_pipe = builtin_pipe_ss.str();
  int replacements = 0;

  for(std::size_t pos = result.find(placeholder); pos != std::string::npos;
      pos = result.find(placeholder, pos))
  {
    result.replace(pos, placeholder.size(), builtin_pipe);
    pos += builtin_pipe.size();
    ++replacements;
  }
  if(replacements == 0)
    throw RuntimeError("writeTreeSchematron: placeholder '", placeholder,
                       "' not found in schematron template");
  return result;
}

std::string WriteTreeToXML(const Tree& tree, bool add_metadata, bool add_builtin_models)
{
  XMLDocument doc;

  XMLElement* rootXML = doc.NewElement("root");
  rootXML->SetAttribute("BTCPP_format", 4);
  rootXML->SetAttribute("BTCPP_version", libraryMajorMinorVersion().c_str());
  doc.InsertFirstChild(rootXML);

  addTreeToXML(tree, doc, rootXML, add_metadata, add_builtin_models);

  XMLPrinter printer;
  doc.Print(&printer);
  return std::string(printer.CStr(), size_t(printer.CStrSize() - 1));
}

}  // namespace BT
