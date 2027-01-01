#include "behaviortree_cpp/basic_types.h"

#include "behaviortree_cpp/json_export.h"
#include "behaviortree_cpp/scripting/operators.hpp"
#include "behaviortree_cpp/tree_node.h"

#include <algorithm>
#include <array>
#include <charconv>
// Apple's libc++ lacks the floating-point std::from_chars overload; parseDouble
// falls back to strtod_l with a private "C" locale, which needs these headers.
#if !defined(__cpp_lib_to_chars) || (__cpp_lib_to_chars < 201611L)
#include <cctype>
#include <cerrno>
#include <cmath>
#include <limits>

#include <locale.h>
#if defined(__APPLE__)
#include <xlocale.h>
#endif
#endif
#include <cstdlib>
#include <cstring>
#include <tuple>

namespace BT
{
template <>
std::string toStr<NodeStatus>(const NodeStatus& status)
{
  switch(status)
  {
    case NodeStatus::SUCCESS:
      return "SUCCESS";
    case NodeStatus::FAILURE:
      return "FAILURE";
    case NodeStatus::RUNNING:
      return "RUNNING";
    case NodeStatus::IDLE:
      return "IDLE";
    case NodeStatus::SKIPPED:
      return "SKIPPED";
  }
  return "";
}

template <>
[[nodiscard]] std::string toStr<bool>(const bool& value)
{
  return value ? "true" : "false";
}

// Not std::to_string: it keeps only 6 decimals (1e-7 becomes "0.000000") and it
// follows the locale (0.5 can become "0,500000", which is read back as 0).
template <>
std::string toStr<double>(const double& value)
{
  return Ast::FormatFloatingForConcat(value);
}

template <>
std::string toStr<float>(const float& value)
{
  return Ast::FormatFloatingForConcat(value);
}

template <>
std::string toStr<std::string>(const std::string& value)
{
  return value;
}

std::string toStr(NodeStatus status, bool colored)
{
  if(!colored)
  {
    return toStr(status);
  }
  switch(status)
  {
    case NodeStatus::SUCCESS:
      return "\x1b[32m"
             "SUCCESS"
             "\x1b[0m";  // GREEN
    case NodeStatus::FAILURE:
      return "\x1b[31m"
             "FAILURE"
             "\x1b[0m";  // RED
    case NodeStatus::RUNNING:
      return "\x1b[33m"
             "RUNNING"
             "\x1b[0m";  // YELLOW
    case NodeStatus::SKIPPED:
      return "\x1b[34m"
             "SKIPPED"
             "\x1b[0m";  // BLUE
    case NodeStatus::IDLE:
      return "\x1b[36m"
             "IDLE"
             "\x1b[0m";  // CYAN
  }
  return "Undefined";
}

template <>
std::string toStr<PortDirection>(const PortDirection& direction)
{
  switch(direction)
  {
    case PortDirection::INPUT:
      return "Input";
    case PortDirection::OUTPUT:
      return "Output";
    case PortDirection::INOUT:
      return "InOut";
  }
  return "InOut";
}

template <>
std::string toStr<NodeType>(const NodeType& type)
{
  switch(type)
  {
    case NodeType::ACTION:
      return "Action";
    case NodeType::CONDITION:
      return "Condition";
    case NodeType::DECORATOR:
      return "Decorator";
    case NodeType::CONTROL:
      return "Control";
    case NodeType::SUBTREE:
      return "SubTree";
    default:
      return "Undefined";
  }
}

template <>
std::string convertFromString<std::string>(StringView str)
{
  return std::string(str.data(), str.size());
}

template <>
int64_t convertFromString<int64_t>(StringView str)
{
  int64_t result = 0;
  const auto [ptr, ec] = std::from_chars(str.data(), str.data() + str.size(), result);
  std::ignore = ptr;
  if(ec != std::errc())
  {
    throw RuntimeError(StrCat("Can't convert string [", str, "] to integer"));
  }
  return result;
}

template <>
uint64_t convertFromString<uint64_t>(StringView str)
{
  uint64_t result = 0;
  const auto [ptr, ec] = std::from_chars(str.data(), str.data() + str.size(), result);
  std::ignore = ptr;
  if(ec != std::errc())
  {
    throw RuntimeError(StrCat("Can't convert string [", str, "] to integer"));
  }
  return result;
}

namespace
{
template <typename T>
T ConvertWithBoundCheck(StringView str)
{
  auto res = convertFromString<int64_t>(str);
  if(res < std::numeric_limits<T>::lowest() || res > std::numeric_limits<T>::max())
  {
    throw RuntimeError(
        StrCat("Value out of bound when converting [", str, "] to integer"));
  }
  return static_cast<T>(res);
}
}  // namespace

template <>
int8_t convertFromString<int8_t>(StringView str)
{
  return ConvertWithBoundCheck<int8_t>(str);
}

template <>
int16_t convertFromString<int16_t>(StringView str)
{
  return ConvertWithBoundCheck<int16_t>(str);
}

template <>
int32_t convertFromString<int32_t>(StringView str)
{
  return ConvertWithBoundCheck<int32_t>(str);
}

template <>
uint8_t convertFromString<uint8_t>(StringView str)
{
  return ConvertWithBoundCheck<uint8_t>(str);
}

template <>
uint16_t convertFromString<uint16_t>(StringView str)
{
  return ConvertWithBoundCheck<uint16_t>(str);
}

template <>
uint32_t convertFromString<uint32_t>(StringView str)
{
  return ConvertWithBoundCheck<uint32_t>(str);
}

bool parseDouble(StringView str, double& out, bool require_full_consumption)
{
#if defined(__cpp_lib_to_chars) && (__cpp_lib_to_chars >= 201611L)
  // std::from_chars is locale-independent and thread-safe.
  const char* begin = str.data();
  const char* end = begin + str.size();
  const auto [ptr, ec] = std::from_chars(begin, end, out);
  if(ec != std::errc())
  {
    return false;
  }
  return !require_full_consumption || ptr == end;
#else
  // Apple's libc++ lacks the floating-point std::from_chars overload. Reproduce
  // its std::chars_format::general semantics with strtod_l under a "C" locale
  // created once (thread-safe, no global setlocale mutation), plus a guard that
  // rejects the leading whitespace, leading '+', and hex floats that strtod
  // would otherwise accept.
  if(str.empty())
  {
    return false;
  }
  const char first = str.front();
  if(first == '+' || std::isspace(static_cast<unsigned char>(first)) != 0)
  {
    return false;
  }
  // std::from_chars(general) does not recognise a "0x"/"0X" hex-float prefix; it
  // parses only the leading "0" and stops at the 'x'. strtod would consume the
  // whole hex float, so emulate from_chars here: the value is 0, and everything
  // from the 'x' onward is unparsed (a failure only in the full-consumption case).
  const std::size_t mantissa = (first == '-') ? 1u : 0u;
  if(str.size() > mantissa + 1 && str[mantissa] == '0' &&
     (str[mantissa + 1] == 'x' || str[mantissa + 1] == 'X'))
  {
    if(require_full_consumption)
    {
      return false;
    }
    out = (first == '-') ? -0.0 : 0.0;
    return true;
  }
  static ::locale_t c_locale =
      ::newlocale(LC_NUMERIC_MASK, "C", static_cast<::locale_t>(0));
  if(c_locale == static_cast<::locale_t>(0))
  {
    return false;
  }
  // strtod_l needs a null-terminated buffer.
  const std::string buffer(str.data(), str.size());
  errno = 0;
  char* parse_end = nullptr;
  const double value = ::strtod_l(buffer.c_str(), &parse_end, c_locale);
  if(parse_end == buffer.c_str() || errno == ERANGE)
  {
    return false;
  }
  if(require_full_consumption && parse_end != buffer.c_str() + buffer.size())
  {
    return false;
  }
  out = value;
  return true;
#endif
}

template <>
double convertFromString<double>(StringView str)
{
  double result = 0;
  if(!parseDouble(str, result, /*require_full_consumption=*/false))
  {
    throw RuntimeError(StrCat("Can't convert string [", str, "] to double"));
  }
  return result;
}

template <>
float convertFromString<float>(StringView str)
{
#if __cpp_lib_to_chars >= 201611L
  // Parse directly as float to preserve std::from_chars<float> range semantics.
  float result = 0;
  const auto [ptr, ec] = std::from_chars(str.data(), str.data() + str.size(), result);
  if(ec != std::errc())
  {
    throw RuntimeError(StrCat("Can't convert string [", str, "] to float"));
  }
  return result;
#else
  double result = 0;
  if(!parseDouble(str, result, /*require_full_consumption=*/false))
  {
    throw RuntimeError(StrCat("Can't convert string [", str, "] to float"));
  }
  // std::from_chars<float> reports result_out_of_range for a finite value that
  // does not fit in a float; casting the double would silently give an infinity.
  // 0x1.ffffffp+127 is FLT_MAX + half an ulp: values below it round to FLT_MAX.
  if(std::isfinite(result) && std::fabs(result) >= 0x1.ffffffp+127)
  {
    throw RuntimeError(StrCat("Can't convert string [", str, "] to float"));
  }
  return static_cast<float>(result);
#endif
}

template <>
std::vector<int> convertFromString<std::vector<int>>(StringView str)
{
  if(StartWith(str, "json:"))
  {
    str.remove_prefix(5);
    const auto json = nlohmann::json::parse(str);
    if(!json.is_array())
    {
      throw RuntimeError(StrCat("Can't convert string [", str, "] to std::vector<int>"));
    }
    std::vector<int> output;
    output.reserve(json.size());
    for(const auto& element : json)
    {
      output.push_back(details::JsonToInteger<int>(element));
    }
    return output;
  }
  auto parts = splitString(str, ';');
  std::vector<int> output;
  output.reserve(parts.size());
  for(const StringView& part : parts)
  {
    output.push_back(convertFromString<int>(part));
  }
  return output;
}

template <>
std::vector<double> convertFromString<std::vector<double>>(StringView str)
{
  if(StartWith(str, "json:"))
  {
    str.remove_prefix(5);
    return nlohmann::json::parse(str).get<std::vector<double>>();
  }
  auto parts = splitString(str, ';');
  std::vector<double> output;
  output.reserve(parts.size());
  for(const StringView& part : parts)
  {
    output.push_back(convertFromString<double>(part));
  }
  return output;
}

template <>
std::vector<bool> convertFromString<std::vector<bool>>(StringView str)
{
  if(StartWith(str, "json:"))
  {
    str.remove_prefix(5);
    return nlohmann::json::parse(str).get<std::vector<bool>>();
  }
  auto parts = splitString(str, ';');
  std::vector<bool> output;
  output.reserve(parts.size());
  for(const StringView& part : parts)
  {
    output.push_back(convertFromString<bool>(part));
  }
  return output;
}

template <>
std::vector<std::string> convertFromString<std::vector<std::string>>(StringView str)
{
  if(StartWith(str, "json:"))
  {
    str.remove_prefix(5);
    return nlohmann::json::parse(str).get<std::vector<std::string>>();
  }
  auto parts = splitString(str, ';');
  std::vector<std::string> output;
  output.reserve(parts.size());
  for(const StringView& part : parts)
  {
    output.push_back(convertFromString<std::string>(part));
  }
  return output;
}

template <>
bool convertFromString<bool>(StringView str)
{
  if(str.size() == 1)
  {
    if(str[0] == '0')
    {
      return false;
    }
    if(str[0] == '1')
    {
      return true;
    }
  }
  else if(str.size() == 4)
  {
    if(str == "true" || str == "TRUE" || str == "True")
    {
      return true;
    }
  }
  else if(str.size() == 5)
  {
    if(str == "false" || str == "FALSE" || str == "False")
    {
      return false;
    }
  }
  throw RuntimeError("convertFromString(): invalid bool conversion");
}

template <>
NodeStatus convertFromString<NodeStatus>(StringView str)
{
  if(str == "IDLE")
    return NodeStatus::IDLE;
  if(str == "RUNNING")
    return NodeStatus::RUNNING;
  if(str == "SUCCESS")
    return NodeStatus::SUCCESS;
  if(str == "FAILURE")
    return NodeStatus::FAILURE;
  if(str == "SKIPPED")
    return NodeStatus::SKIPPED;

  throw RuntimeError(std::string("Cannot convert this to NodeStatus: ") +
                     static_cast<std::string>(str));
}

template <>
NodeType convertFromString<NodeType>(StringView str)
{
  if(str == "Action")
    return NodeType::ACTION;
  if(str == "Condition")
    return NodeType::CONDITION;
  if(str == "Control")
    return NodeType::CONTROL;
  if(str == "Decorator")
    return NodeType::DECORATOR;
  if(str == "SubTree")
    return NodeType::SUBTREE;
  return NodeType::UNDEFINED;
}

template <>
PortDirection convertFromString<PortDirection>(StringView str)
{
  if(str == "Input" || str == "INPUT")
    return PortDirection::INPUT;
  if(str == "Output" || str == "OUTPUT")
    return PortDirection::OUTPUT;
  if(str == "InOut" || str == "INOUT")
    return PortDirection::INOUT;
  throw RuntimeError(std::string("Cannot convert this to PortDirection: ") +
                     static_cast<std::string>(str));
}

std::ostream& operator<<(std::ostream& os, const NodeType& type)
{
  os << toStr(type);
  return os;
}

std::ostream& operator<<(std::ostream& os, const NodeStatus& status)
{
  os << toStr(status);
  return os;
}

std::ostream& operator<<(std::ostream& os, const PortDirection& type)
{
  os << toStr(type);
  return os;
}

std::vector<StringView> splitString(const StringView& strToSplit, char delimeter)
{
  std::vector<StringView> splitted_strings;
  splitted_strings.reserve(4);

  size_t pos = 0;
  while(pos < strToSplit.size())
  {
    size_t new_pos = strToSplit.find_first_of(delimeter, pos);
    if(new_pos == std::string::npos)
    {
      new_pos = strToSplit.size();
    }
    const auto sv = StringView{ &strToSplit.data()[pos], new_pos - pos };
    splitted_strings.push_back(sv);
    pos = new_pos + 1;
  }
  return splitted_strings;
}

PortDirection PortInfo::direction() const
{
  return direction_;
}

const std::type_index& TypeInfo::type() const
{
  return type_info_;
}

const std::string& TypeInfo::typeName() const
{
  return type_str_;
}

Any TypeInfo::parseString(const char* str) const
{
  if(converter_)
  {
    return converter_(str);
  }
  return {};
}

Any TypeInfo::parseString(const std::string& str) const
{
  if(converter_)
  {
    return converter_(str);
  }
  return {};
}

void PortInfo::setDescription(StringView description)
{
  description_ = static_cast<std::string>(description);
}

const std::string& PortInfo::description() const
{
  return description_;
}

const Any& PortInfo::defaultValue() const
{
  return default_value_;
}

const std::string& PortInfo::defaultValueString() const
{
  return default_value_str_;
}

bool IsAllowedPortName(StringView str)
{
  if(str.empty())
  {
    return false;
  }
  const char first_char = str.data()[0];
  // Port name cannot start with a digit
  if(std::isalpha(static_cast<unsigned char>(first_char)) == 0)
  {
    return false;
  }
  // Check for forbidden characters
  if(findForbiddenChar(str) != '\0')
  {
    return false;
  }
  return !IsReservedAttribute(str);
}

bool IsReservedAttribute(StringView str)
{
  for(const auto& name : PreCondNames)
  {
    if(name == str)
    {
      return true;
    }
  }
  for(const auto& name : PostCondNames)
  {
    if(name == str)
    {
      return true;
    }
  }
  return str == "name" || str == "ID" || str == "_autoremap";
}

char findForbiddenChar(StringView name)
{
  // Forbidden characters that break XML serialization or cause filesystem issues
  static constexpr std::array<char, 16> kForbiddenChars = {
    ' ', '\t', '\n', '\r', '<', '>', '&', '"', '\'', '/', '\\', ':', '*', '?', '|', '.'
  };

  for(const char c : name)
  {
    const auto uc = static_cast<unsigned char>(c);
    // Allow UTF-8 multibyte sequences (high bit set)
    if(uc >= 0x80)
    {
      continue;
    }
    // Block control characters (ASCII 0-31 and 127)
    if(uc < 32 || uc == 127)
    {
      return c;
    }
    // Check forbidden character list
    if(std::find(kForbiddenChars.begin(), kForbiddenChars.end(), c) !=
       kForbiddenChars.end())
    {
      return c;
    }
  }
  return '\0';
}

std::string formatForbiddenChar(char c)
{
  if(c < 32 || c == 127)
  {
    return "control character (ASCII " + std::to_string(static_cast<int>(c)) + ")";
  }
  return std::string("'") + c + "'";
}

Any convertFromJSON(StringView json_text, std::type_index type)
{
  const nlohmann::json json = nlohmann::json::parse(json_text);
  auto res = JsonExporter::get().fromJson(json, type);
  if(!res)
  {
    throw std::runtime_error(res.error());
  }
  return res->first;
}

Expected<std::string> toJsonString(const Any& value)
{
  nlohmann::json json;
  if(JsonExporter::get().toJson(value, json))
  {
    return StrCat("json:", json.dump());
  }
  return nonstd::make_unexpected("toJsonString failed");
}

bool StartWith(StringView str, StringView prefix)
{
  if(str.size() < prefix.size())
  {
    return false;
  }
  for(size_t i = 0; i < prefix.size(); ++i)
  {
    if(str[i] != prefix[i])
    {
      return false;
    }
  }
  return true;
}

bool StartWith(StringView str, char prefix)
{
  return str.size() >= 1 && str[0] == prefix;
}

}  // namespace BT
