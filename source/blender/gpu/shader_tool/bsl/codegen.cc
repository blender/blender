/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup shader_tool
 */

#include "diagnostic.hh"
#include "metadata.hh"
#include "pratt_parser.hh"
#include "processor.hh"
#include "symbol_table.hh"

#include <algorithm>
#include <sstream>

namespace bsl {
using namespace std;
using namespace blender::gpu::shader;
using namespace blender::gpu::shader::parser;
using namespace blender::gpu::shader::parser::ast;

static string to_uppercase(string str)
{
  for (char &c : str) {
    c = toupper(c);
  }
  return str;
}

static TokenType strip_assignment(TokenType tok)
{
  switch (tok) {
    case AssignAdd:
      return Plus;
    case AssignSub:
      return Minus;
    case AssignMul:
      return Multiply;
    case AssignDiv:
      return Divide;
    case AssignLShift:
      return LShift;
    case AssignRShift:
      return RShift;
    default:
      return Invalid;
  }
}

static const char *to_token_string(TokenType tok)
{
  switch (tok) {
    case Increment:
      return "+1";
    case Decrement:
      return "-1";
    case Plus:
      return "+";
    case Minus:
      return "-";
    case Multiply:
      return "*";
    case Divide:
      return "/";
    case LShift:
      /* Add spaces to avoid parsing it as template. */
      return " << ";
    case RShift:
      /* Add spaces to avoid parsing it as template. */
      return " >> ";
    default:
      return "";
  }
}

static string this_identifier_override(const SymbolClass *caller_class,
                                       const SymbolClass *callee_class,
                                       const string &base)
{
  if (callee_class->size == 0) {
    /* Call constructor for empty classes. */
    return callee_class->identifier + "_ctor_()";
  }
  if (caller_class != callee_class) {
    /* We need to figure out what inheritance path this function is visible in. */
    return base + caller_class->get_path_to_base_class(*callee_class);
  }
  return base;
}

struct CodegenContext : NodeErrorHandler {
  SymbolTable &table;
  metadata::Source &metadata;

  struct CodegenResult {
    string str;

    const SymbolClass *type;
    /* Array dimension of the current temporary. */
    int8_t array_dim = 0;
    bool is_bitfield = false;
    bool is_ptr = false;
    /* True if the value is just the this pointer. */
    bool is_this = false;
    /* Expression needs parentheses before member access (e.g. ternary). */
    bool needs_parentheses = false;

    CodegenResult(const SymbolVariable &var, const string &trivia)
        : str((var.is_constexpr ? var.value_str() : var.identifier) + trivia),
          type(&var.type),
          array_dim(var.array_dimensions),
          is_bitfield(var.is_bitfield),
          is_ptr(var.is_ptr),
          is_this(var.is_this)
    {
    }

    CodegenResult(const ast::Node &node, const SymbolClass &cls, int8_t array_dim = 0)
        : str(node.str_full()), type(&cls), array_dim(array_dim)
    {
    }

    CodegenResult(const string &str,
                  const SymbolClass &cls,
                  int8_t array_dim = 0,
                  bool is_bitfield = false,
                  bool is_ptr = false)
        : str(str), type(&cls), array_dim(array_dim), is_bitfield(is_bitfield), is_ptr(is_ptr)
    {
    }

    CodegenResult &cast(const bool to_ptr,
                        const SymbolClass &to,
                        ast::Node node,
                        NodeErrorHandler &err)
    {
      if (is_ptr != to_ptr) {
        err.error(node,
                  Diag::InvalidPointerCast,
                  type->original + (is_ptr ? " *" : ""),
                  to.original + (to_ptr ? " *" : ""));
      }

      /* Base class implicit conversions.
       * Note that builtin conversions are handled at runtime by the final compiler. */
      if (!to.is_builtin() && !type->is_builtin() && type != &to) {
        if (to.size > 0) {
          if (needs_parentheses) {
            str = "(" + str + ")";
          }
          /* Base class can be indirect (e.g. `d._C._B._A`). */
          str += type->get_path_to_base_class(to);
        }
        else {
          /* Call constructor directly for empty types. */
          str = to.identifier + "_ctor_()";
        }
      }
      return *this;
    }
  };

  /**
   * Expression parser for code generation using Pratt parsing.
   * Evaluates operand types and emits tokens in source order.
   */
  struct CodegenExpressionParser
      : public PrattParser<CodegenExpressionParser, CodegenResult, ast::Node> {
    using Base = PrattParser<CodegenExpressionParser, CodegenResult, ast::Node>;
    using Base::BindingPower;
    using Base::ErrorType;

   private:
    CodegenContext &ctx;
    const SymbolScope &scope;
    /* Point of instantiation of the containing function. */
    optional<SourceLocation> poi;
    ast::Node node;

   public:
    CodegenExpressionParser(CodegenContext &ctx, const SymbolScope &scope, ast::Node start_node)
        : ctx(ctx), scope(scope), node(start_node)
    {
      if (const SymbolFunction *fn = scope.parent_function(); fn) {
        poi = fn->poi;
      }
    }

    CodegenResult eval()
    {
      if (!node.is_valid()) {
        return {node, *ctx.table.err_cls};
      }
      return expr(0);
    }

    /**
     * CRTP Overrides
     */

    CodegenResult identifier(const ast::Node &t)
    {
      switch (t.type()) {
        case ast::NodeType::Constructor:
          return constructor(t);
        case ast::NodeType::FuncCall:
          return function(t, scope);
        case ast::NodeType::LocalVar:
          return variable(LocalVar(t).identifier(), scope);
        default:
          return {t, *ctx.table.err_cls};
      }
      return {t, *ctx.table.err_cls};
    }

    CodegenResult number_literal(const ast::Node &t)
    {
      const SymbolClass &cls = ctx.table.get_literal_type(t.str());
      if (cls.is_builtin() && (cls.builtin_class == builtin::float_t) && !t.str().ends_with('f')) {
        ctx.error(t, Diag::UnsupportedDoubleLiteral);
      }
      return {t, ctx.table.get_literal_type(t.str())};
    }

    CodegenResult string_literal(const ast::Node &t)
    {
      return {t, *ctx.table.str_cls};
    }

    CodegenResult parenthesis(const ast::Node &t, BindingPower /*p*/)
    {
      CodegenResult result = ctx.expr(ExprSub(t).expr(), scope);
      string front(t.front().str_with_whitespace());
      string back(t.back().str_with_whitespace());
      result.str = front + result.str + back;
      return result;
    }

    CodegenResult member(CodegenResult left, const ast::Node &t)
    {
      /* Replace `->` by `.` since `this` is converted into `self` semantic. */
      string op_str = (t.type() == NodeType::OpDeref) ? "." + trivia(t) : string(t.str_full());

      if (t.type() == ast::NodeType::OpDeref && !left.is_ptr) {
        ctx.error(t, Diag::OperatorInvalidPointer, left.type->original);
      }

      ast::Node right = consume();
      switch (right.type()) {
        case ast::NodeType::FuncCall: {
          const SymbolFunction *method = nullptr;
          CodegenResult rhs = function(right, *left.type, &method);
          if (method && method->fn_type == SymbolFunction::MEMBER) {
            /* Convert to the base class declaring an inherited method (e.g. `b._A.m()`). */
            left.cast(t.type() == NodeType::OpDeref, *method->parent_class(), right, ctx);
          }
          return {left.str + op_str + rhs.str, *rhs.type};
        }
        case ast::NodeType::LocalVar: {
          CodegenResult rhs = variable(LocalVar(right).identifier(), *left.type);
          if (left.type->is_srt()) {
            /* Remove access to SRT type (makes the resource global). */
            return {as_whitespace(left.str + op_str) + rhs.str,
                    *rhs.type,
                    rhs.array_dim,
                    rhs.is_bitfield,
                    rhs.is_ptr};
          }
          return {
              left.str + op_str + rhs.str, *rhs.type, rhs.array_dim, rhs.is_bitfield, rhs.is_ptr};
        }
        default:
          return {t, *ctx.table.err_cls};
      }
    }

    CodegenResult subscript(CodegenResult left, const ast::Node &t)
    {
      /* Subscript operator. */
      if (ast::Subscript sub = t; sub.is_valid()) {
        CodegenResult param = ctx.expr(sub.expr(), scope);

        string_view front = t.front().str_with_whitespace();
        string_view back = t.back().str_with_whitespace();

        if (left.array_dim > 0) {
          left.str += string(front) + param.str + string(back);
          left.array_dim -= 1;
          return left;
        }

        if (left.is_ptr) {
          if (left.is_this) {
            /* Special case for 'this': Dereference operator on 'this' is a noop since it is
             * converted to a reference in codegen. */
            left.is_ptr = false;
            return left;
          }
          /* Access the array of the BDA reference block. */
          left.str += "._ptr" + string(front) + param.str + string(back);
          left.is_ptr = false;
          return left;
        }

        /* Call subscript operator */
        if (left.type->operator_subscript) {
#if 0 /* Future operator overloading */
          if (true) {
            left.str = string(SymbolTable::subscript_operator_id) + '(' + left.str + ',' +
                       param.str + ')';
            return {left.str, left.type->operator_subscript->return_type};
          }
#endif
          left.str += string(front) + param.str + string(back);
          return {left.str, *left.type->operator_subscript->return_type};
        }
      }
      ctx.error(t, Diag::InvalidSubscript);
      return {t, *ctx.table.err_cls};
    }

    CodegenResult function_call(CodegenResult left, const ast::Node &t)
    {
      ctx.error(t, Diag::OperatorCalledIsNotFunction, left.type->identifier);
      return {t, *ctx.table.err_cls};
    }

    CodegenResult prefix(const ast::Node &t, BindingPower p)
    {
      using namespace builtin;
      TokenType op_type = t.front().type();
      CodegenResult rhs = expr(p);

      if (op_type == '&') {
        ctx.error(t, Diag::OperatorAddressOfUnsupported);
        return {t, *ctx.table.err_cls};
      }

      if (op_type == '*') {
        if (!rhs.is_ptr) {
          ctx.error(t, Diag::OperatorInvalidIndirection, rhs.type->original);
        }
        if (rhs.is_this) {
          /* Special case for 'this': Dereference operator on 'this' is a noop since it is
           * converted to a reference in codegen. */
          rhs.is_ptr = false;
          return rhs;
        }
        if (rhs.array_dim > 0) {
          /* Convert to `[0]` syntax for BDA. */
          rhs.str += "[0]";
          rhs.array_dim--;
          return rhs;
        }
        /* Convert to `._ptr[0]` syntax for BDA. */
        /* NOTE: May need to use a macro instead, for Metal support (e.g. `#define _PTR ._ptr`). */
        rhs.str += "._ptr[0]";
        rhs.is_ptr = false;
        return rhs;
      }

      if (rhs.is_ptr) {
        ctx.error(t, Diag::PointerArithmetic);
        return rhs;
      }

      if (rhs.is_bitfield) {
        if (op_type == Increment || op_type == Decrement) {
          ctx.error(t, Diag::OperatorBitfieldInvalid);
        }
      }
      ClassId type = unary_prefix_operator_return_type(op_type, *rhs.type);
      return {string(t.str_full()) + rhs.str, ctx.table.to_class(type)};
    }

    CodegenResult suffix(CodegenResult lhs, const ast::Node &t)
    {
      using namespace builtin;
      TokenType op_type = t.front().type();

      if (lhs.is_ptr) {
        ctx.error(t, Diag::PointerArithmetic);
        return lhs;
      }

      ClassId type = unary_suffix_operator_return_type(*lhs.type, op_type);

      if (lhs.is_bitfield) {
        if (op_type == Increment || op_type == Decrement) {
          ctx.error(t, Diag::OperatorBitfieldInvalid);
        }
      }
      return {lhs.str + string(t.str_full()), ctx.table.to_class(type)};
    }

    CodegenResult comma(CodegenResult lhs, const ast::Node &t, BindingPower p)
    {
      using namespace builtin;
      CodegenResult rhs = expr(p);
      return {lhs.str + string(t.str_full()) + rhs.str, *rhs.type};
    }

    CodegenResult binary(CodegenResult lhs, const ast::Node &t, BindingPower p)
    {
      using namespace builtin;
      TokenType op_type = t.front().type();

      CodegenResult rhs = expr(p);

      if (op_type == Assign) {
        /* Implicit conversion to base class. */
        rhs.cast(lhs.is_ptr, *lhs.type, t, ctx);
      }
      else if (lhs.is_ptr || rhs.is_ptr) {
        ctx.error(t, Diag::PointerArithmetic);
        return rhs;
      }

      ClassId type = binary_operator_return_type(*lhs.type, op_type, *rhs.type);

      if (lhs.is_bitfield) {
        if (TokenType sub_op = strip_assignment(op_type); sub_op != TokenType::Invalid) {
          /* Bitfield need to be manually read and write. The right hand side is wrapped in
           * parentheses since it can contain lower precedence operators.
           * Example: `a -= b - c` > `a = a - (b - c)`. */
          return {lhs.str + "=" + lhs.str + to_token_string(sub_op) + trivia(t) + "(" + rhs.str +
                      ")",
                  ctx.table.to_class(type)};
        }
      }

#if 0 /* Future operator overloading */
      if (true) {
        const string op_name = ctx.table.binary_type_to_id.find(op_type)->second;
        return {op_name + '(' + lhs.str + ',' + rhs.str + ')', type};
      }
#endif
      return {lhs.str + string(t.str_full()) + rhs.str, ctx.table.to_class(type)};
    }

    CodegenResult ternary(CodegenResult left,
                          const ast::Node &t,
                          BindingPower /*p_first*/,
                          BindingPower p_second)
    {
      ast::Node question = t;
      CodegenResult tval = ctx.expr(consume(), scope);
      ast::Node colon = consume();
      CodegenResult fval = expr(p_second);
      CodegenResult result = {left.str + string(question.str_full()) + tval.str +
                                  string(colon.str_full()) + fval.str,
                              *tval.type};
      result.needs_parentheses = true;
      return result;
    }

    TokenType peek() const
    {
      return node.is_valid() ? to_type(node) : Invalid;
    }

    ast::Node consume()
    {
      ast::Node n = node;
      node = node.next();
      return n;
    }

    TokenType to_type(const ast::Node &t) const
    {
      ast::NodeType type = t.type();
      switch (type) {
        case ast::NodeType::Invalid:
          return Invalid;
        case ast::NodeType::IdQualified:
        case ast::NodeType::FuncCall:
          return Word;
        case ast::NodeType::OpDeref:
          return Deref;
        default:
          return t.front().type();
      }
    }

    CodegenResult error(ErrorType err, lexit::TokenType type)
    {
      switch (err) {
        case ErrorType::ExpectedParenthesis:
          ctx.error(node, Diag::ExpectedParenthesis);
          break;
        case ErrorType::ExpectedColon:
          ctx.error(node, Diag::ExpectedColon);
          break;
        case ErrorType::InvalidOperator:
          ctx.error(node, Diag::OperatorTokenInvalid, to_str(type));
          break;
        case ErrorType::InvalidExpression:
          ctx.error(node, Diag::InvalidExprTypeCodegen);
          break;
      }
      return {node, *ctx.table.err_cls};
    }

   private:
    CodegenResult constructor(Constructor construct)
    {
      const SymbolClass &cls = scope.lookup_class(ctx.table, construct.identifier()).unwrap(&ctx);
      if (cls.is_srt()) {
        ctx.error(construct, Diag::ResourceTableConstructorNotAllowed, cls.identifier);
      }
      return ctx.initializer_list(construct.initializer_list(), scope, cls);
    }

    CodegenResult variable(IdQualified id, const SymbolScope &symbol_scope)
    {
      assert(id.is_valid());
      string whitespace = trivia(id);

      const SymbolVariable &var = symbol_scope.lookup_variable(ctx.table, id);
      if (var.is_error) {
        ctx.error(id, Diag::UnknownVariable, id.str());
        return {var, whitespace};
      }

      if (var.is_constexpr) {
        return {var, whitespace};
      }

      if (var.condition.is_valid()) {
        ctx.check_condition(id, var.condition, *var.parent);
      }

      if (var.type.is_srt()) {
        bool followed_by_dot = id.back().next() == '.';
        bool followed_by_member_call = id.parent().next().next() == NodeType::FuncCall;
        if (followed_by_dot && !followed_by_member_call) {
          /* Remove access to SRT type (makes the resource global). */
          return {as_whitespace(id.str_full()), var.type, 0, false, var.is_ptr};
        }
        /* SRT type is used in an expression (likely as function argument). Call the ctor. */
        CodegenResult result = {
            var.type.identifier + "_ctor_()" + whitespace, var.type, 0, false, var.is_ptr};
        /* Keep `*this` a noop. */
        result.is_this = var.is_this;
        return result;
      }

      if (var.reference_value.is_valid()) {
        CodegenResult result = ctx.expr(var.reference_value, scope);
        result.str += whitespace;
        return result;
      }

      bool preceded_by_dot = id.front().prev() == '.' ||
                             id.parent().prev().type() == NodeType::OpDeref;
      if (!var.is_static && !preceded_by_dot && var.parent->as_class() != nullptr) {
        ctx.implicit_this_uses++;
        return {ctx.this_identifier + "." + var.identifier + whitespace,
                var.type,
                var.array_dimensions,
                var.is_bitfield};
      }
      return {var, whitespace};
    }

    CodegenResult function(const ast::FuncCall &call,
                           const SymbolScope &symbol_scope,
                           const SymbolFunction **r_method = nullptr)
    {
      assert(call.is_valid());

      IdQualified id = call.identifier();

      if (id.str() == "decltype") {
        ctx.error(call, Diag::UnsupportedDecltypeInExpr);
        return {"", *ctx.table.err_cls};
      }

      /* If accessing a function in a different class, we need to set the location at the point of
       * instantiation. Otherwise we cannot use CRTP patterns. */
      SourceLocation loc = (&symbol_scope != &scope) ? poi.value_or(id.front()) : id.front();

      const SymbolFunction &sym = ctx.id_func_resolved_lookup(
          id, call.parameters(), symbol_scope, scope, loc);

      if (sym.is_error) {
        ctx.error(call, Diag::UnknownFunction, string(id.str()));
        return {"", *ctx.table.err_cls};
      }

      if (sym.is_inline) {
        ctx.error(call, Diag::InvalidInlinedFunctionLocation);
      }

      if (sym.is_virtual && (sym.is_overridden() || sym.is_pure_virtual)) {
        ctx.error(call, Diag::InvalidVirtualFunctionCall, sym.original);
        return {"", *ctx.table.err_cls};
      }

      if (r_method) {
        *r_method = &sym;
      }

      bool preceded_by_dot = call.prev().back() == '.' || call.prev().type() == NodeType::OpDeref;
      FuncParamList list = call.parameters();
      std::string params_str;
      if (sym.fn_type == SymbolFunction::MEMBER && !preceded_by_dot) {
        ctx.implicit_this_uses++;
        const SymbolFunction *method = sym.as_function();
        const SymbolFunction *scope_fn = scope.parent_function();
        if (scope_fn && scope_fn->fn_type == SymbolFunction::MEMBER) {
          params_str += this_identifier_override(
              scope_fn->parent_class(), method->parent_class(), ctx.this_identifier);
        }
        else {
          params_str += ctx.this_identifier;
        }

        if (!sym.arg_types.empty()) {
          params_str += ", ";
        }
      }

      int param_count = 0;
      for (Expr param : list.children_of_type<Expr>()) {
        /* Builtin type constructors can have less parameter declared than allowed (e.g. overloads
         * are implicit). In this case we cannot cast. */
        if (!sym.is_builtin_ctor()) {
          if (sym.arg_types.size() <= param_count) {
            ctx.error(list, Diag::CompilerErrorInvalidFunctionLookup);
            break;
          }
          const SymbolClass *arg_type = sym.arg_types[param_count];
          /* TODO(fclem): Parameters cannot be pointers (not yet) because of pointers typed to
           * their buffer declaration. */
          params_str += ctx.expr(param, scope).cast(false, *arg_type, param, ctx).str;
        }
        else {
          params_str += ctx.expr(param, scope).str;
        }
        params_str += ctx.opt_str(param.back().next(), Comma);
        ++param_count;
      }

      /* Default arguments. */
      for (; param_count < sym.arg_defaults.size(); ++param_count) {
        if (sym.arg_defaults[param_count].is_valid()) {
          if (param_count != 0) {
            params_str += ", ";
          }
          /* Note: We evaluate the expression from where it was defined, in the function scope. */
          params_str += ctx.expr(sym.arg_defaults[param_count], sym).str;
        }
        else {
          ctx.error(list, Diag::MissingParameterForCall, sym.identifier);
        }
      }

      params_str = std::string(list.front().str_with_whitespace()) + params_str +
                   std::string(list.back().str_with_whitespace()) + trivia(call);

      return {sym.identifier + trivia(id) + params_str, *sym.return_type};
    }
  };

