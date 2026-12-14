/*  Copyright (C) 2022-2025 Davide Faconti -  All Rights Reserved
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

#include "behaviortree_cpp/scripting/script_parser.hpp"

#include "behaviortree_cpp/scripting/operators.hpp"

#include <algorithm>
#include <charconv>
#include <string_view>

namespace BT
{

namespace Scripting
{

class ScriptParser
{
public:
  ScriptParser(std::string_view source, std::vector<Token> tokens)
    : source_(source), tokens_(std::move(tokens))
  {}

  std::vector<Ast::expr_ptr> parseAll()
  {
    std::vector<Ast::expr_ptr> stmts;
    while(!atEnd())
    {
      stmts.push_back(parseExpr(0));
      // consume optional semicolons between statements
      while(check(TokenType::Semicolon))
      {
        advance();
      }
    }
    return stmts;
  }

private:
  std::string_view source_;
  std::vector<Token> tokens_;
  size_t current_ = 0;
  int depth_ = 0;

  // Upper bound on the nesting of the recursive-descent grammar. Each open
  // paren / unary prefix / right-hand operand adds one parseExpr frame, so a
  // crafted expression like "((((...0...))))" would otherwise recurse until the
  // native stack is exhausted. This mirrors the kMaxNestingDepth cap the XML
  // parser already applies in VerifyXML and recursivelyCreateSubtree.
  static constexpr int kMaxNestingDepth = 256;

  // Height of the AST returned by the last parsePrefix() / parseExpr() call.
  // A flat chain like "1+1+1+..." is parsed by the loop in parseExpr without
  // recursing, but it builds a left-deep AST that evaluate() and the node
  // destructors walk recursively, one frame per operator. Bounding the height
  // bounds that recursion. It uses the same limit as kMaxNestingDepth: each
  // level of evaluate() can take about 1 KB of stack in an unoptimized MSVC
  // build, so 1024 levels overflowed the 1 MB default stack on Windows.
  int height_ = 0;
  static constexpr int kMaxExpressionHeight = kMaxNestingDepth;

  // Binding power constants.  Higher value = tighter binding.
  static constexpr int kAssignmentBP = 2;
  static constexpr int kTernaryBP = 4;
  static constexpr int kComparisonBP = 10;
  static constexpr int kMulDivBP = 18;
  static constexpr int kPrefixBP = 20;  // tighter than any infix

  //--- Token access ---

  const Token& peek() const
  {
    return tokens_[current_];
  }

  const Token& advance()
  {
    const Token& tok = tokens_[current_];
    if(!atEnd())
      current_++;
    return tok;
  }

  bool atEnd() const
  {
    return peek().type == TokenType::EndOfInput;
  }

  bool check(TokenType type) const
  {
    return peek().type == type;
  }

  const Token& expect(TokenType type, const char* msg)
  {
    if(!check(type))
    {
      throw RuntimeError(StrCat("Parse error at position ", std::to_string(peek().pos),
                                ": ", msg, " (got '", peek().text, "')"));
    }
    return advance();
  }

  //--- Binding power helpers ---

  // Returns the left binding power of an infix/postfix operator,
  // or -1 if the token is not an infix operator.
  static int leftBP(TokenType type)
  {
    switch(type)
    {
      // Assignment (level 1, non-associative)
      case TokenType::ColonEqual:
      case TokenType::Equal:
      case TokenType::PlusEqual:
      case TokenType::MinusEqual:
      case TokenType::StarEqual:
      case TokenType::SlashEqual:
        return kAssignmentBP;
      // Ternary (level 2, non-associative)
      case TokenType::Question:
        return kTernaryBP;
      // Logical OR (level 3)
      case TokenType::PipePipe:
        return 6;
      // Logical AND (level 4)
      case TokenType::AmpAmp:
        return 8;
      // Comparison (level 5, chainable)
      case TokenType::EqualEqual:
      case TokenType::BangEqual:
      case TokenType::Less:
      case TokenType::Greater:
      case TokenType::LessEqual:
      case TokenType::GreaterEqual:
        return kComparisonBP;
      // Bitwise OR/XOR (level 6)
      case TokenType::Pipe:
      case TokenType::Caret:
        return 12;
      // Bitwise AND (level 7)
      case TokenType::Ampersand:
        return 14;
      // Add/Sub/Concat (level 8)
      case TokenType::Plus:
      case TokenType::Minus:
      case TokenType::DotDot:
        return 16;
      // Mul/Div (level 9)
      case TokenType::Star:
      case TokenType::Slash:
        return kMulDivBP;
      default:
        return -1;
    }
  }

  static bool isComparison(TokenType type)
  {
    return type == TokenType::EqualEqual || type == TokenType::BangEqual ||
           type == TokenType::Less || type == TokenType::Greater ||
           type == TokenType::LessEqual || type == TokenType::GreaterEqual;
  }

  static bool isAssignment(TokenType type)
  {
    return type == TokenType::ColonEqual || type == TokenType::Equal ||
           type == TokenType::PlusEqual || type == TokenType::MinusEqual ||
           type == TokenType::StarEqual || type == TokenType::SlashEqual;
  }

  // Height of a node whose children are a subtree of height lhs_height and the
  // expression parsed last (height_). Throws if the AST gets too tall.
  int combinedHeight(int lhs_height) const
  {
    const int height = std::max(lhs_height, height_) + 1;
    if(height > kMaxExpressionHeight)
    {
      throw RuntimeError(StrCat("Parse error at position ", std::to_string(peek().pos),
                                ": expression is too long or too deeply nested (limit ",
                                std::to_string(kMaxExpressionHeight), " levels)"));
    }
    return height;
  }

  //--- Parsing ---

  /// Prefix: atoms and unary prefix operators
  Ast::expr_ptr parsePrefix()
  {
    const auto& tok = peek();
    // literals and identifiers are leaves; the cases below that parse a
    // subexpression overwrite it
    height_ = 1;

    // Unary minus
    if(tok.type == TokenType::Minus)
    {
      advance();
      auto operand = parseExpr(kPrefixBP);
      height_ = combinedHeight(0);
      return std::make_shared<Ast::ExprUnaryArithmetic>(Ast::ExprUnaryArithmetic::negate,
                                                        std::move(operand));
    }
    // Bitwise complement
    if(tok.type == TokenType::Tilde)
    {
      advance();
      auto operand = parseExpr(kPrefixBP);
      height_ = combinedHeight(0);
      return std::make_shared<Ast::ExprUnaryArithmetic>(
          Ast::ExprUnaryArithmetic::complement, std::move(operand));
    }
    // Logical NOT
    if(tok.type == TokenType::Bang)
    {
      advance();
      auto operand = parseExpr(kPrefixBP);
      height_ = combinedHeight(0);
      return std::make_shared<Ast::ExprUnaryArithmetic>(
          Ast::ExprUnaryArithmetic::logical_not, std::move(operand));
    }
    // Parenthesized expression
    if(tok.type == TokenType::LeftParen)
    {
      advance();
      auto expr = parseExpr(0);
      expect(TokenType::RightParen, "expected ')'");
      return expr;
    }
    // Boolean literal
    if(tok.type == TokenType::Boolean)
    {
      advance();
      double val = (tok.text == "true") ? 1.0 : 0.0;
      return std::make_shared<Ast::ExprLiteral>(Any(val));
    }
    // Integer literal
    if(tok.type == TokenType::Integer)
    {
      advance();
      int64_t val = 0;
      const char* first = tok.text.data();
      const char* last = first + tok.text.size();
      const bool is_hex = tok.text.size() > 2 && tok.text[0] == '0' &&
                          (tok.text[1] == 'x' || tok.text[1] == 'X');
      const auto [ptr, ec] = is_hex ? std::from_chars(first + 2, last, val, 16) :
                                      std::from_chars(first, last, val, 10);
      // The tokenizer already guarantees the literal is made of (hex) digits, so
      // the only remaining failure is result_out_of_range. from_chars leaves val
      // untouched in that case, which would otherwise turn a literal like
      // 0xFFFFFFFFFFFFFFFF into a silent 0.
      if(ec != std::errc() || ptr != last)
      {
        throw RuntimeError(StrCat("Integer literal '", tok.text, "' at position ",
                                  std::to_string(tok.pos),
                                  " is out of range for a 64-bit integer"));
      }
      return std::make_shared<Ast::ExprLiteral>(Any(val));
    }
    // Real literal
    if(tok.type == TokenType::Real)
    {
      advance();
      double val = convertFromString<double>(tok.text);
      return std::make_shared<Ast::ExprLiteral>(Any(val));
    }
    // String literal
    if(tok.type == TokenType::String)
    {
      advance();
      return std::make_shared<Ast::ExprLiteral>(Any(std::string(tok.text)));
    }
    // Identifier, or call of a built-in function when followed by '(' on the same line
    if(tok.type == TokenType::Identifier)
    {
      advance();
      if(check(TokenType::LeftParen) && !hasLineBreakBetween(tok, peek()))
      {
        return parseFunctionCall(tok);
      }
      return std::make_shared<Ast::ExprName>(std::string(tok.text));
    }
    // Error token from tokenizer
    if(tok.type == TokenType::Error)
    {
      throw RuntimeError(
          StrCat("Invalid token '", tok.text, "' at position ", std::to_string(tok.pos)));
    }

    throw RuntimeError(StrCat("Expected operand at position ", std::to_string(tok.pos),
                              " (got '", tok.text, "')"));
  }

  /// Main Pratt expression parser
  Ast::expr_ptr parseExpr(int minBP)
  {
    // Bound the recursion so a deeply nested expression can't overflow the
    // stack. Every open paren / unary prefix / right-hand operand adds one
    // parseExpr frame; depth_ is decremented before the normal return below so
    // it tracks the current nesting rather than the total call count. A parse
    // failure throws and discards the parser, so the error paths need no reset.
    if(++depth_ > kMaxNestingDepth)
    {
      throw RuntimeError(StrCat("Parse error at position ", std::to_string(peek().pos),
                                ": expression nesting is too deep (limit ",
                                std::to_string(kMaxNestingDepth), ")"));
    }

    auto left = parsePrefix();
    int left_height = height_;

    while(true)
    {
      auto tokType = peek().type;
      int lbp = leftBP(tokType);
      if(lbp < 0 || lbp < minBP)
      {
        break;
      }

      // Assignment (non-associative: parse once, then break)
      if(isAssignment(tokType))
      {
        left = parseAssignment(std::move(left));
        left_height = combinedHeight(left_height);
        break;
      }

      // Ternary (non-associative: parse once, then break)
      if(tokType == TokenType::Question)
      {
        left = parseTernary(std::move(left));
        left_height = combinedHeight(left_height);
        break;
      }

      // Chained comparison
      if(isComparison(tokType))
      {
        left = parseChainedComparison(std::move(left));
        left_height = combinedHeight(left_height);
        continue;
      }

      // Regular left-associative binary operator
      const auto& opTok = advance();
      // Right BP = LBP + 1 for left-associativity
      auto right = parseExpr(lbp + 1);
      left = makeBinary(std::move(left), opTok.type, std::move(right));
      left_height = combinedHeight(left_height);
    }

    --depth_;
    height_ = left_height;
    return left;
  }

  [[nodiscard]] bool hasLineBreakBetween(const Token& first, const Token& second) const
  {
    const size_t gap_start = first.pos + first.text.size();
    if(gap_start >= second.pos || second.pos > source_.size())
    {
      return false;
    }
    const auto gap = source_.substr(gap_start, second.pos - gap_start);
    return gap.find('\n') != std::string_view::npos ||
           gap.find('\r') != std::string_view::npos;
  }

  Ast::expr_ptr parseFunctionCall(const Token& name_tok)
  {
    const auto* builtin = Ast::ExprFunctionCall::findBuiltin(name_tok.text);
    if(builtin == nullptr)
    {
      throw RuntimeError(StrCat("Unknown function '", name_tok.text, "' at position ",
                                std::to_string(name_tok.pos)));
    }
    advance();  // consume '('

    std::vector<Ast::expr_ptr> args;
    int max_height = 0;
    if(!check(TokenType::RightParen))
    {
      while(true)
      {
        args.push_back(parseExpr(0));
        max_height = std::max(max_height, height_);
        if(!check(TokenType::Comma))
        {
          break;
        }
        advance();  // consume ','
      }
    }
    expect(TokenType::RightParen, "expected ',' or ')' in function call");

    if(args.size() != builtin->arity)
    {
      throw RuntimeError(StrCat("Function '", name_tok.text, "' at position ",
                                std::to_string(name_tok.pos), " expects ",
                                std::to_string(builtin->arity), " argument(s), got ",
                                std::to_string(args.size())));
    }
    height_ = max_height;
    height_ = combinedHeight(0);
    return std::make_shared<Ast::ExprFunctionCall>(*builtin, std::move(args));
  }

  Ast::expr_ptr parseAssignment(Ast::expr_ptr left)
  {
    const auto& opTok = advance();
    Ast::ExprAssignment::op_t op{};
    switch(opTok.type)
    {
      case TokenType::ColonEqual:
        op = Ast::ExprAssignment::assign_create;
        break;
      case TokenType::Equal:
        op = Ast::ExprAssignment::assign_existing;
        break;
      case TokenType::PlusEqual:
        op = Ast::ExprAssignment::assign_plus;
        break;
      case TokenType::MinusEqual:
        op = Ast::ExprAssignment::assign_minus;
        break;
      case TokenType::StarEqual:
        op = Ast::ExprAssignment::assign_times;
        break;
      case TokenType::SlashEqual:
        op = Ast::ExprAssignment::assign_div;
        break;
      default:
        throw RuntimeError("Internal error: unexpected assignment op");
    }
    // Parse RHS -- use minBP=0 to allow full expression
    auto right = parseExpr(0);
    return std::make_shared<Ast::ExprAssignment>(std::move(left), op, std::move(right));
  }

  Ast::expr_ptr parseTernary(Ast::expr_ptr condition)
  {
    advance();                     // consume '?'
    auto thenExpr = parseExpr(0);  // full expression inside
    const int then_height = height_;
    expect(TokenType::Colon, "expected ':' in ternary expression");
    auto elseExpr = parseExpr(kTernaryBP);
    height_ = std::max(then_height, height_);
    return std::make_shared<Ast::ExprIf>(std::move(condition), std::move(thenExpr),
                                         std::move(elseExpr));
  }

  Ast::expr_ptr parseChainedComparison(Ast::expr_ptr first)
  {
    auto node = std::make_shared<Ast::ExprComparison>();
    node->operands.push_back(std::move(first));

    int max_height = 0;
    while(isComparison(peek().type))
    {
      node->ops.push_back(mapComparisonOp(advance().type));
      // Parse the next operand above comparison level
      // so that arithmetic binds tighter
      node->operands.push_back(parseExpr(kComparisonBP + 1));
      max_height = std::max(max_height, height_);
    }
    height_ = max_height;
    return node;
  }

  static Ast::ExprComparison::op_t mapComparisonOp(TokenType type)
  {
    switch(type)
    {
      case TokenType::EqualEqual:
        return Ast::ExprComparison::equal;
      case TokenType::BangEqual:
        return Ast::ExprComparison::not_equal;
      case TokenType::Less:
        return Ast::ExprComparison::less;
      case TokenType::Greater:
        return Ast::ExprComparison::greater;
      case TokenType::LessEqual:
        return Ast::ExprComparison::less_equal;
      case TokenType::GreaterEqual:
        return Ast::ExprComparison::greater_equal;
      default:
        throw RuntimeError("Internal error: not a comparison op");
    }
  }

  static Ast::expr_ptr makeBinary(Ast::expr_ptr left, TokenType opType,
                                  Ast::expr_ptr right)
  {
    Ast::ExprBinaryArithmetic::op_t op{};
    switch(opType)
    {
      case TokenType::Plus:
        op = Ast::ExprBinaryArithmetic::plus;
        break;
      case TokenType::Minus:
        op = Ast::ExprBinaryArithmetic::minus;
        break;
      case TokenType::Star:
        op = Ast::ExprBinaryArithmetic::times;
        break;
      case TokenType::Slash:
        op = Ast::ExprBinaryArithmetic::div;
        break;
      case TokenType::DotDot:
        op = Ast::ExprBinaryArithmetic::concat;
        break;
      case TokenType::Ampersand:
        op = Ast::ExprBinaryArithmetic::bit_and;
        break;
      case TokenType::Pipe:
        op = Ast::ExprBinaryArithmetic::bit_or;
        break;
      case TokenType::Caret:
        op = Ast::ExprBinaryArithmetic::bit_xor;
        break;
      case TokenType::AmpAmp:
        op = Ast::ExprBinaryArithmetic::logic_and;
        break;
      case TokenType::PipePipe:
        op = Ast::ExprBinaryArithmetic::logic_or;
        break;
      default:
        throw RuntimeError("Internal error: unknown binary operator");
    }
    return std::make_shared<Ast::ExprBinaryArithmetic>(std::move(left), op,
                                                       std::move(right));
  }
};

std::vector<Ast::expr_ptr> parseStatements(const std::string& script)
{
  auto tokens = tokenize(script);
  ScriptParser parser(script, std::move(tokens));
  return parser.parseAll();
}

}  // namespace Scripting

//--- Public API ---

Expected<ScriptFunction> ParseScript(const std::string& script)
{
  try
  {
    auto exprs = Scripting::parseStatements(script);
    if(exprs.empty())
    {
      return nonstd::make_unexpected("Empty Script");
    }
    return [exprs = std::move(exprs), script](Ast::Environment& env) {
      try
      {
        for(size_t i = 0; i < exprs.size() - 1; ++i)
        {
          exprs[i]->evaluate(env);
        }
        return exprs.back()->evaluate(env);
      }
      catch(RuntimeError& err)
      {
        throw RuntimeError(StrCat("Error in script [", script, "]\n", err.what()));
      }
    };
  }
  catch(RuntimeError& err)
  {
    return nonstd::make_unexpected(err.what());
  }
}

Expected<Any> ParseScriptAndExecute(Ast::Environment& env, const std::string& script)
{
  auto executor = ParseScript(script);
  if(executor)
  {
    try
    {
      return executor.value()(env);
    }
    catch(RuntimeError& err)
    {
      return nonstd::make_unexpected(err.what());
    }
  }
  return nonstd::make_unexpected(executor.error());
}

Result ValidateScript(const std::string& script)
{
  try
  {
    auto exprs = Scripting::parseStatements(script);
    if(exprs.empty())
    {
      return nonstd::make_unexpected("Empty Script");
    }
    return {};
  }
  catch(RuntimeError& err)
  {
    return nonstd::make_unexpected(err.what());
  }
}

}  // namespace BT
