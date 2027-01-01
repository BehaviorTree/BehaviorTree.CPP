#include "behaviortree_cpp/loggers/groot2_protocol.h"

#include <gtest/gtest.h>

using namespace BT::Monitor;

TEST(Groot2Protocol, DeserializeRequestHeaderRejectsShortBuffer)
{
  EXPECT_THROW(DeserializeRequestHeader(std::string()), BT::RuntimeError);
  EXPECT_THROW(DeserializeRequestHeader(std::string("abc", 3)), BT::RuntimeError);
  EXPECT_THROW(DeserializeRequestHeader(std::string(5, '\0')), BT::RuntimeError);
}

TEST(Groot2Protocol, DeserializeReplyHeaderRejectsShortBuffer)
{
  EXPECT_THROW(DeserializeReplyHeader(std::string()), BT::RuntimeError);
  EXPECT_THROW(DeserializeReplyHeader(std::string("abc", 3)), BT::RuntimeError);
  // A valid request header alone is still too short for a reply header.
  EXPECT_THROW(DeserializeReplyHeader(std::string(RequestHeader::size(), '\0')),
               BT::RuntimeError);
  EXPECT_THROW(DeserializeReplyHeader(std::string(ReplyHeader::size() - 1, '\0')),
               BT::RuntimeError);
}

TEST(Groot2Protocol, HeaderRoundTrip)
{
  ReplyHeader reply;
  reply.request.unique_id = 12345;
  reply.request.type = RequestType::FULLTREE;
  reply.tree_id.fill('x');
  const std::string buffer = SerializeHeader(reply);
  ASSERT_EQ(buffer.size(), ReplyHeader::size());
  const ReplyHeader parsed = DeserializeReplyHeader(buffer);
  EXPECT_EQ(parsed.request.unique_id, 12345u);
  EXPECT_EQ(parsed.request.type, RequestType::FULLTREE);
  EXPECT_EQ(parsed.tree_id, reply.tree_id);

  const RequestHeader request = DeserializeRequestHeader(buffer);
  EXPECT_EQ(request.unique_id, 12345u);
}

TEST(Groot2Protocol, HookFromJsonRejectsInvalidEnumValues)
{
  auto js = nlohmann::json{ { "enabled", true },
                            { "uid", 1 },
                            { "once", false },
                            { "mode", 99 },
                            { "position", 0 },
                            { "desired_status", "SUCCESS" } };
  Hook hook;
  EXPECT_THROW(from_json(js, hook), BT::RuntimeError);

  js["mode"] = 0;
  js["position"] = 77;
  EXPECT_THROW(from_json(js, hook), BT::RuntimeError);

  js["position"] = 1;
  EXPECT_NO_THROW(from_json(js, hook));
  EXPECT_EQ(hook.mode, Hook::Mode::BREAKPOINT);
  EXPECT_EQ(hook.position, Hook::Position::POST);
}