  struct StringBuilder {
    Token curr;
    stringstream ss;

    StringBuilder &operator<<(Token tok)
    {
      ss << tok.str_with_whitespace();
      curr = curr.next();
      return *this;
    }

    StringBuilder &operator<<(const string &str)
    {
      ss << str;
      curr = curr.next();
      return *this;
    }

    StringBuilder &operator<<(const string_view &str)
    {
      ss << str;
      curr = curr.next();
      return *this;
    }

    StringBuilder &operator<<(const Node &node)
    {
      ss << node.front().buf_->substr(node.front(), node.back(), true);
      curr = node.back().next();
      return *this;
    }

    StringBuilder &operator<<(const StringBuilder &sb)
    {
      ss << sb.ss.str();
      curr = curr.next();
      return *this;
    }
  } builder;

  CodegenContext(SourceProcessor::Parser &parser,
                 SymbolTable &symbols,
                 metadata::Source &metadata,
                 SourceProcessor::ErrorHandler &error_handler)
      : NodeErrorHandler(error_handler),
        table(symbols),
        metadata(metadata),
        builder(Token::invalid(&parser))
  {
  }

  string process(SymbolScope &symbol, LocalScope node)
  {
    local_scope(node, symbol);
    return builder.ss.str();
  }

 private:
  static string trivia(Token t)
  {
    string_view no_ws = t.str();
    return string(t.str_with_whitespace().substr(no_ws.size()));
  }

  static string trivia(Node node)
  {
    return trivia(node.back());
  }

  static string as_whitespace(string_view str)
  {
    size_t lines = count(str.begin(), str.end(), '\n');
    size_t spaces = str.find_last_of("\n");
    if (spaces != string::npos) {
      spaces = str.length() - (spaces + 1);
    }
    else {
      spaces = str.length();
    }
    return string(lines, '\n') + string(spaces, ' ');
  }

  void skip_node(Node node)
  {
    if (node.is_valid()) {
      const TokenBuffer *buf = node.front().buf_;
      string_view str = buf->substr(node.front(), node.back(), true);
      builder.ss << as_whitespace(str);
      builder.curr = node.back().next();
    }
  }

  /* Only go to next token if matching an optional token. */
  template<typename... Args> bool skip_if(Args... expected)
  {
    if (((builder.curr == TokenType(expected)) || ...)) {
      string_view str = builder.curr.str_with_whitespace();
      builder << as_whitespace(str);
      return true;
    }
    return false;
  }

  void line(Token tok)
  {
    builder.ss << "\n#line " + to_string(tok.line_number()) + "\n";
  }

  void line(Node node)
  {
    line(node.front());
  }

  void jump_to(Token tok)
  {
    line(tok);
    builder.ss << string(tok.char_number(), ' ');
    builder.curr = tok;
  }

  /* Only go to next token if matching an optional token. */
  template<typename... Args> bool match_if(Args... expected)
  {
    if (((builder.curr == TokenType(expected)) || ...)) {
      builder << builder.curr;
      return true;
    }
    return false;
  }

  void local_scope(LocalScope node, SymbolScope &symbol)
  {
    assert(node.is_valid());

    /* Check if scope started with a bracket, otherwise we could emit a contained scope last token
     * because of the last jump_to. */
    bool has_bracket = false;
    if (symbol.parent != nullptr) {
      if (symbol.type == SymbolScope::NAMESPACE) {
        skip_if('{');
      }
      else {
        has_bracket = match_if('{');
      }
    }

    /* Resource guards for local SRT variables. Can be phased out once we remove the need for
     * resource_table_get.  */
    string cond = !symbol.as_function() ? condition(&symbol) : "";
    if (!cond.empty()) {
      builder.ss << string("\n#if ") + cond + "\n";
      jump_to(builder.curr);
    }

    if (node.child_first().is_valid()) {
      jump_to(node.child_first().front());
    }

    int local_scope_id = 0;
    /* Statements following a return are unreachable. Skip them to avoid emitting dead code. This
     * is especially important for inlined functions without wrapper loop, where no `break` is
     * emitted after the return (see 'inline_function'). */
    bool after_return = false;
    for (Node node : node.children_range()) {
      if (after_return && !inlining_stack.empty() && node.type() != NodeType::Preprocessor) {
        skip_node(node);
        continue;
      }
      switch (node.type()) {
        case NodeType::Preprocessor:
          jump_to(node.front());
          builder << node;
          break;
        case NodeType::Namespace:
          namespace_decl(ast::Namespace(node), symbol);
          break;
        case NodeType::VarDecl:
          var_decl(VarDecl(node), symbol);
          break;
        case NodeType::ClassDecl:
          class_decl(ClassDecl(node), symbol);
          break;
        case NodeType::FuncDecl:
          func_decl(FuncDecl(node), symbol);
          break;
        case NodeType::FuncForwardDecl:
          func_forward_decl(FuncForwardDecl(node), symbol);
          break;
        case NodeType::TemplateDecl:
          skip_node(node);
          break;
        case NodeType::TemplateInst:
          template_inst(TemplateInst(node), symbol);
          break;
        case NodeType::TemplateSpec:
          template_spec(TemplateSpec(node), symbol);
          break;
        case NodeType::UsingStmt:
          skip_node(node);
          break;
        case NodeType::ForLoop:
          for_loop(node, *symbol.child_scope(local_scope_id++));
          break;
        case NodeType::WhileLoop:
          while_loop(node, *symbol.child_scope(local_scope_id++));
          break;
        case NodeType::DoWhileLoop:
          do_while_loop(node, *symbol.child_scope(local_scope_id++));
          break;
        case NodeType::SwitchStmt:
          switch_statement(node, symbol, local_scope_id);
          break;
        case NodeType::ReturnStmt:
          return_statement(node, symbol);
          after_return = true;
          break;
        case NodeType::StructuredBinding:
          structured_binding(node, symbol);
          break;
        case NodeType::IfStmt:
          if (Condition(node.child_first()).attributes().contains_attr("static_branch")) {
            static_if_statement(node, symbol, local_scope_id);
          }
          else {
            if_statement(node, symbol, local_scope_id);
          }
          break;
        case NodeType::ElseIfStmt:
        case NodeType::ElseStmt:
          /* Should have been processed by the if statement. */
          break;
        case NodeType::LocalStmt:
          local_statement(node, symbol);
          break;
        case NodeType::LocalScope:
          local_scope(LocalScope(node), *symbol.child_scope(local_scope_id++));
          break;
        case NodeType::PipelineDecl:
          pipeline_decl(node, symbol);
          break;
        default:
          builder << node;
          break;
      }
    }

    if (!cond.empty()) {
      builder.ss << string("\n#endif\n");
    }

    if (symbol.parent != nullptr) {
      jump_to(node.back());
      if (symbol.type == SymbolScope::NAMESPACE) {
        skip_if('}');
      }
      else if (has_bracket) {
        match_if('}');
      }
    }
  }

  /* Copy the compilation constants of a pipeline, with values replaced by their result.
   * #lower_pipeline_definition only understands a single token as value, and can't resolve
   * expressions like the enum value `Foo::A`. */
  void pipeline_constants(InitializerList list, SymbolScope &scope)
  {
    auto copy_until = [&](Token start, Token end) {
      builder.ss << start.buf_->substr(start, end, true);
    };

    /* A positional value doesn't name its constant, and would be dropped without an error. */
    for (Initializer init : list.children_of_type<Initializer>()) {
      error(init, Diag::ExpectedDesignatedInitializer);
    }

    Token curr = list.front();
    for (DesignatedInitializer init : list.children_of_type<DesignatedInitializer>()) {
      Expr value = init.assign().child_first();
      if (!value.is_valid() || !value.child_first().is_valid()) {
        error(init, Diag::ExprNotIntegralConstant);
        continue;
      }

      auto result = table.expr_type_analysis(scope, value.child_first()).unwrap(this);
      if (!result.is_constexpr() || result.array_dim != 0 || !result.value.is_scalar() ||
          result.value.comp_type() == ConstexprValue::FLOAT)
      {
        error(value, Diag::ExprNotIntegralConstant);
        continue;
      }

      copy_until(curr, value.front().prev());
      builder.ss << ' ' << constexpr_to_string(result.value);
      curr = value.back().next();
    }

    copy_until(curr, list.back());
    builder.curr = list.back().next();
  }

  void pipeline_decl(PipelineDecl stmt, SymbolScope &scope)
  {
    const SymbolVariable &pipeline = scope.lookup_variable(table, stmt.identifier());

    const bool is_graphic = stmt.type().str() == "PipelineGraphic";

    FuncParamList params = stmt.parameters();

    jump_to(stmt.front());
    builder << stmt.type();
    builder << pipeline.identifier;
    builder.curr = params.front();
    match_if('(');

    Expr constants_init = Node{};

    if (is_graphic) {
      Expr vert_fn = params.child_first();
      IdQualified vert_id = LocalVar(vert_fn.child_first()).identifier();
      if (!vert_fn.is_valid() || vert_fn.child_count() != 1 || !vert_id.is_valid()) {
        error(params, Diag::ExpectedVertexShaderEntryPoint);
        return;
      }
      /* Resolve vertex function. */
      auto &fn = scope.lookup_function(table, vert_id).unwrap(this);
      if (fn.entry_point_type != SymbolFunction::EntryPointType::VERT) {
        error(vert_fn, Diag::ExpectedVertexShaderEntryPoint);
        return;
      }
      builder << fn.identifier;
      builder.curr = vert_fn.back().next();
      match_if(',');

      Expr frag_fn = vert_fn.next();
      IdQualified frag_id = LocalVar(frag_fn.child_first()).identifier();
      if (!frag_fn.is_valid() || frag_fn.child_count() != 1 || !frag_id.is_valid()) {
        error(frag_fn, Diag::ExpectedFragmentShaderEntryPoint);
        return;
      }
      /* Resolve fragment function. */
      auto &fn2 = scope.lookup_function(table, frag_id).unwrap(this);
      if (fn2.entry_point_type != SymbolFunction::EntryPointType::FRAG) {
        error(frag_fn, Diag::ExpectedFragmentShaderEntryPoint);
        return;
      }
      builder << fn2.identifier;
      builder.curr = frag_fn.back().next();
      match_if(',');

      constants_init = frag_fn.next();
    }
    else {
      Expr comp_fn = params.child_first();
      IdQualified comp_id = LocalVar(comp_fn.child_first()).identifier();
      if (!comp_fn.is_valid() || comp_fn.child_count() != 1 || !comp_id.is_valid()) {
        error(comp_fn, Diag::ExpectedComputeShaderEntryPoint);
        return;
      }
      /* Resolve compute function. */
      auto &fn = scope.lookup_function(table, comp_id).unwrap(this);
      if (fn.entry_point_type != SymbolFunction::EntryPointType::COMP) {
        error(comp_fn, Diag::ExpectedComputeShaderEntryPoint);
        return;
      }
      builder << fn.identifier;
      builder.curr = comp_fn.back().next();
      match_if(',');

      constants_init = comp_fn.next();
    }

    while (constants_init.is_valid()) {
      if (Constructor ctor(constants_init.child_first()); ctor.is_valid()) {
        auto &cls = scope.lookup_class(table, ctor.identifier()).unwrap(this);
        InitializerList list = ctor.initializer_list();
        builder << cls.identifier;
        pipeline_constants(list, scope);
        if (list.back().next() == ',') {
          builder << list.back().next();
        }
      }
      else {
        error(constants_init, Diag::ExpectedResourceTableInitializer);
      }
      constants_init = constants_init.next();
    }

    builder.curr = params.back();
    match_if(')');
    match_if(';');
  }

  void return_statement(ReturnStmt stmt, SymbolScope &scope)
  {
    if (SymbolFunction *fn = scope.parent_function(); fn) {
      string ret_val;
      if (auto [r_fn, call] = get_inlined_function(stmt.expression(), scope); r_fn) {
        ret_val = inline_function(r_fn, call, scope);
        /* Resume. */
        jump_to(stmt.front());
      }

      if (fn->is_inline) {
        SymbolVariable *var = fn->lookup_variable(SymbolFunction::inline_fn_ret_id);
        builder.ss << var->identifier << " = ";
      }
      else {
        match_if(Return);
      }

      if (!ret_val.empty()) {
        builder.ss << ret_val;
      }
      else if (InitializerList list(stmt.expression().child_first()); list.is_valid()) {
        builder.ss << initializer_list(list, scope, *fn->return_type).str;
      }
      else {
        builder.ss
            << expr(stmt.expression(), scope).cast(false, *fn->return_type, stmt, *this).str;
      }
      builder.curr = stmt.expression().back().next();

      if (fn->is_inline) {
        /* Exit the wrapper loop, see 'inline_function'. */
        builder.ss << (inlined_wrapper_loop ? "; break" : ";");
      }
      match_if(';');
    }
    else {
      error(stmt, Diag::ReturnOutsideFunction);
    }
  }

  void structured_binding(StructuredBinding decl, SymbolScope &scope)
  {
    SymbolVariable *tmp_var = scope.lookup_variable(decl.tmp_id());

    AssignStmt assign = decl.assign();

    Token decl_front = decl.front();
    Token assign_front = assign.front();

    int pad = assign_front.char_number() - decl_front.char_number();

    jump_to(decl_front);
    /* Replace 'auto [a, b]' by the tmp variable declaration. */
    string decl_str = tmp_var->type.identifier + " " + tmp_var->identifier;
    /* Add padding until the assign statement. */
    builder.ss << decl_str + string(max(0, pad - int(decl_str.size())), ' ');

    builder.curr = assign_front;
    assignment(assign, scope, tmp_var);
    match_if(';');
  }

  void switch_statement(SwitchStmt stmt, SymbolScope &scope, int &local_scope_id)
  {
    match_if(Switch);
    condition(stmt.condition(), scope, false, false);
    match_if('{');

    for (Node node : stmt.children_range()) {
      switch (node.type()) {
        case NodeType::Preprocessor:
          builder << node;
          break;
        case NodeType::SwitchCase: {
          SwitchCase switch_case(node);
          jump_to(switch_case.front());
          match_if(Case, Default);
          if (!switch_case.is_default_case()) {
            Node val = switch_case.value();
            if (val.type() == NodeType::IdQualified) {
              IdQualified id = val;

              assert(id.is_valid());
              const SymbolVariable &var = scope.lookup_variable(table, id);
              if (var.is_error) {
                error(id, Diag::UnknownVariable, string(id.str()));
                builder << id;
              }
              else if (var.is_constexpr) {
                builder.ss << var.value_str() + trivia(id);
              }
              else {
                error(id, Diag::ExprNotIntegralConstant);
              }
            }
            else {
              builder << val;
            }
            builder.curr = val.back().next();
          }
          match_if(Colon);
          local_scope(switch_case.body(), *scope.child_scope(local_scope_id++));
          break;
        }
        case NodeType::Condition:
          break; /* Already processed. */
        default:
          assert(0);
      }
    }
    jump_to(stmt.back());
    match_if('}');
  }

  void loop_unroll(ForLoop stmt, SymbolScope &scope)
  {
    VarDecl init_stmt = stmt.condition().child_first();
    LocalStmt cond_stmt = init_stmt.next();
    LocalStmt end_stmt = cond_stmt.next();
    Expr cond_expr = cond_stmt.expr();
    Expr end_expr = end_stmt.expr();
    if (!init_stmt.is_valid()) {
      error(stmt, Diag::UnrolledLoopMissingInit);
      return;
    }
    Declarator decl = init_stmt.child_first(NodeType::Declarator);

    SymbolVariable &var = scope.lookup_variable(table, decl.identifier());
    if (var.is_error) {
      error(decl.identifier(), Diag::UnknownVariable, decl.identifier().str());
      return;
    }
    /* Check if only a single var is declared. */
    if (decl.next(NodeType::Declarator).is_valid()) {
      error(init_stmt.type(), Diag::UnrolledLoopMultipleVariables);
      return;
    }
    /* Check if loop variable is of integer type. */
    const SymbolClass &cls = var.type;
    if (&cls != table.int_cls && &cls != table.uint_cls) {
      error(init_stmt.type(), Diag::UnrolledLoopNonIntVar);
      return;
    }
    /* Check if loop variable is init by constexpr. */
    Expr init_expr = decl.initial_value().expr();
    if (!init_expr.is_valid()) {
      error(decl, Diag::UnrolledLoopMissingAssignment);
      return;
    }
    auto result = table.expr_type_analysis(scope, init_expr.child_first()).unwrap(this);
    if (!result.is_constexpr()) {
      error(decl, Diag::UnrolledLoopNotConstexpr);
      return;
    }
    ConstexprValue val = result.value;
    /* Check if loop statement assign to and only to the loop variable. */
    for (Node node : end_expr.children_range()) {
      if (node.type() == NodeType::Op && node.front() == ',') {
        error(end_stmt, Diag::UnrolledLoopCommaOperator);
      }
    }
    if (this->err_handler.err) {
      return;
    }

    /* Replace loop variable resolved value with constexpr value. */
    var.is_constexpr = true;
    var.value = val;
    /* Run a small virtual machine. For each iteration, check the condition, and run the loop
     * statement. */
    for (int i = 0;; i++) {
      auto result = table.expr_type_analysis(scope, cond_expr.child_first()).unwrap(this);
      if (!result.is_constexpr()) {
        error(cond_expr, Diag::UnrolledLoopNotConstexpr);
        break;
      }
      /* Break if condition is false. */
      if (result.value.comp_as<int>(0) == 0) {
        break;
      }
      /* Break if too many iterations. */
      if (i >= 64) {
        error(stmt, Diag::UnrolledLoopTooManyIterations);
        break;
      }
      /* Generate the loop body. */
      jump_to(stmt.body().front());
      local_scope(stmt.body(), scope);

      /* Evaluate the loop statement. */
      var.value = eval_constexpr_with_side_effects(var, end_expr, scope);
      if (err_handler.err) {
        break;
      }
    }

    /* Restore. */
    var.is_constexpr = false;

    jump_to(stmt.back().next());
  }

  ConstexprValue eval_constexpr_with_side_effects(SymbolVariable &var,
                                                  Expr expr,
                                                  const SymbolScope &scope)
  {
    if (expr.child_count() == 2) {
      /* ExpressionParser will not evaluate increment and decrement operators.
       * We have to handle it ourselves. */
      TokenType op_type = Invalid;
      LocalVar local_var = expr.child_first();
      if (expr.child_last().type() == NodeType::Op) {
        local_var = expr.child_first();
        op_type = expr.back().type();
      }
      else if (expr.child_first().type() == NodeType::Op) {
        local_var = expr.child_last();
        op_type = expr.front().type();
      }

      if (local_var.is_valid()) {
        if (&scope.lookup_variable(table, local_var.identifier()) != &var) {
          error(expr, Diag::UnrolledLoopMustAssignToVar, var.identifier);
          return ConstexprError(0);
        }
        /* Assign with the correct type cast. */
        switch (op_type) {
          case Decrement:
            return --var.value;
          case Increment:
            return ++var.value;
          default:
            break;
        }
      }
    }
    else {
      /* ExpressionParser will not evaluate assignment operator (=,+=,-=, ..)s.
       * We have to handle it ourselves. */
      LocalVar local_var = expr.child_first();
      if (local_var.is_valid()) {
        if (&scope.lookup_variable(table, local_var.identifier()) != &var) {
          error(expr, Diag::UnrolledLoopMustAssignToVar, var.identifier);
          return ConstexprError(0);
        }
        Node op = local_var.next();
        if (op.type() == NodeType::Op) {
          Node node = op.next();

          auto result = table.expr_type_analysis(scope, node).unwrap(this);
          if (!result.is_constexpr()) {
            error(expr, Diag::UnrolledLoopNotConstexpr, var.identifier);
            return ConstexprError(0);
          }

#ifdef _MSC_VER
/* Silence warning about bool operand.
 * They cannot happen because they are caught by the above check */
#  pragma warning(push)
#  pragma warning(disable : 4805)
#endif

          /* Assign with the correct type cast. */
          switch (op.front().type()) {
            case Assign:
              return var.value = result.value;
            case AssignAdd:
              return var.value += result.value;
            case AssignSub:
              return var.value -= result.value;
            case AssignMul:
              return var.value *= result.value;
            case AssignDiv:
              if (contains_zero(result.value)) {
                error(expr, Diag::ConstexprDivisionByZero);
                return ConstexprError(0);
              }
              if (contains_division_overflow(var.value, result.value)) {
                error(expr, Diag::ConstexprIntegerOverflow);
                return ConstexprError(0);
              }
              return var.value /= result.value;
            default:
              break;
          }
#ifdef _MSC_VER
#  pragma warning(pop)
#endif
        }
      }
    }
    error(expr, Diag::UnrolledLoopInvalidExpression, var.identifier);
    return ConstexprError(0);
  }

  void for_loop(ForLoop stmt, SymbolScope &scope)
  {
    if (stmt.condition().attributes().contains_attr("unroll")) {
      loop_unroll(stmt, scope);
      return;
    }
    match_if(For);
    condition(stmt.condition(), scope, true, true);
    local_scope(stmt.body(), scope);
  }

  void while_loop(WhileLoop stmt, SymbolScope &scope)
  {
    match_if(While);
    condition(stmt.condition(), scope, false, true);
    local_scope(stmt.body(), scope);
  }

  void do_while_loop(DoWhileLoop stmt, SymbolScope &scope)
  {
    match_if(Do);
    local_scope(stmt.body(), scope);
    match_if(While);
    condition(stmt.condition(), scope, false, true);
    match_if(';');
  }

  void local_statement(LocalStmt stmt, SymbolScope &scope)
  {
    skip_node(stmt.attributes());

    if (auto [fn, call] = get_inlined_function(stmt.expr(), scope); fn) {
      inline_function(fn, call, scope);
      jump_to(stmt.back().next());
      return;
    }

    builder.ss << expr(stmt.expr(), scope).str;
    builder.curr = stmt.expr().back().next();
    match_if(';');
  }

  void namespace_decl(ast::Namespace ns, SymbolScope &scope)
  {
    SymbolScope *sym = &scope;
    for (Id id : ns.identifier().children_of_type<Id>()) {
      sym = sym->scopes[string(id.str())];
    }
    skip_if(TokenType::Namespace);
    skip_node(ns.identifier());
    local_scope(ns.body(), *sym);
  }

  void enum_decl(ClassDecl decl, SymbolScope &scope)
  {
    /* Default to parent scope for anonymous enums. */
    SymbolScope *body_scope = &scope;
    const IdQualified id = decl.identifier();
    if (id.is_valid()) {
      auto it = scope.scopes.find(string(id.str()));
      if (it == scope.scopes.end()) {
        error(decl, Diag::CompilerErrorChildScopeNotFound);
        return;
      }
      body_scope = it->second;
    }
    SymbolClass *enum_cls = id.is_valid() ? body_scope->as_class() : nullptr;
    LocalScope body = decl.body();

    IdQualified type = decl.parent_class();

    if (enum_cls && id.is_valid()) {
      /* TODO(fclem): Remove. Compatibility with previous BSL version. */
      builder.ss << "\n#define " << enum_cls->identifier << " " << type.str() << "\n";
    }

    jump_to(decl.front());

    /* Treat enum values as static variables. */
    for (EnumValue val : body.children_of_type<EnumValue>()) {
      line(val.front());
      string type_str = string("static constexpr ") + string(type.str());
      builder << type_str;
      /* Pretty align. */
      builder.ss << string(
          max(int64_t(1), int64_t(val.front().char_number()) - int64_t(type_str.size())), ' ');

      const SymbolVariable &var = id_var_decl_resolved(val.identifier(), *body_scope);
      builder << " = " + var.value_str();
      builder << string(";");
    }
  }

  SymbolClass &lookup_class(IdQualified id, const SymbolScope &scope, int nested_id)
  {
    if (id.is_valid()) {
      return scope.lookup_class(table, id).unwrap(this);
    }
    SymbolClass *cls = scope.lookup_class("a" + to_string(nested_id));
    return cls ? *cls : *table.err_cls;
  }

  void class_decl(ClassDecl decl,
                  SymbolScope &scope,
                  int nested_id = 0,
                  /* Resolved, templated class instance. */
                  SymbolClass *inst_cls = nullptr)
  {
    if (decl.is_enum()) {
      enum_decl(decl, scope);
      return;
    }

    SymbolClass &cls = inst_cls ? *inst_cls : lookup_class(decl.identifier(), scope, nested_id);
    if (cls.is_error) {
      error(decl, Diag::UnknownClassInstantiation);
      return;
    }

    LocalScope body = decl.body();

    /* Emit CRTP base class implicit instantiation. */
    for (auto [id, base] : cls.base_classes) {
      if (base->is_crtp) {
        ClassDecl decl = base->template_data->decl.decl();
        NOTE(id, Diag::NoteInstantiationClassTemplateRequested, base->identifier);
        class_decl(decl, cls, 0, base);
      }
    }

    {
      /* Emit nested classes. */
      int class_id = 0;
      for (ClassDecl decl : body.children_of_type<ClassDecl>()) {
        class_decl(decl, cls, class_id);
        ++class_id;
      }
    }

    if (cls.is_srt()) {
      generate_srt_placeholder_macros(cls);
      lint_compilation_constant_redefinition(cls);
    }

    /* Emit static variables. */
    for (VarDecl decl : body.children_of_type<VarDecl>()) {
      if (decl.type().is_static()) {
        var_decl(decl, cls);
      }
    }

    /* Rollback to front. */
    jump_to(decl.front());

    /* Then emit the class itself. */
    builder << "struct" + trivia(builder.curr);

    skip_node(decl.attributes());

    if (cls.is_anonymous) {
      builder.ss << cls.identifier << " ";
    }
    else {
      builder << cls.identifier + trivia(decl.identifier());
    }

    builder.curr = body.front();
    match_if('{');

    if (cls.is_union) {
      union_members_decl(cls);
    }
    else {
      class_members_decl(decl, cls);
    }

    jump_to(body.back());
    match_if('}');
    match_if(';');

    line(body.front());
    builder.ss << class_default_constructor(decl, cls) + "\n";

    if (cls.is_union) {
      builder.ss << "\n";
      NOTE(decl, Diag::NoteDeclarationUnionRequested, string(decl.identifier().str()));

      /* Emit getter and setters. */
      for (SymbolVariable *var : cls.non_static_variables_in_declaration_order()) {
        builder.ss << union_getter(cls, *var) + "\n";
        builder.ss << union_setter(cls, *var) + "\n";
      }
    }

    if (cls.is_crtp) {
      /* Do not emit member functions for CRTP since they could reference the derived type (which
       * is not yet defined). Instead we let the derived type handle the method instantiations. */
      return;
    }

    if (cls.parent->as_class()) {
      /* Do not emit member functions for nested classes, let the parent class do it. */
      return;
    }

    /* Member functions. */
    class_and_crtp_functions_prototypes(body, cls);
    class_and_crtp_functions_decl(body, cls);
  }

  /* Call `fn` with the body and symbol of each class nested in `cls`, including anonymous ones. */
  template<typename FnT>
  void foreach_nested_class(LocalScope body, SymbolClass &cls, const FnT &fn)
  {
    int class_id = 0;
    for (ClassDecl decl : body.children_of_type<ClassDecl>()) {
      /* Enums count, the identifiers of anonymous classes are based on the declaration index. */
      const int nested_id = class_id++;
      if (decl.is_enum()) {
        continue;
      }
      SymbolClass &nested = lookup_class(decl.identifier(), cls, nested_id);
      if (!nested.is_error) {
        fn(decl.body(), nested);
      }
    }
  }

  void class_and_crtp_functions_prototypes(LocalScope body, SymbolClass &cls)
  {
    for (auto [id, base] : cls.base_classes) {
      if (base->is_crtp) {
        ClassDecl decl = base->template_data->decl.decl();
        NOTE(id, Diag::NoteInstantiationClassTemplateRequested, base->identifier);
        class_functions_prototypes(decl.body(), *base);
      }
    }
    class_functions_prototypes(body, cls);
  }

  void class_and_crtp_functions_decl(LocalScope body, SymbolClass &cls)
  {
    for (auto [id, base] : cls.base_classes) {
      if (base->is_crtp) {
        ClassDecl decl = base->template_data->decl.decl();
        NOTE(id, Diag::NoteInstantiationClassTemplateRequested, base->identifier);
        class_functions_decl(decl.body(), *base);
      }
    }
    class_functions_decl(body, cls);
  }

  void class_functions_prototypes(LocalScope body, SymbolClass &cls)
  {
    foreach_nested_class(body, cls, [&](LocalScope nested_body, SymbolClass &nested) {
      class_and_crtp_functions_prototypes(nested_body, nested);
    });

    if (cls.is_anonymous) {
      return;
    }

    vector<SymbolFunction *> prototypes;
    for (SymbolFunction *fn : cls.functions_in_declaration_order()) {
      /* Filter inherited functions. */
      if (fn->parent_class() != &cls || fn->template_data != nullptr) {
        continue;
      }
      /* Filter functions that aren't used before their definition. See
       * 'check_function_prototypes'. Template specializations are kept unconditionally with their
       * first declaration. */
      if (fn->needs_prototype) {
        prototypes.push_back(fn);
      }
      for (SymbolFunction *overload = fn->overload_next; overload != nullptr;
           overload = overload->overload_next)
      {
        if (overload->needs_prototype || overload->template_data != nullptr) {
          prototypes.push_back(overload);
        }
      }
    }

    if (prototypes.empty()) {
      /* Do not emit preprocessor directives for classes without any prototype. */
      return;
    }

    /* Emit function prototypes. */
    /* Prototypes are not needed with MSL wrapper class. */
    builder.ss << "\n#ifndef GPU_METAL\n";
    for (SymbolFunction *fn : prototypes) {
      func_forward_decl(*fn, false, false);
    }
    builder.ss << "#endif\n";
  }

  void class_functions_decl(LocalScope body, SymbolClass &cls)
  {
    foreach_nested_class(body, cls, [&](LocalScope nested_body, SymbolClass &nested) {
      class_and_crtp_functions_decl(nested_body, nested);
    });

    if (cls.is_anonymous) {
      return;
    }

    /* Emit function members. */
    for (FuncDecl decl : body.children_of_type<FuncDecl>()) {
      func_decl(decl, cls);
    }
  }

  void class_members_decl(ClassDecl decl, SymbolClass &cls)
  {
    LocalScope body = decl.body();
    /* Emit member variables. */
    int member_count = 0;
    int class_id = 0;
    for (auto [_, cls] : cls.base_classes) {
      if (cls->size > 0) {
        builder.ss << cls->identifier << " _" << cls->identifier << "; ";
        member_count++;
      }
    }
    for (Node node : body.children_range()) {
      switch (node.type()) {
        case NodeType::VarDecl: {
          VarDecl decl = node;
          if (!decl.type().is_static()) {
            member_count += var_decl(decl, cls, true, true);
          }
          break;
        }
        case NodeType::ClassDecl: {
          ClassDecl decl = node;
          if (decl.is_anonymous() && !decl.is_enum()) {
            /* Anonymous class are instantiated as regular members. */
            jump_to(decl.front());
            string id = "a" + to_string(class_id);
            id_type_resolved(id, cls);
            builder.ss << " " << id << "_;";
            member_count++;
          }
          ++class_id;
          break;
        }
        default:
          break;
      }
    }

    if (member_count == 0) {
      /* Add padding member. Empty class are invalid in GLSL. */
      builder.ss << "int _pad;";
    }

    if (cls.is_srt()) {
      parse_class_metadata(cls, body);
    }
  }

  void lint_compilation_constant_redefinition(SymbolClass &cls)
  {
    vector<const SymbolVariable *> compilation_constants;
    /* Avoid infinite loops or redundant visit. */
    vector<const SymbolClass *> visited_srt;

    auto check_class = [&](auto &self, const SymbolClass &cls) {
      if (std::ranges::find(visited_srt, &cls) != visited_srt.end()) {
        return;
      }
      visited_srt.emplace_back(&cls);

      for (const auto &[k, v] : cls.variables) {
        const SymbolVariable &member = *v.second;
        if (member.is_compilation_const) {
          /* Check for duplicate O(N^2). */
          for (const SymbolVariable *other : compilation_constants) {
            if (other->original == member.original) {
              NOTE(other->loc.tok, Diag::CompilationConstantPreviousDecl, "");
              error(member.loc.tok, Diag::CompilationConstantRedefinition, member.original);
            }
          }
          compilation_constants.emplace_back(&member);
        }
        if (member.type.srt_type == ResourceTableType::RESOURCE_TABLE) {
          /* Recurse. */
          self(self, member.type);
        }
      }
    };

    check_class(check_class, cls);
  }

  void generate_srt_placeholder_macros(SymbolClass &cls)
  {
    string access_macros = "#pragma resource_access ";
    for (const auto &[k, v] : cls.variables) {
      const SymbolVariable &member = *v.second;
      if (member.type.is_srt()) {
        access_macros += " access_" + cls.identifier + "_" + member.identifier + "()";
        access_macros += " " + member.type.identifier + "_ctor_()";
      }
      else {
        access_macros += " access_" + cls.identifier + "_" + member.identifier + "()";
        access_macros += " " + member.identifier + "";
      }
    }

    builder.ss << "\n" + access_macros + "\n";
    builder.ss << "\n#pragma resource_defines " + cls.identifier + "\n";
  }

  string size_to_float_vec_type_str(size_t member_size)
  {
    if (member_size == 4) {
      return "float";
    }
    if (member_size == 8) {
      return "float2";
    }
    if (member_size == 12) {
      return "float3";
    }
    if (member_size == 16) {
      return "float4";
    }
    return "ERROR";
  }

  void union_members_decl(SymbolClass &cls)
  {
    for (int i = 0; i < cls.size; i += 16) {
      int member_size = min(16, cls.size - i);
      builder.ss << size_to_float_vec_type_str(member_size) << " _" << to_string(i / 16) << "; ";
    }
  }

  string union_ctor(SymbolClass &cls)
  {
    string members;
    for (int i = 0; i < cls.size; i += 16) {
      int member_size = min(16, cls.size - i);
      SymbolClass *type = table.root.lookup_class(size_to_float_vec_type_str(member_size));
      members += "r._" + to_string(i / 16) + "=" + zero_value(*type) + ";";
    }
    return members;
  }

  /* Default initialize. */
  string default_value(const SymbolVariable &var, const SymbolClass &parent)
  {
    if (var.default_value.is_valid()) {
      /* Default initialize. */
      return expr(var.default_value, parent).cast(false, var.type, var.default_value, *this).str;
    }
    /* Zero initialize. */
    return zero_value(var.type);
  }

  /* Zero initialize. */
  string zero_value(const SymbolClass &type)
  {
    if (type.identifier == "float") {
      return "0.0f";
    }
    if (type.identifier == "uint" || type.identifier == "uchar") {
      return "0u";
    }
    if (type.identifier == "int" || type.identifier == "char") {
      return "0";
    }
    if (type.identifier == "bool") {
      return "false";
    }
    if (type.is_builtin()) {
      return type.identifier + "(0)";
    }
    return type.identifier + "_ctor_()";
  }

  /* Return temp variable name for a given index. */
  static string get_temp_name(size_t index)
  {
    string name;
    /* Shift to 1-based for the bijective base-26 math. */
    size_t n = index + 1;
    while (n > 0) {
      n--; /* Map 0-25 to 'a'-'z'. */
      name += char('a' + (n % 26));
      n /= 26;
    }
    return name;
  }

  string class_default_constructor(ClassDecl decl, SymbolClass &cls)
  {
    const string &cls_id = cls.identifier;

    const string original_this_identifier = this_identifier;
    this_identifier = "r";

    string members;
    if (cls.is_union) {
      members = union_ctor(cls);
    }
    else {
      int class_id = 0;
      for (auto [_, cls] : cls.base_classes) {
        if (cls->size > 0) {
          members += "r._" + cls->identifier + "=" + cls->identifier + "_ctor_();";
        }
      }
      for (Node node : decl.body().children_range()) {
        switch (node.type()) {
          case NodeType::VarDecl: {
            VarDecl decl = node;
            if (!decl.type().is_static()) {
              for (Declarator d : decl.children_of_type<Declarator>()) {
                const SymbolVariable &var = cls.lookup_variable(table, d.identifier());
                if (var.is_static || var.bit_offset != 0) {
                  continue;
                }
                string access;
                string close;
                int dim = 0;
                Subscript sub = d.array().sub();
                while (sub.is_valid()) {
                  string len = var.capacity_value.is_valid() ?
                                   "SRT_CONSTANT_" + string(var.capacity_value.str()) :
                                   string(sub.expr().str());
                  string var = get_temp_name(dim++);
                  members += "for(int " + var + " =0;" + var + " < " + len + ";++" + var + ") {";
                  close += "}";
                  access += "[" + var + "]";
                  sub = sub.next();
                }
                members += "r." + var.original + access + "=" + default_value(var, cls) + ";";
                members += close;
              }
            }
            break;
          }
          case NodeType::ClassDecl: {
            ClassDecl decl = node;
            if (decl.is_anonymous() && !decl.is_enum()) {
              /* Anonymous class are instantiated as regular members. */
              jump_to(decl.front());
              string type_id = "a" + to_string(class_id);
              SymbolClass *type = cls.lookup_class(type_id);
              string member_id = type_id + "_";

              members += "r." + member_id + "=" + zero_value(*type) + ";";
            }
            ++class_id;
            break;
          }
          default:
            break;
        }
      }

      if (members.empty()) {
        /* Empty struct will have a padding int. */
        members += "r._pad=0;";
      }
    }

    this_identifier = original_this_identifier;

    return cls_id + " " + cls_id + "_ctor_() {" + cls_id + " r;" + members + "return r;}";
  }

  string union_data_access(const size_t member_offset,
                           const size_t member_size,
                           const size_t union_size)
  {
    string access = "_" + to_string(member_offset / 16);

    if (member_size == 12) {
      access += ".xyz";
    }
    else if (member_size == 8) {
      access += ((member_offset % 16) == 0) ? ".xy" : ".zw";
    }
    else if (member_size == 4) {
      switch (member_offset % 16) {
        case 0:
          /* Special case if last member is a scalar. */
          access += ((union_size - member_offset) == 4) ? "" : ".x";
          break;
        case 4:
          access += ".y";
          break;
        case 8:
          access += ".z";
          break;
        case 12:
          access += ".w";
          break;
      }
    }
    return access;
  }

  string member_from_float(const SymbolClass &member_type, const string &access)
  {
    /* Account for trivial types. */
    const string &type = member_type.identifier;

    if (type.starts_with("uint")) {
      return "floatBitsToUint(" + access + ")";
    }
    if (type.starts_with("int")) {
      return "floatBitsToInt(" + access + ")";
    }
    if (type == "bool32_t") {
      return access + " != 0";
    }
    return access;
  }

  string member_to_float(const SymbolClass &member_type, const string &access)
  {
    /* Account for trivial types. */
    const string &type = member_type.identifier;

    if (type.starts_with("uint")) {
      return "uintBitsToFloat(" + access + ")";
    }
    if (type.starts_with("int")) {
      return "intBitsToFloat(" + access + ")";
    }
    if (type == "bool32_t") {
      return "intBitsToFloat(int(" + access + "))";
    }
    return access;
  }

  string union_getter(SymbolClass &union_type, SymbolVariable &member)
  {
    const SymbolClass &member_type = member.type;
    string union_type_id = union_type.identifier;
    string fn_type_id = member_type.identifier;
    string fn_name = "_" + member.original;
    string fn_args = "(" + union_type_id + " this_)";
    string fn_body = "{\n";
    if (member_type.is_builtin()) {
      if (member.array_dimensions > 0) {
        error(member.loc.tok, Diag::UnionArrayUnsupported);
      }
      string access = "this_." +
                      union_data_access(member.offset, member_type.size, union_type.size);
      fn_body += "  return " + member_from_float(member.type, access) + ";\n";
    }
    else {
      /* Declare return variable of the same type as the accessed member. */
      fn_body += "  " + fn_type_id + " r;\n";
      for (const auto &var : member_type.get_all_members_flat().unwrap(this)) {
        string to_var = "r." + var.path;
        string access = "this_." +
                        union_data_access(var.absolute_offset, var.type->size, union_type.size);
        fn_body += "  " + to_var + " = " + member_from_float(*var.type, access) + ";\n";
      }
      fn_body += "  return r;\n";
    }
    fn_body += "}";
    return fn_type_id + " " + fn_name + fn_args + " " + fn_body;
  };

  string union_setter(SymbolClass &union_type, SymbolVariable &member)
  {
    const SymbolClass &member_type = member.type;
    string union_type_id = union_type.identifier;
    string member_type_id = member_type.identifier;
    string fn_name = "_" + member.original + "_set_";
    string fn_args = "(" + union_type_id + " &this_, " + member_type_id + " v)";
    string fn_body = "{\n";
    if (member_type.is_builtin()) {
      if (member.array_dimensions > 0) {
        error(member.loc.tok, Diag::UnionArrayUnsupported);
      }
      if (member_type.is_matrix()) {
        error(member.loc.tok, Diag::UnionMatrixUnsupported);
      }
      string to_var = "this_." +
                      union_data_access(member.offset, member_type.size, union_type.size);
      fn_body += "  " + to_var + " = " + member_to_float(member.type, "v") + ";\n";
    }
    else {
      for (const auto &var : member_type.get_all_members_flat().unwrap(this)) {
        if (var.type->is_matrix()) {
          error(member.loc.tok, Diag::UnionMatrixUnsupported);
        }
        string to_var = "this_." +
                        union_data_access(var.absolute_offset, var.type->size, union_type.size);
        string access = "v." + var.path;
        fn_body += "  " + to_var + " = " + member_to_float(*var.type, access) + ";\n";
      }
    }
    fn_body += "}";
    return "void " + fn_name + fn_args + " " + fn_body;
  };

  void func_forward_decl(FuncForwardDecl decl, SymbolScope &scope)
  {
    SymbolFunction &fn =
        scope.lookup_function(table, decl.identifier(), decl.arguments(), scope).unwrap(this);
    if (fn.is_error) {
      error(decl, Diag::UnknownFunction, decl.identifier().str());
      return;
    }

    func_forward_decl(fn);
  }

  template<typename DeclT>
  void func_forward_decl_impl(const SymbolFunction &fn,
                              DeclT decl,
                              bool do_mtl_guard,
                              bool do_jump_to)
  {
    if (fn.is_overridden() || fn.is_pure_virtual) {
      /* Virtual functions are not callable. No need to emit them. */
      return;
    }
    if (do_mtl_guard) {
      /* Prototypes are not needed with MSL wrapper class. */
      builder.ss << "\n#ifndef GPU_METAL\n";
    }
    if (do_jump_to) {
      jump_to(decl.front());
    }
    else {
      builder.curr = decl.front();
    }
    skip_node(decl.attributes());
    skip_node(decl.virtual_qualifier());
    skip_if(Static);
    id_type(decl.return_type(), fn);
    builder << fn.identifier + trivia(decl.identifier());
    func_arg_list(decl.arguments(), fn, false);
    skip_node(decl.virtual_specifier());
    skip_node(decl.pure_specifier());
    skip_node(decl.defaulted_body());
    skip_node(decl.deleted_body());
    builder << string(";\n");
    if (do_mtl_guard) {
      builder.ss << "#endif\n";
    }
  }

  void func_forward_decl(const SymbolFunction &fn,
                         bool do_mtl_guard = true,
                         bool do_jump_to = true)
  {
    if (fn.decl.is_valid()) {
      func_forward_decl_impl(fn, fn.decl, do_mtl_guard, do_jump_to);
    }
    else {
      func_forward_decl_impl(fn, fn.fwd, do_mtl_guard, do_jump_to);
    }
  }

  string condition(const SymbolScope *scope)
  {
    string str;
    for (const auto &[k, var] : scope->variables) {
      if (var.second->type.is_srt()) {
        if (var.second->type.srt_type == ResourceTableType::VERTEX_OUT) {
          str += " && defined(IFACE_INFO_" + var.second->type.identifier + "_t)";
        }
        else {
          str += " && defined(CREATE_INFO_" + var.second->type.identifier + ")";
        }
      }
    }
    return str.empty() ? str : str.substr(4);
  }

  string condition(const SymbolFunction *fn)
  {
    string str;
    /* Make functions writing to vertex outputs limited to the vertex shader. */
    for (int i = 0; i < fn->arg_types.size(); ++i) {
      if (fn->arg_types[i]->srt_type == ResourceTableType::VERTEX_OUT && !fn->arg_const[i]) {
        str += " && defined(GPU_VERTEX_SHADER)";
        break;
      }
    }
    /* Make functions writing to fragment outputs limited to the fragment shader. */
    for (int i = 0; i < fn->arg_types.size(); ++i) {
      if (fn->arg_types[i]->srt_type == ResourceTableType::FRAGMENT_OUT && !fn->arg_const[i]) {
        str += " && defined(GPU_FRAGMENT_SHADER)";
        break;
      }
    }

    if (fn->is_entry_point()) {
      str += " && defined(ENTRY_POINT_" + fn->identifier + ")";
      switch (fn->entry_point_type) {
        case SymbolFunction::EntryPointType::FRAG:
          str += " && defined(GPU_FRAGMENT_SHADER)";
          break;
        case SymbolFunction::EntryPointType::VERT:
          str += " && defined(GPU_VERTEX_SHADER)";
          break;
        case SymbolFunction::EntryPointType::COMP:
          str += " && defined(GPU_COMPUTE_SHADER)";
          break;
        case SymbolFunction::EntryPointType::NONE:
          break;
      }
    }
    else if (string scope_str = condition(static_cast<const SymbolScope *>(fn));
             !scope_str.empty())
    {
      str += " && " + scope_str;
    }

    return str.empty() ? str : str.substr(4);
  }

  void func_decl(FuncDecl decl,
                 SymbolScope &scope,
                 /* Resolved, templated function instance. */
                 SymbolFunction *inst_fn = nullptr)
  {
    LocalScope body = decl.body();

    if (inst_fn == nullptr) {
      inst_fn = &id_func_resolved_lookup(decl.identifier(), decl.arguments(), scope, scope);
    }

    if (inst_fn->is_inline) {
      /* Do not emit inline function. */
      return;
    }

    if (inst_fn->is_virtual && inst_fn->is_overridden()) {
      /* Virtual functions are not callable. No need to emit them. */
      return;
    }

    if (inst_fn->fn_type == SymbolFunction::MEMBER && decl.is_template()) {
      if (SymbolClass *cls = inst_fn->parent_class(); cls) {
        /* Leave a breadcrumb for a mutation pass which will move the following forward declaration
         * all the way up at the class declaration. This is needed to allow other member functions
         * to call the templated function. */
        builder.ss << "#pragma member_forward_decl " << inst_fn->parent_class()->identifier
                   << "\n";
        builder.ss << inst_fn->return_type->identifier << " " << inst_fn->identifier;
        builder.curr = decl.arguments().front();
        func_arg_list(decl.arguments(), *inst_fn, false);
        builder.ss << ";\n";
      }
      else {
        error(decl, Diag::CompilerErrorMemberFuncNoClass);
      }
    }

    string cond = condition(inst_fn);
    if (!cond.empty()) {
      builder.ss << string("#if ") + cond + "\n";
    }

    jump_to(decl.front());
    skip_node(decl.attributes());
    skip_node(decl.virtual_qualifier());
    skip_if(Static);
    /* Note that we match the id type from inside the function scope in order to match template
     * argument aliases.  */
    id_type(decl.return_type(), *inst_fn);

    builder.curr = decl.identifier().back();
    builder << inst_fn->identifier + trivia(decl.identifier());

    if (inst_fn->is_entry_point()) {
      builder.curr = decl.arguments().back();
      builder << string("()\n");
    }
    else {
      func_arg_list(decl.arguments(), *inst_fn);
    }
    skip_node(decl.virtual_specifier());
    skip_node(decl.pure_specifier());
    skip_node(decl.defaulted_body());
    skip_node(decl.deleted_body());

    local_scope(body, *inst_fn);

    if (!cond.empty()) {
      builder.ss << string("#endif\n");
    }

    if (inst_fn->is_entry_point()) {
      entry_point_arg_list_metadata(decl, *inst_fn);
    }
  }

  pair<SymbolFunction *, FuncCall> get_inlined_function(Expr expr, const SymbolScope &scope)
  {
    FuncCall call(expr.child_first());
    if (!call.is_valid()) {
      return {nullptr, {}};
    }
    if (!expr.has_single_child() || expr.parent().parent().type() == NodeType::Condition) {
      return {nullptr, {}};
    }

    SymbolFunction &fn = id_func_resolved_lookup(
        call.identifier(), call.parameters(), scope, scope);
    if (!fn.is_inline) {
      return {nullptr, {}};
    }

    /* A qualified call like `A::f()` is not virtual, and inlining emits the body of `A::f`. */
    const bool is_qualified = call.identifier().has_namespace();
    if (fn.is_virtual && ((fn.is_overridden() && !is_qualified) || fn.is_pure_virtual)) {
      error(call, Diag::InvalidVirtualFunctionCall, fn.original);
    }
    else if (!fn.decl.is_valid()) {
      error(call, Diag::InliningNoDefinition, fn.original);
    }

    /* There is no body to inline. Errors are only reported after code generation finished. */
    if (!fn.decl.is_valid()) {
      return {nullptr, {}};
    }
    return {&fn, call};
  }

  vector<SymbolFunction *> inlining_stack;
  /* Expression for the object of the member function being emitted. Differs from `this_` when
   * inlining the method of a base class. */
  string this_identifier = "this_";
  /* Number of member accesses and method calls on the implicit object.
   * Never reset to 0. Save and compare with previous state to check for implicit usage. */
  int implicit_this_uses = 0;
  /* True while emitting the body of an inlined function wrapped in a `do {} while(false)` loop.
   * Return statements emit a `break` to exit the loop when set (see 'inline_function'). */
  bool inlined_wrapper_loop = false;

  /* A return is conditional if nested in control flow within the function body. Only those need
   * the wrapper loop as a `break` target. */
  static bool return_is_conditional(ReturnStmt stmt, LocalScope body)
  {
    for (Node node = stmt.parent(); node.is_valid() && node.id != body.id; node = node.parent()) {
      switch (node.type()) {
        case NodeType::IfStmt:
        case NodeType::ElseIfStmt:
        case NodeType::ElseStmt:
        case NodeType::SwitchStmt:
        case NodeType::ForLoop:
        case NodeType::WhileLoop:
        case NodeType::DoWhileLoop:
          return true;
        default:
          break;
      }
    }
    return false;
  }

  string inline_function(SymbolFunction *fn, FuncCall call, const SymbolScope &scope)
  {
    string uuid = to_string(call.front().index_);
    string ret_val = "_r" + uuid;

    if (std::ranges::find(inlining_stack, fn) != inlining_stack.end()) {
      error(call, Diag::InliningRecursive);
      return "";
    }

    inlining_stack.push_back(fn);
    NOTE(call, Diag::NoteInInliningOf, fn->original);

    jump_to(fn->decl.front());

    /* Communicate the name of the return variable to the return statements. */
    if (auto it = fn->variables.find(SymbolFunction::inline_fn_ret_id); it != fn->variables.end())
    {
      SymbolVariable *var = it->second.second;
      var->identifier = ret_val;
      /* Create return variable if any. */
      builder.ss << fn->return_type->identifier << " " << ret_val << ";\n";
    }

    /* IMPORTANT: The `do {} while(false)` wrapper loop is only needed as a `break` target for
     * conditional return statements. A top level unconditional return is always the last
     * executed statement, so it only needs to assign the return variable. Emitting the loop for
     * any return statement can increase compile time drastically (see #166511). */
    bool has_conditional_return_stmt = false;
    for (ReturnStmt stmt : fn->decl.descendants_of_type<ReturnStmt>()) {
      if (return_is_conditional(stmt, fn->decl.body())) {
        has_conditional_return_stmt = true;
        break;
      }
    }
    /* The return statements check this flag to know whether they need to emit a `break`. */
    const bool previous_wrapper_loop = inlined_wrapper_loop;
    inlined_wrapper_loop = has_conditional_return_stmt;

    /* Create local scope. */

    if (has_conditional_return_stmt) {
      builder.ss << "do ";
    }
    builder.ss << "{\n";
    jump_to(fn->decl.front());

    /* Declare argument copies. */
    int arg_i = 0;
    Expr param = call.parameters().child_first();
    vector<pair<SymbolVariable *, string>> original_identifiers;
    for (FuncArg arg : fn->decl.arguments().children_range()) {
      SymbolVariable &var = fn->lookup_variable(table, arg.identifier());

      if (!param.is_valid() && (arg.is_reference() || !fn->arg_defaults[arg_i].is_valid())) {
        error(call, Diag::MissingParameterForCall, var.identifier);
        continue;
      }

      original_identifiers.emplace_back(&var, var.identifier);

      if (arg.is_reference() || var.type.is_opaque) {
        /* Check if reference has no side effect. */
        table.expr_type_analysis(scope, param.child_first(), true).unwrap(this);
        var.identifier = expr(param, scope).str;
      }
      else {
        /* Make parameter name unique to avoid shadowing. */
        string id = "_" + string(arg.identifier().str()) + uuid;
        /* Change the mangled name of the argument. */
        var.identifier = id;

        Expr init_expr = param.is_valid() ? param : fn->arg_defaults[arg_i];
        builder.ss << fn->arg_types[arg_i]->identifier << " " << id;
        builder.ss << " = " << expr(init_expr, scope).str << "; ";
      }
      param = param.next();
      ++arg_i;
    }
    builder.ss << "\n";

    /* Access members of a base class method through the base class member. */
    const string original_this_identifier = this_identifier;
    const SymbolFunction *caller_fn = scope.parent_function();
    const bool preceded_by_dot = call.prev().back() == '.' ||
                                 call.prev().type() == NodeType::OpDeref;
    if (fn->fn_type == SymbolFunction::MEMBER && !preceded_by_dot && caller_fn &&
        caller_fn->fn_type == SymbolFunction::MEMBER)
    {
      this_identifier = this_identifier_override(
          caller_fn->parent_class(), fn->parent_class(), this_identifier);

      if (auto it = fn->variables.find("this_"); it != fn->variables.end()) {
        SymbolVariable *var = it->second.second;
        original_identifiers.emplace_back(var, var->identifier);
        var->identifier = this_identifier;
      }
    }

    local_scope(fn->decl.body(), *fn);

    this_identifier = original_this_identifier;
    inlined_wrapper_loop = previous_wrapper_loop;

    /* Close the local scope. */
    if (has_conditional_return_stmt) {
      builder.ss << "} while (false);\n";
    }
    else {
      builder.ss << "}\n";
    }

    inlining_stack.pop_back();

    /* Restore argument identifiers. */
    for (auto &[var, identifier] : original_identifiers) {
      var->identifier = identifier;
    }

    return ret_val;
  }

  void entry_point_arg_list_metadata(FuncDecl decl, SymbolFunction &fn)
  {
    /* For now, just emit good old create info macros. */
    string create_info_decl;

    for (Attr attr : decl.attributes().children_of_type<Attr>()) {
      string_view id = attr.identifier().str();
      if (id == "clip_control") {
        create_info_decl += "BUILTINS(BuiltinBits::CLIP_CONTROL)\n";
      }
      else if (id == "texture_atomic") {
        create_info_decl += "BUILTINS(BuiltinBits::TEXTURE_ATOMIC)\n";
      }
      else if (id == "early_fragment_tests") {
        create_info_decl += "EARLY_FRAGMENT_TEST(true)\n";
      }
      else if (id == "local_size") {
        create_info_decl += "LOCAL_GROUP_SIZE" + string(attr.parameters().str()) + "\n";
      }
      else if (id == "metal_max_total_threads_per_threadgroup") {
        create_info_decl += "MTL_MAX_TOTAL_THREADS_PER_THREADGROUP" +
                            string(attr.parameters().str()) + "\n";
      }
      else if (id == "no_fast_math") {
        create_info_decl += "NO_FAST_MATH()\n";
      }
    }

    for (FuncArg arg : decl.arguments().children_of_type<FuncArg>()) {
      auto attr = resource_type_from_attributes(arg.attributes()).unwrap(this);

      const SymbolVariable &var = fn.lookup_variable(table, arg.identifier());

      const string &resolved_type = var.type.identifier;

      switch (attr.res_type) {
        case ResourceType::VERTEX_ID:
        case ResourceType::INSTANCE_ID:
        case ResourceType::POINT_SIZE:
        case ResourceType::CLIP_DISTANCES:
        case ResourceType::LAYER:
        case ResourceType::VIEWPORT_INDEX:
        case ResourceType::FRAG_COORD:
        case ResourceType::POINT_COORD:
        case ResourceType::FRONT_FACING:
        case ResourceType::GLOBAL_INVOCATION_ID:
        case ResourceType::LOCAL_INVOCATION_ID:
        case ResourceType::LOCAL_INVOCATION_INDEX:
        case ResourceType::WORK_GROUP_ID:
        case ResourceType::BASE_INSTANCE:
        case ResourceType::NUM_WORK_GROUP:
        case ResourceType::INSTANCE_INDEX:
        case ResourceType::STENCIL_REF: {
          string res_condition_lambda = parse_condition_as_lambda(fn, arg.attributes());
          create_info_decl += ".builtins(BuiltinBits::" + to_str(attr.res_type) +
                              res_condition_lambda + ")\n";
          break;
        }
        case ResourceType::BARY_COORD: {
          string res_condition_lambda = parse_condition_as_lambda(fn, arg.attributes());
          create_info_decl += ".builtins(BuiltinBits::BARYCENTRIC_COORD" + res_condition_lambda +
                              ")\n";
          break;
        }
        case ResourceType::FRAG_DEPTH:
          for (Attr attr : arg.attributes().children_of_type<Attr>()) {
            string_view id = attr.identifier().str();
            if (id == "frag_depth") {
              create_info_decl += "DEPTH_WRITE(DepthWrite::" +
                                  to_uppercase(string(attr.parameters().splat_1().arg1.str())) +
                                  ")\n";
            }
          }
          break;
        case ResourceType::RESOURCE_TABLE: {
          string res_condition_lambda = parse_condition_as_lambda(fn, arg.attributes());
          if (res_condition_lambda.empty()) {
            create_info_decl += "ADDITIONAL_INFO(" + resolved_type + ")\n";
          }
          else {
            create_info_decl += ".additional_info_with_condition(\"" + resolved_type + "\"" +
                                res_condition_lambda + ")\n";
          }
          break;
        }
        case ResourceType::SUBPASS_IN:
        case ResourceType::OUT:
        case ResourceType::IN:
          if (var.type.srt_type == ResourceTableType::VERTEX_OUT) {
            string res_condition_lambda = parse_condition_as_lambda(fn, arg.attributes());
            if (res_condition_lambda.empty()) {
              create_info_decl += ".vertex_out(" + resolved_type + "_t)\n";
            }
            else {
              create_info_decl += ".vertex_out(" + resolved_type + "_t" + res_condition_lambda +
                                  ")\n";
            }
          }
          else {
            string res_condition_lambda = parse_condition_as_lambda(fn, arg.attributes());
            if (res_condition_lambda.empty()) {
              create_info_decl += "ADDITIONAL_INFO(" + resolved_type + ")\n";
            }
            else {
              create_info_decl += ".additional_info_with_condition(\"" + resolved_type + "\"" +
                                  res_condition_lambda + ")\n";
            }
          }
          break;
        case ResourceType::POSITION:
        case ResourceType::LEGACY_INFO:
        case ResourceType::LEGACY_IFACE:
        case ResourceType::COMPILATION_CONST:
        case ResourceType::SPECIALIZATION_CONST:
        case ResourceType::PUSH_CONST:
        case ResourceType::SAMPLER:
        case ResourceType::IMAGE:
        case ResourceType::UNIFORM_BUF:
        case ResourceType::STORAGE_BUF:
        case ResourceType::ACCELERATION_STRUCTURE:
        case ResourceType::SHARED:
        case ResourceType::VERT_ATTR_IN:
        case ResourceType::VERT_ATTR_OUT:
        case ResourceType::FRAG_IN:
        case ResourceType::FRAG_OUT:
        case ResourceType::CLIP_CONTROL:
        case ResourceType::CONDITION:
        case ResourceType::CAPACITY:
        case ResourceType::FREQUENCY:
        case ResourceType::DUAL_SOURCE_INDEX:
        case ResourceType::RASTER_ORDER_GROUP:
        case ResourceType::NONE:
          break;
      }
    }

    if (create_info_decl.empty()) {
      create_info_decl += "DEFINE(\"EMPTY_CREATE_INFO\")\n";
    }

    create_info_decl = "GPU_SHADER_CREATE_INFO(" + fn.identifier + "_infos_)\n" +
                       create_info_decl + "GPU_SHADER_CREATE_END()\n";
    metadata.create_infos_declarations.emplace_back(create_info_decl);
  }

  void func_arg_list(FuncArgList list, const SymbolFunction &fn, bool with_trivia = true)
  {
    builder.curr = list.front();
    match_if('(');

    /* Check the symbol and not the declaration, out-of-class definitions are not marked static. */
    if (fn.fn_type == SymbolFunction::MEMBER) {
      const SymbolClass *cls = fn.parent_class();

      if (fn.is_const) {
        builder.ss << "const ";
      }

      builder.ss << cls->identifier;

      if (cls->size == 0 || cls->is_srt()) {
        /* WORKAROUND: Do not pass empty structure by reference otherwise we get a compilation
         * error on metal we cannot bind to a temporary when the caller is just calling a
         * constructor as the parameter. */
        builder.ss << " this_";
      }
      else {
        builder.ss << " &this_";
      }

      if (!list.is_empty()) {
        builder.ss << ", ";
      }
      builder.curr = list.front().next();
    }

    if (builder.curr != ')') {
      for (FuncArg arg : list.children_of_type<FuncArg>()) {
        skip_node(arg.attributes());
        const SymbolClass &type = id_type(arg.type(), fn);

        Declarator decl = arg.declarator();
        declarator(type, decl, fn, true);
        match_if(',');
      }
    }

    if (with_trivia) {
      match_if(')');
      skip_if(TokenType::Const);
    }
    else {
      builder << string(")");
      if (builder.curr == TokenType::Const) {
        builder.curr.next();
      }
    }
  }

  void template_inst(TemplateInst temp_decl, SymbolScope &scope)
  {
    if (temp_decl.is_class()) {
      ClassDecl decl = temp_decl.decl();
      auto &base_cls = scope.lookup_class_base(table, decl.identifier());
      /* Instantiation should have been checked already. */
      auto [temp_cls, full_id, _] = base_cls.template_data->lookup_inst(
          temp_decl.parameters(), scope, table);
      NOTE(decl.identifier(), Diag::NoteInstantiationClassTemplateRequested, full_id);
      Node decl_tmp = base_cls.template_data->decl.decl();
      class_decl(decl_tmp, scope, 0, temp_cls);
    }
    else {
      FuncForwardDecl decl = temp_decl.decl();
      auto &base_fn = scope.lookup_function_base(table, decl.identifier());
      /* Instantiation should have been checked already. */
      auto [temp_fn, full_id, _] = base_fn.template_data->lookup_inst(
          temp_decl.parameters(), scope, table);
      NOTE(decl.identifier(), Diag::NoteInstantiationFuncTemplateRequested, full_id);
      Node decl_tmp = base_fn.template_data->decl.decl();
      func_decl(decl_tmp, *temp_fn->parent, temp_fn);
    }
  }

  void template_spec(TemplateSpec temp_spec, SymbolScope &scope)
  {
    if (temp_spec.is_class()) {
      ClassDecl decl = temp_spec.decl();
      auto &base_cls = scope.lookup_class_base(table, decl.identifier());
      /* Instantiation should have been checked already. */
      auto [temp_cls, full_id, _] = base_cls.template_data->lookup_inst(
          temp_spec.parameters(), scope, table);
      NOTE(decl.identifier(), Diag::NoteInstantiationClassTemplateRequested, full_id);
      class_decl(decl, scope, 0, temp_cls);
    }
    else {
      FuncDecl decl = temp_spec.decl();
      auto &base_fn = scope.lookup_function_base(table, decl.identifier());
      /* Instantiation should have been checked already. */
      auto [temp_fn, full_id, _] = base_fn.template_data->lookup_inst(
          temp_spec.parameters(), scope, table);
      NOTE(decl.identifier(), Diag::NoteInstantiationFuncTemplateRequested, full_id);
      func_decl(decl, *temp_fn->parent, temp_fn);
    }
  }

  /* Match if/else if/else statements */
  void if_statement(Node decl,
                    SymbolScope &parent_scope,
                    int &local_scope_id,
                    bool preceded_by_true_if_constexpr = false,
                    bool preceded_by_regular_if = false)
  {
    SymbolScope *scope = parent_scope.child_scope(local_scope_id++);
    if (scope == nullptr) {
      error(decl, Diag::CompilerErrorChildScopeNotFound);
      return;
    }

    jump_to(decl.front());

    Condition cond(decl.child_first());

    bool is_constexpr = cond.is_valid() && cond.front().prev() == TokenType::Constexpr;

    bool constexpr_value = true;
    if (cond.is_valid()) {
      LocalStmt stmt = cond.child_first();
      auto result = table.expr_type_analysis(*scope, stmt.expr().child_first()).unwrap(this);

      if (is_constexpr && !result.is_constexpr()) {
        /* Report error if expression couldn't be evaluated. */
        error(stmt, Diag::ConstexprIfConditionNotConstexpr);
      }
      else if (result.is_constexpr()) {
        /* Expression was evaluated successfully. Treat the statement as constexpr. */
        is_constexpr = true;
      }

      if (result.is_constexpr()) {
        constexpr_value = result.value.comp_as<int>(0) != 0;
      }

      if (cond.attributes().contains_attr("static_branch")) {
        error(decl, Diag::StaticBranchMissingPrevious);
      }
    }

    /* Generate a 'else' statement only if there is a non-constexpr if above in the chain,
     * and if no 'if constexpr' evaluated to true above in the chain,
     * and if not a 'if constexpr' itself. */
    if (preceded_by_regular_if && !preceded_by_true_if_constexpr &&
        (!is_constexpr || constexpr_value == true))
    {
      match_if(Else);
    }
    else {
      skip_if(Else);
    }

    /* Generate a if statement only if this is not a 'if constexpr',
     * and if no 'if constexpr' evaluated to true above in the chain. */
    if (!is_constexpr && !preceded_by_true_if_constexpr) {
      match_if(If);
      skip_if(TokenType::Constexpr);
      if (cond.is_valid()) {
        condition(cond, *scope, false, true);
      }
    }
    else {
      skip_if(If);
      skip_if(TokenType::Constexpr);
      skip_node(cond);
    }

    LocalScope body = decl.child_last(NodeType::LocalScope);

    if (!preceded_by_true_if_constexpr && (!is_constexpr || constexpr_value == true)) {
      local_scope(body, *scope);
    }

    /* Process preprocessor directive that can be added between if statements. */
    Node node = body.next();
    while (node.type() == NodeType::Preprocessor) {
      builder << node;
      node = node.next();
    }

    Node next = decl.next();
    if (next.type() == NodeType::ElseIfStmt || next.type() == NodeType::ElseStmt) {
      if_statement(next,
                   parent_scope,
                   local_scope_id,
                   preceded_by_true_if_constexpr || (is_constexpr && constexpr_value == true),
                   preceded_by_regular_if || !is_constexpr);
    }
    else {
      jump_to(next.front());
    }
  }

  struct StaticConditionStack {
   public:
    struct SubCondition {
      ast::Node front, back;
      const SymbolScope *scope;

      string_view str()
      {
        return front.p->substr(front.front(), back.back());
      }
    };

   private:
    vector<pair<ast::Expr, const SymbolScope *>> pos_conditions;
    vector<pair<ast::Expr, const SymbolScope *>> neg_conditions;

   public:
    void push_positive_condition(ast::Condition cond, SymbolScope *scope)
    {
      /* Note: Assumes If statements have only one LocalStmt. */
      pos_conditions.emplace_back(cond.child_first().child_first(), scope);
    }
    void pop_positive_condition()
    {
      pos_conditions.pop_back();
    }

    void push_negative_condition(ast::Condition cond, SymbolScope *scope)
    {
      /* Note: Assumes If statements have only one LocalStmt. */
      neg_conditions.emplace_back(cond.child_first().child_first(), scope);
    }
    void pop_negative_condition()
    {
      neg_conditions.pop_back();
    }

    /* Checks if all conditions inside `expr` are already checked inside the active static
     * conditions in the stack. */
    vector<SubCondition> check_condition(const CodegenContext &ctx,
                                         ast::Expr expr,
                                         const SymbolScope &expr_scope)
    {
      /* Note that an exact implementation would require a SAT Solver since this is a NP-complete
       * problem (see https://en.wikipedia.org/wiki/Boolean_satisfiability_problem)
       *
       * Since most of the conditions are simple we consider a series of non-nested expression
       * ANDed together and check for matching token strings for each sub expression.
       * This is enough for detecting 99% of the logic issues. */

      /* Split the expression to check into subexpressions to test individually. */
      vector<SubCondition> expr_split = split_expr(expr, &expr_scope, LogicalAnd);

      for (auto [cond, cond_scope] : pos_conditions) {
        remove_included_expr(ctx, expr_split, split_expr(cond, cond_scope, LogicalAnd), false);
      }
      for (auto [cond, cond_scope] : neg_conditions) {
        /* Because of DeMorgan's law: `!(A || B) <=> !A && !B`
         * Split the condition on LogicalOr and negate each expression.  */
        remove_included_expr(ctx, expr_split, split_expr(cond, cond_scope, LogicalOr), true);
      }

      return expr_split;
    }

   private:
    vector<SubCondition> split_expr(ast::Expr &expr_split,
                                    const SymbolScope *scope,
                                    const TokenType split_token)
    {
      vector<SubCondition> split;

      ast::Node front = expr_split.child_first();
      ast::Node back = front;

      while (back.next().is_valid()) {
        back = back.next();
        if (back.front() == split_token) {
          split.emplace_back(front, back.prev(), scope);
          /* Advance past the operator. */
          front = back.next();
          back = front;
        }
      }
      if (front.is_valid()) {
        split.emplace_back(front, back, scope);
      }
      return split;
    }

    void remove_included_expr(const CodegenContext &ctx,
                              vector<SubCondition> &expr_split,
                              const vector<SubCondition> &cond_split,
                              bool negative_cond)
    {
      std::erase_if(expr_split, [&](const SubCondition &expr) {
        return std::ranges::any_of(cond_split, [&](const SubCondition &cond) {
          return check_expression_inclusion(ctx, expr, cond, negative_cond);
        });
      });
    }

    /* Check if `expr` is logically included inside `cond`.
     *`expr` is the condition declared on a resource.
     *`cond` is the condition inside the code accessing the resource.
     *
     * If `negative_cond` is true, checks if `expr` is starting with a negation and compare the
     * rest of expression. This have the same effect as negating the condition.
     *
     * NOTE: This function doesn't aim to be a full inclusion check (NP-complete problem), but it
     * should be at least conservative.  */
    bool check_expression_inclusion(const CodegenContext &ctx,
                                    SubCondition expr,
                                    SubCondition cond,
                                    bool negative_cond)
    {
      /* Check if both expressions are equivalent. */
      ast::Node node_expr = expr.front;
      ast::Node node_cond = cond.front;
      if (negative_cond) {
        if (node_expr.front() == '!' && node_expr.front().str().length() == 1) {
          node_expr = node_expr.next();
        }
        else {
          return false;
        }
      }
      bool match = true;
      while (match) {
        switch (node_expr.type()) {
          case NodeType::LocalVar: {
            if (node_cond.type() != NodeType::LocalVar) {
              /* Invalid condition expression. */
              match = false;
              break;
            }
            const SymbolScope *cond_scope = cond.scope;
            /* Go to the last token of an accessor and check the last token. */
            /* Don't do that for node_expr since it is not supposed to contain member access. */
            while (node_cond.next().front() == '.') {
              const SymbolVariable &var_cond = cond_scope->lookup_variable(
                  ctx.table, LocalVar(node_cond).identifier());
              cond_scope = &var_cond.type;
              node_cond = node_cond.next().next();
            }
            const SymbolVariable &var_cond = ctx.lookup_condition_constant(*cond_scope, node_cond);
            const SymbolVariable &var_expr = ctx.lookup_condition_constant(*expr.scope, node_expr);
            /* Check if referencing the exact same constant. */
            match &= !var_cond.is_error && !var_expr.is_error && &var_cond == &var_expr;
          } break;
          case NodeType::Op:
          case NodeType::NumConst:
            /* Textual comparison. */
            match &= node_expr.str() == node_cond.str();
            break;
          default:
            // error(node_expr, Diag::InvalidOp);
            match = false;
            break;
        }

        bool end_of_cond = node_cond.front() == cond.back.front();
        bool end_of_expr = node_expr.front() == expr.back.front();

        if (end_of_cond || end_of_expr) {
          /* Only valid match if both are terminated. */
          match &= end_of_cond && end_of_expr;
          break;
        }

        node_expr = node_expr.next();
        node_cond = node_cond.next();

        match = (node_expr.type() == node_cond.type());
      }
      return match;
    }
  } static_condition_stack;

  void check_condition(ast::IdQualified id, ast::Expr expr, const SymbolScope &scope)
  {
    /* Split the expression to check into subexpressions to test individually. */
    vector<StaticConditionStack::SubCondition> expr_split = static_condition_stack.check_condition(
        *this, expr, scope);

    if (!expr_split.empty()) {
      NOTE(expr, Diag::ConditionAttributeDeclaredHere, "");
      error(id, Diag::ConditionAttributeNotChecked, id.str());
    }
  }

  void static_if_statement(Node decl,
                           SymbolScope &parent_scope,
                           int &local_scope_id,
                           bool first = true)
  {
    SymbolScope *scope = parent_scope.child_scope(local_scope_id++);
    if (scope == nullptr) {
      error(decl, Diag::CompilerErrorChildScopeNotFound);
      return;
    }

    Condition cond(decl.child_first());

    if (cond.is_valid()) {
      if (!cond.attributes().contains_attr("static_branch")) {
        error(decl, Diag::StaticBranchRequiredByPrevious);
      }
      if (cond.front().prev() == TokenType::Constexpr) {
        error(decl, Diag::StaticBranchConstexprIfNotAllowed);
      }
      LocalStmt stmt(cond.child_first());
      int unused_count = 0;
      /* Checks that condition is made of compilation constants or constexpr. */
      auto cond_str = table
                          .expr_to_string(
                              parent_scope, stmt.expr().child_first(), unused_count, true)
                          .unwrap(this);
      builder.ss << (first ? "#if " : "#elif ") + cond_str + "\n";

      static_condition_stack.push_positive_condition(cond, &parent_scope);
    }
    else {
      builder.ss << "#else\n";
    }

    skip_if(If);
    skip_if(TokenType::Constexpr);
    skip_node(cond);

    LocalScope body = decl.child_last(NodeType::LocalScope);
    jump_to(body.front());

    local_scope(body, *scope);

    if (cond.is_valid()) {
      /* Convert the active condition into an inactive one (negated). */
      static_condition_stack.pop_positive_condition();
      static_condition_stack.push_negative_condition(cond, &parent_scope);
    }

    /* Process preprocessor directive that can be added between if statements. */
    Node node = body.next();
    while (node.type() == NodeType::Preprocessor) {
      builder << node;
      node = node.next();
    }

    jump_to(body.back().next());

    Node next = decl.next();
    if (next.type() == NodeType::ElseIfStmt || next.type() == NodeType::ElseStmt) {
      static_if_statement(next, parent_scope, local_scope_id, false);
    }
    else {
      /* Pretty align. */
      builder.ss << string(decl.front().char_number(), ' ') + "#endif\n";
      jump_to(next.front());
    }

    if (cond.is_valid()) {
      /* Remove the negated condition. */
      static_condition_stack.pop_negative_condition();
    }
  }

  void condition(Condition cond, SymbolScope &scope, bool is_for_loop, bool do_implicit_conversion)
  {
    match_if('(');
    for (Node child : cond.children_range()) {
      if (child.type() == NodeType::VarDecl) {
        var_decl(child, scope, false);
      }
      else if (child.type() == NodeType::LocalStmt) {
        local_statement(child, scope);

        /* In for loops, only the center statement is a condition. */
        if (do_implicit_conversion &&
            (!is_for_loop || (child.prev().is_valid() && child.next().is_valid())))
        {
          Node start = LocalStmt(child).expr().child_first();
          const SymbolClass &type = *table.expr_type_analysis(scope, start).unwrap(this).type;
          if (&type == table.int_cls) {
            builder.ss << "!=0";
          }
          else if (&type == table.uint_cls) {
            builder.ss << "!=0u";
          }
          else if (&type != table.bool_cls && &type != table.bool32_t_cls) {
            error(child, Diag::TypeNotConvertibleToBool, type.original);
          }
        }
      }
      else {
        /* TODO: structured bindings. */
        assert(0);
      }
      match_if(';');
    }
    match_if(')');
    skip_node(AttrList(cond.next()));
  }

  CodegenResult expr(Expr node, const SymbolScope &scope)
  {
    assert(node.is_valid());
    return CodegenExpressionParser(*this, scope, node.child_first()).eval();
  }

  /* Return true if declaration was issued. */
  bool var_decl(VarDecl decl, SymbolScope &scope, bool jump = true, bool skip_value = false)
  {
    auto attr = resource_type_from_attributes(decl.attributes()).unwrap(this);

    if (attr.res_type != ResourceType::NONE) {
      /* Resources are defined in global space at runtime. */
      skip_node(decl);
      return false;
    }

    if (scope.as_class() == nullptr && decl.is_reference()) {
      /* Local references are simply pasted. */
      skip_node(decl);
      return false;
    }

    if (decl.has_single_declarator()) {
      Declarator d = decl.child_first(NodeType::Declarator);
      const SymbolVariable &var = scope.lookup_variable(table, d.identifier());
      if (var.is_bitfield && var.bit_offset != 0) {
        /* Only declare the first member of each field. */
        skip_node(decl);
        return false;
      }
    }

    if (jump) {
      jump_to(decl.front());
    }

    skip_node(decl.attributes());

    const SymbolClass *cls = nullptr;
    if (decl.type().identifier().str() == "auto") {
      Declarator d = decl.child_first(NodeType::Declarator);
      cls = &table.resolve_auto_type(scope, d).unwrap(this);
      builder << cls->identifier + trivia(decl.type().identifier());
    }
    else {
      /* Initialization from an inlined function emits an assignment after the declaration, which
       * cannot write to a 'const' variable. Mutate the variable to a mutable one by dropping the
       * keyword. Single declarators only, to match the check in 'assignment'. */
      bool const_to_mutable = false;
      if (!skip_value && decl.has_single_declarator() && decl.type().is_const() &&
          !decl.type().is_constexpr())
      {
        Declarator d = decl.child_first(NodeType::Declarator);
        AssignStmt init = d.initial_value();
        const_to_mutable = init.is_valid() &&
                           get_inlined_function(init.expr(), scope).first != nullptr;
      }
      cls = &id_type(decl.type(), scope, const_to_mutable);
    }

    for (Declarator d : decl.children_of_type<Declarator>()) {
      declarator(*cls, d, scope, skip_value);
      match_if(',');
    }
    match_if(';');
    return true;
  }

  const SymbolClass &id_type(IdType type, const SymbolScope &scope, bool const_to_mutable = false)
  {
    match_if(Static);
    match_if(TokenType::Constexpr);
    if (const_to_mutable) {
      skip_if(TokenType::Const);
    }
    else {
      match_if(TokenType::Const);
    }
    skip_if(Struct, Class, Enum);
    if (type.is_decltype()) {
      ast::Expr expr = type.decltype_expr();
      const auto &cls = *table.expr_type_analysis(scope, expr.child_first()).unwrap(this).type;
      if (cls.is_error) {
        error(type, Diag::UnknownTypeNameWithArg, type.str());
      }
      builder.curr = type.back();
      builder << cls.identifier + trivia(type);
      return cls;
    }
    return id_type_resolved(type.identifier(), scope);
  }

  void array_decl(const SymbolVariable &var,
                  ArrayDecl array,
                  Declarator decl,
                  const SymbolScope &scope)
  {
    if (!array.is_valid()) {
      return;
    }

    if (array.dimensions() == 1) {
      if (array.sub().is_empty()) {
        AssignStmt stmt = decl.initial_value();
        InitializerList list = stmt.initializer_list();
        if (!list.is_valid()) {
          error(decl, Diag::ArrayNeedsSizeOrInitializer);
        }
        int size = list.child_count();
        builder << builder.curr;
        builder.ss << to_string(size);
        builder << builder.curr;
        if (size == 0) {
          error(decl, Diag::ArraySizeMustBeGreaterThanZero);
        }
        if (var.capacity_value.is_valid()) {
          error(decl, Diag::CapacityArrayImplicitSize);
        }
        return;
      }
      if (var.capacity_value.is_valid()) {
        builder << builder.curr;
        builder << "SRT_CONSTANT_" + string(var.capacity_value.str());
        /* Replace the whole expression. */
        builder.curr = array.sub().back();
        builder << array.sub().back();
        return;
      }
    }

    for (Subscript sub : array.children_of_type<Subscript>()) {
      if (sub.is_empty()) {
        error(decl, Diag::ArrayMultidimensionalImplicitSize);
        continue;
      }

      auto [result, err] = table.expr_type_analysis(scope, sub.expr().child_first());
      /* Note: Do not report error. The size might be defined by compilation constant. */
      if (!err && result.is_constexpr()) {
        int size = result.value.comp_as<int>(0);
        if (size <= 0) {
          error(decl, Diag::ArraySizeMustBeGreaterThanZero);
        }
        else {
          builder.curr = sub.back();
          builder << "[" + to_string(size) + "]" + trivia(sub);
        }
      }
      else {
        builder << sub;
      }
    }
  }

  void declarator(const SymbolClass &type,
                  Declarator decl,
                  const SymbolScope &scope,
                  bool skip_value = false)
  {
    IdQualified id = decl.identifier();
    ArrayDecl array = decl.array();

    SymbolVariable *var = id.is_valid() ? &scope.lookup_variable(table, id) : nullptr;

    if (var == nullptr || var->is_error) {
      error(id, Diag::UnknownVariable, string(id.str()));
      return;
    }

    if (var->is_bitfield && var->bit_offset != 0) {
      /* Single declarators are skipped by #var_decl. Reaching this point means the declarator is
       * part of a sequence, where omitting it would create invalid codegen. */
      error(decl, Diag::BitFieldNotSingleDeclarator);
    }

    const bool par = match_if('(');

    /* Lookup the type from the declaration as var might be ERROR_SYMBOL for forward declared
     * functions (because of name mismatch). */
    if (type.size == 0 || type.is_srt()) {
      /* WORKAROUND: Do not pass empty struct by reference because it causes issue on metal when
       * the caller is just calling the constructor in place. */
      skip_if('&');
    }
    else {
      match_if('&');
    }

    id_var_decl_resolved(id, scope);

    if (par) {
      match_if(')');
    }

    array_decl(*var, array, decl, scope);

    skip_node(decl.bitfield());

    if (!var->is_error && var->is_constexpr) {
      builder.curr = decl.back();
      builder << "= " + var->value_str();
      return;
    }

    if (skip_value) {
      skip_node(decl.initial_value());
    }
    else if (decl.initial_value().is_valid()) {
      assignment(decl.initial_value(), scope, var);
    }
    else if (decl.initializer_list().is_valid()) {
      builder.ss
          << "=" + initializer_list(decl.initializer_list(), scope, type, array.dimensions()).str;
      builder.curr = decl.back().next();
    }
    else if (var->is_ptr) {
      error(decl, Diag::PointerNeedsInitialization);
    }
    else if (var->type.is_default_initialized) {
      builder.ss << "=" + default_constructor_call(var->type, array, scope);
    }
  }

  /* Default constructor call for a declaration of a default initialized type. Arrays are filled
   * using aggregate initializers. Return an empty string on error. */
  string default_constructor_call(const SymbolClass &type,
                                  ArrayDecl array,
                                  const SymbolScope &scope)
  {
    string value = type.identifier + "_ctor_()";
    if (!array.is_valid()) {
      return value;
    }

    vector<int> sizes;
    for (Subscript sub : array.children_of_type<Subscript>()) {
      if (sub.is_empty()) {
        error(sub, Diag::ArraySizeNotConstantForDefaultInitialization, type.identifier);
        return "";
      }
      auto [result, err] = table.expr_type_analysis(scope, sub.expr().child_first());
      if (err || !result.is_constexpr()) {
        error(sub, Diag::ArraySizeNotConstantForDefaultInitialization, type.identifier);
        return "";
      }
      sizes.push_back(result.value.comp_as<int>(0));
    }

    /* Innermost dimension first, e.g. `{{T_ctor_(),T_ctor_()},{T_ctor_(),T_ctor_()}}`. */
    for (auto it = sizes.rbegin(); it != sizes.rend(); ++it) {
      string list;
      for (int i = 0; i < *it; i++) {
        list += (i > 0 ? "," : "") + value;
      }
      value = "{" + list + "}";
    }
    return value;
  }

  void assignment(AssignStmt stmt, const SymbolScope &scope, const SymbolVariable *var)
  {
    if (auto [fn, call] = get_inlined_function(stmt.expr(), scope); fn) {
      /* Check if this part of a declarator sequence before inlining. */
      if (Declarator d(stmt.parent()), d_next(d.next()); d_next.is_valid()) {
        /* Could be supported, but keep it simple for now. Continuing will trigger an error. */
      }
      else {
        /* Need to stop the declaration here. Note that 'var_decl' dropped the 'const' keyword of
         * the declaration so that the assignment below is valid. */
        builder.ss << ";";
        string val = inline_function(fn, call, scope);
        /* Resume. */
        jump_to(var->loc.tok);
        builder.ss << var->identifier << " = " << val;
        builder.curr = stmt.back().next();
        return;
      }
    }

    match_if('=');
    builder.ss << init_expression_or_initializer_list(
                      stmt.child_first(), scope, var->is_ptr, var->type, var->array_dimensions)
                      .str;
    builder.curr = stmt.back().next();
  }

  CodegenResult init_expression_or_initializer_list(Node node,
                                                    const SymbolScope &scope,
                                                    const bool is_ptr,
                                                    const SymbolClass &cls,
                                                    int array_dim = 0)
  {
    if (node == NodeType::InitializerList) {
      if (is_ptr) {
        error(node, Diag::PointerDeclIsInitializerList);
      }
      return initializer_list(node, scope, cls, array_dim);
    }
    if (node == NodeType::Expr) {
      return expr(node, scope).cast(is_ptr, cls, node, *this);
    }
    assert(0);
    return {"", cls};
  }

  /* Initializer lists are mapped onto the members in declaration order. This doesn't match the
   * lowered layout of unions, derived classes and bitfields, and array members aren't supported.
   * Reports an error and returns false for these. */
  bool initializer_list_layout_supported(InitializerList list, const SymbolClass &cls)
  {
    if (cls.is_union) {
      error(list, Diag::InitializerListUnion, cls.original);
      return false;
    }
    for (const auto &[_, base] : cls.base_classes) {
      /* Empty base classes are not stored. */
      if (base->size > 0) {
        error(list, Diag::InitializerListBaseClass, cls.original, base->original);
        return false;
      }
    }
    for (SymbolVariable *var : cls.non_static_variables_in_declaration_order()) {
      if (var->array_dimensions > 0) {
        error(list, Diag::InitializerListArray, cls.original, var->original);
        return false;
      }
      if (var->is_bitfield) {
        error(list, Diag::InitializerListBitfield, cls.original, var->original);
        return false;
      }
    }
    return true;
  }

  CodegenResult initializer_list(InitializerList list,
                                 const SymbolScope &scope,
                                 const SymbolClass &cls,
                                 int array_dim = 0)
  {
    const bool is_empty = list.is_empty();
    if (array_dim > 0) {
      /* Array initializer is the only place where we don't need to prepend the type. */
    }
    else if (cls.is_error) {
      /* TODO(fclem): Long term, we can lookup what is the expected type of the expression and pass
       * it down the initializer tree. */
      error(list, Diag::InitializerListRequiresExplicitType);
      return {"", cls};
    }

    string open, close;
    if (array_dim > 0) {
      /* Only use aggregate syntax for arrays. */
      open = '{', close = '}';
    }
    else if (cls.is_builtin()) {
      /* Use constructor syntax for builtin types. */
      open = cls.identifier + "(", close = ')';
    }
    else if (is_empty) {
      /* Call default constructor. */
      if (cls.is_builtin()) {
        open = cls.identifier + "(0", close = ')';
      }
      else {
        open = cls.identifier + "_ctor_(", close = ')';
      }
    }
    else {
      /* NOTE: Converting to `_ctor(id) param _rotc()` messes with the core syntax and prevent
       * using AST for the next lowering passes. Instead convert to _ctor(id, params) and lower it
       * to final macro later. */
      open = "_ctor(" + cls.identifier + ",";
      close = ")";
    }
    open += trivia(list.front());
    close += trivia(list.back());

    string content;
    if (DesignatedInitializer designated(list.child_first()); designated.is_valid()) {
      if (array_dim > 0) {
        error(designated, Diag::ExpectedArrayMemberInitializer);
      }
      if (!initializer_list_layout_supported(list, cls)) {
        return {"", cls};
      }
      /* Iterate over the list of members, zero initializing the omitted members, until we find
       * the given initializer. If member is out of order or not existing, raise an error. */
      for (SymbolVariable *var : cls.non_static_variables_in_declaration_order()) {
        if (designated.is_valid() && var->identifier == designated.identifier().str()) {
          AssignStmt stmt = designated.assign();
          content +=
              init_expression_or_initializer_list(stmt.child_first(), scope, false, var->type).str;
          string_view comma = opt_str(designated.back().next(), Comma);
          content += comma.empty() ? "," : comma;
          designated = designated.next();
        }
        else {
          /* Omitted members. */
          const int this_uses = implicit_this_uses;
          string val = default_value(*var, cls);
          if (this_uses != implicit_this_uses) {
            NOTE(list, Diag::NoteInDesignatedInitializerList, "");
            error(var->default_value, Diag::InitializerListNoSelfReference);
          }
          content += val + ",";
        }
      }

      if (designated.is_valid()) {
        if (auto *var = cls.lookup_variable(string(designated.identifier().str()));
            var && !var->is_error)
        {
          error(designated, Diag::FieldDesignatorOutOfOrder, designated.identifier().str());
        }
        else {
          error(designated,
                Diag::FieldDesignatorNotFound,
                designated.identifier().str(),
                cls.identifier);
        }
      }
    }
    else if (array_dim == 0 && !is_empty && !cls.is_builtin()) {
      /* Positional initializer lists additionally don't match the lowered layout of anonymous
       * structs. */
      if (!initializer_list_layout_supported(list, cls)) {
        return {"", cls};
      }

      Node child(list.child_first());
      /* Iterate over the list of members, default initializing the omitted members. */
      for (SymbolVariable *var : cls.non_static_variables_in_declaration_order()) {
        if (var->type.is_anonymous) {
          error(list, Diag::InitializerListAnonymous, cls.original);
          return {"", cls};
        }

        if (child.is_valid()) {
          content +=
              init_expression_or_initializer_list(child.child_last(), scope, false, var->type).str;
          string_view comma = opt_str(child.back().next(), Comma);
          content += comma.empty() ? "," : comma;
        }
        else {
          /* Omitted members. */
          const int this_uses = implicit_this_uses;
          string val = default_value(*var, cls);
          content += val + ",";
          if (this_uses != implicit_this_uses) {
            NOTE(list, Diag::NoteInInitializerList, "");
            error(var->default_value, Diag::InitializerListNoSelfReference);
          }
        }

        child = child.next();
      }

      if (child.is_valid()) {
        error(child, Diag::StructInitializerExcessElement);
      }
    }
    else {
      for (Node child : list.children_range()) {
        content += init_expression_or_initializer_list(child.child_last(),
                                                       scope,
                                                       false,
                                                       array_dim > 0 ? cls :
                                                                       *table.err_cls /* TODO */,
                                                       array_dim - 1)
                       .str;
        string_view comma = opt_str(child.back().next(), Comma);
        content += comma.empty() ? "," : comma;
      }
    }

    content = content.substr(0, content.rfind(","));

    return {open + content + close, cls};
  }

  string_view opt_str(Token tok, TokenType type)
  {
    return tok == type ? tok.str_with_whitespace() : string_view();
  }

  const SymbolClass &id_type_lookup_resolved(IdQualified id, const SymbolScope &scope)
  {
    assert(id.is_valid());
    const SymbolClass &cls = scope.lookup_class(table, id).unwrap(this);
    if (cls.template_data && !id.template_params().is_valid()) {
      error(id, Diag::TemplateMissingExplicitArguments);
    }
    else if (cls.is_error) {
      error(id, Diag::UnknownTypeNameWithArg);
    }
    return cls;
  }

  const SymbolClass &id_type_resolved(IdQualified id, const SymbolScope &scope)
  {
    const SymbolClass &cls_resolved = id_type_lookup_resolved(id, scope);
    builder.curr = id.back();
    if (id.back().next() == '*') {
      /* Pointer type: Append suffix. Backend code will generate the pointer type declaration. */
      builder << cls_resolved.identifier + "_ptr_" + trivia(id);
    }
    else {
      builder << cls_resolved.identifier + trivia(id);
    }
    return cls_resolved;
  }

  /* Lookup only in the give scope. */
  const SymbolClass &id_type_resolved(string id, const SymbolScope &scope)
  {
    auto it = scope.classes.find(id);
    const SymbolClass &cls = *it->second.second;
    builder.ss << cls.identifier;
    return cls;
  }

  template<typename ArgOrParamList>
  SymbolFunction &id_func_resolved_lookup(IdQualified id,
                                          ArgOrParamList params,
                                          const SymbolScope &scope,
                                          const SymbolScope &param_scope,
                                          optional<SourceLocation> loc = nullopt)
  {
    assert(id.is_valid());
    return scope.lookup_function(table, id, params, param_scope, loc).unwrap(this);
  }

  /* Resolve a variable in a declaration. */
  SymbolVariable &id_var_decl_resolved(IdQualified id, const SymbolScope &scope)
  {
    assert(id.is_valid());
    SymbolVariable &var = scope.lookup_variable(table, id);
    if (var.is_error) {
      error(id, Diag::UnknownVariable, string(id.str()));
      builder << id;
      return var;
    }

    /* Note we only resolve static variable. */
    if (var.is_static) {
      builder.curr = id.back();
      builder << var.identifier + trivia(id);
    }
    else {
      builder << id;
    }
    return var;
  }

  /* -------------------------------------------------------------------- */
  /** \name Metadata Parsing
   *
   * \{ */

  void parse_class_metadata(SymbolClass &cls, LocalScope body)
  {
    string &cls_id = cls.identifier;
    metadata::ResourceTable srt;
    metadata::VertexInputs vertex_in;
    metadata::StageInterface vertex_out;
    metadata::FragmentOutputs fragment_out;
    metadata::FragmentInputs fragment_in;
    srt.name = cls_id;
    vertex_in.name = cls_id;
    vertex_out.name = cls_id;
    fragment_out.name = cls_id;
    fragment_in.name = cls_id;

    for (VarDecl decl : body.children_of_type<VarDecl>()) {
      Declarator d = decl.child_first(NodeType::Declarator);
      const SymbolVariable &var = cls.lookup_variable(table, d.identifier());
      if (var.is_constexpr) {
        continue;
      }
      switch (cls.srt_type) {
        case ResourceTableType::RESOURCE_TABLE:
          srt.emplace_back(parse_resource(decl.attributes(), var, d.array(), cls));
          break;
        case ResourceTableType::VERTEX_IN:
          vertex_in.emplace_back(parse_vertex_input(decl.attributes(), var, cls));
          break;
        case ResourceTableType::VERTEX_OUT:
          vertex_out.emplace_back(parse_vertex_output(decl.attributes(), var));
          break;
        case ResourceTableType::FRAGMENT_OUT:
          fragment_out.emplace_back(parse_fragment_output(decl.attributes(), var));
          break;
        case ResourceTableType::FRAGMENT_IN:
          fragment_in.emplace_back(parse_fragment_input(decl.attributes(), var));
          break;
        default:
          break;
      }
    }

    switch (cls.srt_type) {
      case ResourceTableType::RESOURCE_TABLE:
        metadata.resource_tables.emplace_back(srt);
        break;
      case ResourceTableType::VERTEX_IN:
        metadata.vertex_inputs.emplace_back(vertex_in);
        break;
      case ResourceTableType::VERTEX_OUT:
        metadata.stage_interfaces.emplace_back(vertex_out);
        break;
      case ResourceTableType::FRAGMENT_OUT:
        metadata.fragment_outputs.emplace_back(fragment_out);
        break;
      case ResourceTableType::FRAGMENT_IN:
        metadata.fragment_inputs.emplace_back(fragment_in);
        break;
      case ResourceTableType::ENTRY_POINT:
      case ResourceTableType::NONE:
        break;
    }
  }

  metadata::ParsedVertInput parse_vertex_input(AttrList attributes,
                                               const SymbolVariable &var,
                                               const SymbolClass &cls)
  {
    auto attr = resource_type_from_attributes(attributes).unwrap(this);
    return {
        .line = 0,
        .var_type = var.type.identifier,
        .var_name = var.identifier,
        .slot = string(attr.param1.str()),
        .res_condition = parse_condition(cls, attr.condition),
    };
  }

  metadata::ParsedAttribute parse_vertex_output(AttrList attributes, const SymbolVariable &var)
  {
    auto attr = resource_type_from_attributes(attributes).unwrap(this);
    return {
        .line = 0,
        .var_type = var.type.identifier,
        .var_name = var.identifier,
        .interpolation_mode = string(attr.attr.str()),
    };
  }

  metadata::ParsedFragOuput parse_fragment_output(AttrList attributes, const SymbolVariable &var)
  {
    auto attr = resource_type_from_attributes(attributes).unwrap(this);
    return {
        .line = 0,
        .var_type = var.type.identifier,
        .var_name = var.identifier,
        .slot = string(attr.param1.str()),
        .dual_source = string(attr.dual_source_index.str()),
        .raster_order_group = string(attr.raster_order_group.str()),
    };
  }

  metadata::ParsedFragInput parse_fragment_input(AttrList attributes, const SymbolVariable &var)
  {
    auto attr = resource_type_from_attributes(attributes).unwrap(this);
    return {
        .line = 0,
        .var_type = var.type.identifier,
        .var_name = var.identifier,
        .slot = string(attr.param1.str()),
        .image_type = string(attr.param2.str()),
        .raster_order_group = string(attr.raster_order_group.str()),
    };
  }

  string parse_image_format(SymbolClass &cls, Expr expr)
  {
    Node node = expr.child_first();
    if (LocalVar var = node; var.is_valid()) {
      const SymbolVariable &sym = cls.lookup_variable(table, var.identifier());
      if (sym.is_macro) {
        /* This could be a macro. Don't make an error. */
        return string(expr.str());
      }
      if (sym.is_constexpr) {
        int enum_val = sym.value.comp_as<int>(0);
        if (auto it = table.image_formats.find(enum_val); it != table.image_formats.end()) {
          return it->second;
        }
      }
    }
    error(expr, Diag::ExpectedImageFormat);
    return "0";
  }

  string parse_frequency(Expr frequency)
  {
    return frequency.is_valid() ? string(frequency.str()) : string("PASS");
  }

  string array_size_to_string(ast::ArrayDecl array, const SymbolScope &scope)
  {
    if (!array.is_valid()) {
      return "";
    }

    string str;
    for (Subscript sub : array.children_of_type<ast::Subscript>()) {
      if (sub.expr().is_valid()) {
        auto [result, err] = table.expr_type_analysis(scope, sub.expr().child_first());
        if (result.is_constexpr()) {
          if (result.type == table.int_cls || result.type == table.uint_cls) {
            str += '[' + to_string(result.value.comp_as<int>(0)) + ']';
          }
          else {
            error(sub.expr(), Diag::SubscriptNotInt);
          }
        }
        else {
          error(sub.expr(), Diag::ArraySizeNotConstantExpression);
        }
      }
      else {
        str += string(sub.str());
      }
    }
    return str;
  }

  metadata::ParsedResource parse_resource(AttrList attributes,
                                          const SymbolVariable &var,
                                          ArrayDecl array,
                                          SymbolClass &cls)
  {
    const string &type = var.type.identifier;
    const string &name = var.identifier;
    auto attr = resource_type_from_attributes(attributes).unwrap(this);
    switch (attr.res_type) {
      case ResourceType::LEGACY_INFO:
      case ResourceType::RESOURCE_TABLE:
      case ResourceType::COMPILATION_CONST:
      case ResourceType::PUSH_CONST:
      case ResourceType::SHARED:
        return {
            .line = 0,
            .var_type = type,
            .var_name = name,
            .var_array = array_size_to_string(array, cls),
            .res_type = string(attr.attr.identifier().str()),
            .res_condition = parse_condition(cls, attr.condition),
        };
      case ResourceType::SPECIALIZATION_CONST:
        return {
            .line = 0,
            .var_type = type,
            .var_name = name,
            .var_array = array_size_to_string(array, cls),
            .res_type = string(attr.attr.identifier().str()),
            .res_value = string(attr.param1.str()),
            .res_condition = parse_condition(cls, attr.condition),
        };
      case ResourceType::ACCELERATION_STRUCTURE:
        return {
            .line = 0,
            .var_type = type,
            .var_name = name,
            .var_array = array_size_to_string(array, cls),
            .res_type = string(attr.attr.identifier().str()),
            .res_slot = string(attr.param1.str()),
            .res_condition = parse_condition(cls, attr.condition),
            .res_frequency = parse_frequency(attr.frequency),
        };
      case ResourceType::SAMPLER:
        return {
            .line = 0,
            .var_type = type,
            .var_name = name,
            .var_array = array_size_to_string(array, cls),
            .res_type = string(attr.attr.identifier().str()),
            .res_slot = string(attr.param1.str()),
            .res_condition = parse_condition(cls, attr.condition),
            .res_frequency = parse_frequency(attr.frequency),
        };
      case ResourceType::UNIFORM_BUF:
        return {
            .line = 0,
            .var_type = type,
            .var_name = name,
            .var_array = array_size_to_string(array, cls),
            .res_type = string(attr.attr.identifier().str()),
            .res_slot = string(attr.param1.str()),
            .res_condition = parse_condition(cls, attr.condition),
            .res_frequency = parse_frequency(attr.frequency),
        };
      case ResourceType::STORAGE_BUF:
        return {
            .line = 0,
            .var_type = type,
            .var_name = name,
            .var_array = array_size_to_string(array, cls),
            .res_type = string(attr.attr.identifier().str()),
            .res_slot = string(attr.param1.str()),
            .res_qualifier = string(attr.param2.str()),
            .res_condition = parse_condition(cls, attr.condition),
            .res_frequency = parse_frequency(attr.frequency),
            .contains_pointer = var.is_ptr,
        };
      case ResourceType::IMAGE:
        return {
            .line = 0,
            .var_type = type,
            .var_name = name,
            .var_array = array_size_to_string(array, cls),
            .res_type = string(attr.attr.identifier().str()),
            .res_slot = string(attr.param1.str()),
            .res_qualifier = string(attr.param2.str()),
            .res_format = parse_image_format(cls, attr.param3),
            .res_condition = parse_condition(cls, attr.condition),
            .res_frequency = parse_frequency(attr.frequency),
        };
        break;
      default:
        assert(0);
        break;
    }
    return {};
  }

  string escape_namespace_accessor(const string &str) const
  {
    string result = str;
    size_t pos = 0;
    /* Find and replace all occurrences of "::" with "_". */
    while ((pos = result.find("::", pos)) != string::npos) {
      result.replace(pos, 2, "_");
      pos += 1;
    }
    return result;
  }

  const SymbolVariable &lookup_condition_constant(const SymbolScope &scope,
                                                  const LocalVar node) const
  {
    if (const SymbolClass *cls = scope.as_class()) {
      /* Lookup in current class and all its nested resource tables. */
      if (const SymbolVariable &var = cls->lookup_variable(table, node.identifier());
          !var.is_error)
      {
        return var;
      }
      for (auto [_, val] : cls->variables) {
        const SymbolVariable *srt = val.second;
        if (srt->type.is_srt()) {
          /* Recursive. */
          if (const SymbolVariable &var = lookup_condition_constant(srt->type, node);
              !var.is_error)
          {
            return var;
          }
        }
      }
      return *table.err_var;
    }

    if (const SymbolFunction *fn = scope.as_function()) {
      /* Lookup the current scope for constexpr first. */
      if (const SymbolVariable &var = fn->lookup_variable(table, node.identifier());
          !var.is_error && var.is_constexpr)
      {
        return var;
      }
      if (fn->is_entry_point()) {
        /* Lookup in the parameter classes. */
        for (const SymbolClass *srt_t : fn->arg_types) {
          if (srt_t->is_srt()) {
            /* Recursive. */
            if (const SymbolVariable &var = lookup_condition_constant(*srt_t, node); !var.is_error)
            {
              return var;
            }
          }
        }
      }
      else if (fn->is_method() && fn->parent_class()->is_srt()) {
        return lookup_condition_constant(*fn->parent_class(), node);
      }
      return *table.err_var;
    }

    /* Local scope. */
    return scope.lookup_variable(table, node.identifier());
  }

  string parse_condition(const SymbolScope &scope, ast::Expr condition)
  {
    if (!condition.is_valid()) {
      return "";
    }
    string str;
    for (LocalVar node : condition.children_of_type<LocalVar>()) {
      const SymbolVariable &var = lookup_condition_constant(scope, node);
      if (var.is_error) {
        error(node, Diag::UnknownIdentifier, node.str());
      }
      else if (!var.is_constexpr && !var.is_compilation_const) {
        error(node, Diag::ConditionAttributeNotConstant, node.str());
      }
      else {
        string value = var.is_constexpr ? var.value_str() :
                                          "ShaderCreateInfo::find_constant(constants, \"" +
                                              string(node.str()) + "\")";
        str += "int " + escape_namespace_accessor(string(node.str())) + " = " + value + "; ";
      }
    }
    str += "return " + escape_namespace_accessor(string(condition.str())) + ";";
    return str;
  }

  string parse_condition_as_lambda(const SymbolScope &scope, AttrList attributes)
  {
    string cond;
    for (Attr attr : attributes.children_of_type<Attr>()) {
      if (attr.identifier().str() == "condition") {
        if (!cond.empty()) {
          error(attr.identifier(), Diag::ConditionAttributeMultiple);
          break;
        }
        cond = parse_condition(scope, attr.parameters().splat_1().arg1);
      }
    }
    if (!cond.empty()) {
      cond = ", [](blender::Span<CompilationConstant> constants) { " + cond + "}";
    }
    return cond;
  }

  /** \} */
};

}  // namespace bsl

namespace blender::gpu::shader {

/* Lower namespaces by adding namespace prefix to all the contained structs and functions. */
void SourceProcessor::lower_bsl_to_il(Parser &parser, bsl::SymbolTable &symbols)
{
  using namespace parser;
  bsl::CodegenContext ctx(parser, symbols, metadata_, error_handler);
  std::string str = ctx.process(symbols.root, parser.root());

  if (error_handler.err.has_value()) {
    throw ParserException();
  }

  parser.set_str(str);
}
}  // namespace blender::gpu::shader
