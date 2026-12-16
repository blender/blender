/* SPDX-FileCopyrightText: 2026 Blender Authors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later */

/** \file
 * \ingroup shader_tool
 */

#include <algorithm>
#include <cassert>
#include <cstdint>
#include <cstring>
#include <deque>
#include <iostream>
#include <memory>
#include <string>
#include <string_view>
#include <unordered_map>
#include <vector>

#include "lexit/identifier.hh"
#include "lexit/lexit.hh"
#include "lexit/tables.hh"

#include "expression.hh"
#include "preprocessor.hh"
#include "token.hh"
#include "utils.hh"

namespace blender::gpu::shader {

using namespace lexit;

/* Poor man's ELEM(). */
template<typename T, typename... U>
static constexpr bool ELEM(const T &value, const U &...candidates)
{
  return ((value == candidates) || ...);
}

template<typename IToken> struct TokenRange {
  IToken begin, end;
};

/* -------------------------------------------------------------------- */
/** \name Parser / Lexer classes.
 * \{ */

class Line;
class Directive;

struct TokenPastingBuffer : lexit::TokenBuffer {
 private:
  /**
   * WORKAROUND: We need the string to be immutable since the atomization_map_ contains
   * std::string_view. But we also need the pasted token to be in a continuous string buffer for
   * the TokenBuffer. So we keep the old string around when we need to grow the buffer.
   */
  std::vector<std::unique_ptr<std::string>> pasted_tokens_str;

 public:
  TokenPastingBuffer()
  {
    pasted_tokens_str.push_back(std::make_unique<std::string>());
    pasted_tokens_str.back()->resize(1024 * 2);
    this->reserve(512);
    this->offsets_[0] = 0;
    this->offsets_end_[0] = 0;
  }

  /**
   * tok_str is the final token string with the optional added space at the end.
   */
  TokenMut paste_token(const std::string &tok_str,
                       const TokenType type,
                       const bool followed_by_space)
  {
    std::string *str_ptr = pasted_tokens_str.back().get();
    const int occupied = int(str_.length());

    const int token_size = int(tok_str.size());

    while (size_t(occupied) + size_t(token_size) > str_ptr->size()) {
      /* Create new larger buffer and copy current content.
       * Do not free old string to not invalidate the std::string_views inside the atomization map.
       * Cost is relatively small. */
      pasted_tokens_str.push_back(std::make_unique<std::string>());
      std::string *new_str_ptr = pasted_tokens_str.back().get();
      new_str_ptr->resize(str_ptr->size() * 2);
      std::memcpy(new_str_ptr->data(), str_ptr->data(), str_ptr->size());
      /* Continue logic with new string buffer. */
      str_ptr = new_str_ptr;
    }

    /* Copy token string. */
    std::memcpy(str_ptr->data() + occupied, tok_str.data(), token_size);
    /* Update buffer string view. */
    str_ = {str_ptr->data(), size_t(occupied + token_size)};
    /* Add token to buffer. */
    append(type, 0, token_size - followed_by_space, token_size);

    return TokenMut(this, int(size_ - 1));
  }
};

/**
 * Lexer variant for very fast tokenization for the preprocessor.
 * Does not merge newlines and spaces together.
 * Convert all identifier strings (words) into unique identifiers (TokenAtom) for fast comparison.
 */
struct AtomicLexer : lexit::TokenBuffer {
  /* Backing buffer for the line accessors. The token index of the first token of line \a i is at
   * \a line_offsets[i], the token index after the last token of the line is at \a line_offsets[i +
   * 1]. A value of \a size() means the line is empty. */
  std::vector<int> line_offsets;

  /* Preprocessor directive to line index. */
  std::vector<int> directive_lines;

 public:
  AtomicLexer(std::string_view str)
  {
    lexical_analysis(str);
  }

  Line line(int index) const;
  Directive directive(int index) const;

  /* Number of lines in the token stream. */
  int line_count() const
  {
    return int(line_offsets.size()) - 1;
  }
  /* Return the index of the first token of a line. */
  int line_begin(int line_index) const
  {
    return line_offsets[line_index];
  }
  /* Return the index of the token after the last token of a line. */
  int line_end(int line_index) const
  {
    return line_offsets[line_index + 1];
  }

  TokenAtom hash(std::string_view tok_str)
  {
    return identifier_map.lookup_or_add(tok_str);
  }

  TokenPastingBuffer pasting_buf;

  Token paste_token(const std::string &tok_str, const TokenType type, const bool followed_by_space)
  {
    TokenMut tok = pasting_buf.paste_token(tok_str, type, followed_by_space);
    /* IMPORTANT: The hash function need to store a std::string_view of the string. We have to make
     * sure to feed it the final stored string to avoid referencing freed memory. */
    tok.atom() = hash(tok.str());
    return tok;
  }

  TokenAtom max_atom_value() const
  {
    return identifier_map.max_atom_value();
  }

 protected:
  void lexical_analysis(std::string_view input)
  {
    process(input, lexit::char_class_table);
    lex_pass();
  }

  IdentifierMap identifier_map;

  /**
   * All-in-one lexing pass.
   * - Keywords identification.
   * - Identifiers atomization.
   * - Line structure building.
   */
  void lex_pass()
  {
    identifier_map.reserve(size());

    std::memset(atoms_.get(), 0, size() * sizeof(TokenAtom));

    /* Reserved 0 atom (invalid). */
    hash(" ");

    KeywordTable keywords({
        identifier_map.make_keyword("define", Define),
        identifier_map.make_keyword("if", If),
        identifier_map.make_keyword("ifdef", Ifdef),
        identifier_map.make_keyword("ifndef", Ifndef),
        identifier_map.make_keyword("else", Else),
        identifier_map.make_keyword("elif", Elif),
        identifier_map.make_keyword("endif", Endif),
        identifier_map.make_keyword("pragma", Pragma),
        identifier_map.make_keyword("undef", Undef),
    });

    /* Not keywords, but warm the identifier map with common identifiers. */
    identifier_map.lookup_or_add("r");
    identifier_map.lookup_or_add("a");
    identifier_map.lookup_or_add("void");
    identifier_map.lookup_or_add("return");
    identifier_map.lookup_or_add("x");
    identifier_map.lookup_or_add("y");
    identifier_map.lookup_or_add("texture");
    identifier_map.lookup_or_add("coord");
    identifier_map.lookup_or_add("struct");
    identifier_map.lookup_or_add("int");
    identifier_map.lookup_or_add("uint");
    identifier_map.lookup_or_add("float");

    atomize_words(identifier_map, keywords);

    /* Create line structure. One extra slot covers the worst case where every token is a
     * new line. */
    line_offsets.resize(size_ + 1);
    line_offsets[0] = 0;
    int line_id = 1;
    for (int i = 0; i < size_; ++i) {
      line_offsets[line_id] = i + 1;
      line_id += types_[i] == NewLine;
    }
    line_offsets.resize(line_id);
    /* Finish last line. But only do so if it contains at least one character. */
    if (line_offsets.back() != int(size_)) {
      line_offsets.push_back(int(size_));
    }

    /* Create directive structure. */
    directive_lines.reserve(line_offsets.size());
    for (int i = 0, count = int(line_offsets.size()); i < count; ++i) {
      if (types_[line_offsets[i]] == '#') {
        directive_lines.push_back(i);
      }
    }
  }
};

/** \} */

/* -------------------------------------------------------------------- */
/** \name Type-safe identifier management.
 * \{ */

/* Has quite a performance hit in debug. Enable if needed. */
// #define DEBUG_ID_STRING

class Line {
  friend Directive;
  friend AtomicLexer;

 private:
#ifdef DEBUG_ID_STRING
  std::string_view debug_str_;
#endif
  const AtomicLexer *lex_;
  int index_;

  Line() : lex_(nullptr), index_(-1) {};

  Line(const AtomicLexer *lex, int index) : lex_(lex), index_(index)
  {
    assert(is_valid());
#ifdef DEBUG_ID_STRING
    debug_str_ = str();
#endif
  };

 public:
  static Line invalid()
  {
    return Line();
  }

  explicit operator int() const
  {
    return index_;
  }

  Token first() const
  {
    return (*lex_)[lex_->line_begin(index_)];
  }
  /* Return the end element. Return the token before \n or \n if line is empty. */
  Token last() const
  {
    const int begin = lex_->line_begin(index_);
    const int end = lex_->line_end(index_);
    return (*lex_)[end - begin > 1 ? end - 2 : end - 1];
  }
  /* NOTE: Return the end of line character '\n'. */
  Token end() const
  {
    return (*lex_)[lex_->line_end(index_) - 1];
  }

  std::string_view str() const
  {
    return lex_->substr((*lex_)[lex_->line_begin(index_)], (*lex_)[lex_->line_end(index_) - 1]);
  }

  bool is_last() const
  {
    return (lex_->line_count() - 1) == index_;
  }

  bool is_valid() const
  {
    return index_ >= 0 && index_ < lex_->line_count();
  }

  /* Return next token. Result in undefined behavior if id is last. */
  Line next() const
  {
    return Line(lex_, index_ + 1);
  }
  /* Return previous token. Result in undefined behavior if id is first. */
  Line prev() const
  {
    return Line(lex_, index_ - 1);
  }

  friend bool operator==(const Line &a, const Line &b)
  {
    return a.index_ == b.index_;
  }

  uint64_t hash() const
  {
    return index_;
  }
};

enum class DirectiveType : char {
  Define = TokenType::Define,
  Undef = TokenType::Undef,
  If = TokenType::If,
  Ifdef = TokenType::Ifdef,
  Ifndef = TokenType::Ifndef,
  Elif = TokenType::Elif,
  Else = TokenType::Else,
  Endif = TokenType::Endif,
  Pragma = TokenType::Pragma,
  /* Any other unhandled directives (includes / warnings / errors etc...). */
  Other = TokenType::Word,
};

/* Simple integer identifier with a debug string view.
 * Allow type safety and function overload. */
class Directive {
  friend AtomicLexer;

 private:
#ifdef DEBUG_ID_STRING
  std::string_view debug_str_;
#endif
  const AtomicLexer *lex_;
  int index_;

  Directive() : lex_(nullptr), index_(-1) {};
  Directive(const AtomicLexer *lex, int index) : lex_(lex), index_(index)
  {
    assert(is_valid());
#ifdef DEBUG_ID_STRING
    debug_str_ = str();
#endif
  };

 public:
  static Directive invalid()
  {
    return Directive();
  }

  explicit operator int() const
  {
    return index_;
  }

  Line first() const
  {
    return lex_->line(lex_->directive_lines[index_]);
  }

  Line last() const
  {
    /* Could be precomputed if becoming a bottleneck. */
    Line line = first();
    while (line.last() == Backslash) {
      line = line.next();
    }
    return line;
  }

  DirectiveType type() const
  {
    return DirectiveType(identifier().type());
  }

  /* Return token defining the directive type (e.g. define, undef, if ...). */
  Token identifier() const
  {
    Line line = first();
    Token hash_tok = line.first();
    assert(hash_tok == Hash);
    Token dir_tok = hash_tok.next();
    return dir_tok;
  }

  bool is_valid() const
  {
    return index_ >= 0 && index_ < int(lex_->directive_lines.size());
  }

  bool is_last() const
  {
    return (int(lex_->directive_lines.size()) - 1) == index_;
  }

  Directive next() const
  {
    return Directive(lex_, index_ + 1);
  }
  Directive prev() const
  {
    return Directive(lex_, index_ - 1);
  }

  std::string_view str() const
  {
    Line start = first();
    Line end = last();
    Token tok_start = start.first();
    Token tok_end = end.last();
    return lex_->substr(tok_start, tok_end);
  }

  std::string_view str_with_whitespace() const
  {
    Line start = first();
    Line end = last();
    Token tok_start = start.first();
    Token tok_end = end.end();
    return lex_->substr(tok_start, tok_end);
  }

  friend bool operator==(const Directive &a, const Directive &b)
  {
    return a.index_ == b.index_;
  }

  uint64_t hash() const
  {
    return index_;
  }
};

/* Returns the type of conditional. */
static DirectiveType increment_to_next_conditional(Directive &dir,
                                                   parser::ErrorHandler &error_handler)
{
  const Directive start = dir;
  dir = dir.next();
  while (dir.is_valid()) {
    DirectiveType type = dir.type();
    if (ELEM(type,
             DirectiveType::If,
             DirectiveType::Ifdef,
             DirectiveType::Ifndef,
             DirectiveType::Else,
             DirectiveType::Elif,
             DirectiveType::Endif))
    {
      return type;
    }
    dir = dir.next();
  }
  /* Missing matching #endif. */
  error_handler.report(start.identifier(), "Missing matching #endif.");
  return DirectiveType::Other;
}

static Directive find_next_matching_conditional(Directive dir, parser::ErrorHandler &error_handler)
{
  const Directive start = dir;
  int stack = 1;
  while (dir.is_valid()) {
    DirectiveType type = increment_to_next_conditional(dir, error_handler);
    if (ELEM(type, DirectiveType::If, DirectiveType::Ifdef, DirectiveType::Ifndef)) {
      stack++;
    }
    else if (ELEM(type, DirectiveType::Endif)) {
      stack--;
    }

    if (stack == 0) {
      return dir; /* Endif. */
    }
    if (stack == 1 && ELEM(type, DirectiveType::Else, DirectiveType::Elif)) {
      return dir;
    }
  }
  error_handler.report(start.identifier(), "Missing matching #endif.");
  return Directive::invalid();
}

Line AtomicLexer::line(int index) const
{
  return Line(this, index);
}

Directive AtomicLexer::directive(int index) const
{
  return Directive(this, index);
}

struct TokenStream {
  /* Ensure to add a Space after the previous token. */
  struct Space {};
  /* Will paste a "1" token in the stream. */
  struct True {};
  /* Will paste a "0" token in the stream. */
  struct False {};
  /* Concatenate the previous token with the next one. */
  struct Concatenate {};

  /* Data container. The tokens can be from different lexers.
   * We can't iterate using tok.next(). */
  std::vector<Token> tokens;

 private:
  /* Needed for token pasting. */
  AtomicLexer &lex_;
  /* State tracking. */
  bool concat_next_ = false;
  /* Cached output buffer to avoid reallocations. */
  std::string result_buf_;

 public:
  explicit TokenStream(AtomicLexer &lex) : lex_(lex) {};

  /* Set size to 0. Doesn't reallocate. */
  void clear()
  {
    tokens.clear();
  }

  TokenStream &operator<<(const TokenStream &stream)
  {
    tokens.insert(tokens.end(), stream.tokens.begin(), stream.tokens.end());
    return *this;
  }

  TokenStream &operator<<(Token tok)
  {
    bool followed_by_space = tok.followed_by_whitespace();
    if (concat_next_) [[unlikely]] {
      tok = paste_token(tokens.back().str(), tok.str(), followed_by_space);
      tok.flag = followed_by_space;
      tokens.back() = tok;
      concat_next_ = false;
    }
    else {
      tok.flag = followed_by_space;
      tokens.push_back(tok);
    }
    return *this;
  }
  /* NOTE: Not compatible with concatenation. */
  TokenStream &operator<<(True /*tok*/)
  {
    tokens.push_back(paste_token("1", "", false));
    return *this;
  }
  /* NOTE: Not compatible with concatenation. */
  TokenStream &operator<<(False /*tok*/)
  {
    tokens.push_back(paste_token("0", "", false));
    return *this;
  }

  template<typename IToken> TokenStream &operator<<(const TokenRange<IToken> &stream)
  {
    for (IToken tok = stream.begin; tok != stream.end; tok = tok.next()) {
      *this << tok;
    }
    /* "Cancel" concatenation in case range is empty. */
    concat_next_ = false;
    return *this;
  }

  TokenStream &operator<<(const Concatenate /*concat*/)
  {
    /* Don't concat if there is nothing to concatenate. */
    concat_next_ = !tokens.empty();
    return *this;
  }

  TokenStream &operator<<(Space /*space*/)
  {
    if (!tokens.empty()) {
      tokens.back().flag = true;
    }
    return *this;
  }

  /* NOTE: Only used for condition evaluation of the preprocessor itself. */
  std::string str()
  {
    result_buf_.clear();
    result_buf_.reserve(tokens.size() * 7);
    for (const auto &stream_tok : tokens) {
      result_buf_ += stream_tok.str();
      if (stream_tok.flag) {
        result_buf_ += ' ';
      }
    }
    return result_buf_;
  }

  /* Wrapper to allow the same interface as a Token on a Token pointer. */
  struct Iterator {
    const TokenStream *stream;
    const Token *tok;

    Iterator(const TokenStream &stream, const Token *tok) : stream(&stream), tok(tok) {}
    Iterator(const Iterator &other) = default;

    bool is_valid() const
    {
      return tok != nullptr;
    }

    TokenType type() const
    {
      return tok ? tok->type() : Invalid;
    }
    TokenAtom atom() const
    {
      return tok ? tok->atom() : 0;
    }

    std::string_view str() const
    {
      return tok ? tok->str() : "";
    }

    bool followed_by_whitespace() const
    {
      return tok ? tok->flag : false;
    }

    Iterator next() const
    {
      const Token *last = stream->tokens.data() + stream->tokens.size();
      if (tok == nullptr || tok + 1 >= last) {
        return Iterator(*stream, nullptr);
      }
      return Iterator(*stream, tok + 1);
    }
    Iterator prev() const
    {
      const Token *first = stream->tokens.data();
      if (tok == nullptr || tok - 1 < first) {
        return Iterator(*stream, nullptr);
      }
      return Iterator(*stream, tok - 1);
    }

    friend bool operator==(const Iterator &a, const Iterator &b)
    {
      return a.tok == b.tok;
    }
    friend bool operator!=(const Iterator &a, const Iterator &b)
    {
      return a.tok != b.tok;
    }

    friend bool operator==(const Iterator &a, TokenType b)
    {
      return a.type() == b;
    }
    friend bool operator!=(const Iterator &a, TokenType b)
    {
      return a.type() != b;
    }

    /* For iterator compatibility. */
    Iterator &operator++()
    {
      const Token *last = stream->tokens.data() + stream->tokens.size();
      if (tok == nullptr || tok + 1 >= last) {
        tok = nullptr;
      }
      else {
        ++tok;
      }
      return *this;
    }
    const Iterator &operator*()
    {
      return *this;
    }
  };

  TokenStream &operator<<(const Iterator &it)
  {
    *this << *it.tok;
    tokens.back().flag = it.followed_by_whitespace();
    return *this;
  }

  Iterator begin() const
  {
    if (tokens.empty()) {
      return end();
    }
    return Iterator(*this, tokens.data());
  }

  Iterator end() const
  {
    return Iterator(*this, nullptr);
  }

 private:
  Token paste_token(std::string_view a, std::string_view b, bool followed_by_space)
  {
    std::string pasted;
    pasted.reserve(a.size() + b.size() + followed_by_space);
    pasted.append(a);
    pasted.append(b);
    if (followed_by_space) {
      pasted += ' ';
    }
    return lex_.paste_token(pasted, Word, followed_by_space);
  }
};

/**
 * Simple output string builder.
 * Is the previous \a PruningStream stripped from the dead code elimination pass, outputting the
 * token strings right away.
 */
struct OutputStream {
  std::string result;

  OutputStream &operator<<(std::string_view str)
  {
    result.append(str);
    return *this;
  }
};

inline OutputStream &operator<<(OutputStream &dst, const TokenStream &src)
{
  for (const auto &tok : src.tokens) {
    dst.result.append(tok.str());
    if (tok.flag) {
      dst.result += ' ';
    }
  }
  return dst;
}

inline OutputStream &operator<<(OutputStream &dst, const TokenRange<Token> &range)
{
  dst.result.append(range.begin.buf_->substr(range.begin, range.end, true));
  return dst;
}

inline OutputStream &operator<<(OutputStream &dst, const Token &tok)
{
  dst.result.append(tok.str_with_whitespace());
  return dst;
}

/** \} */

/* -------------------------------------------------------------------- */
/** \name Preprocessor.
 * \{ */

/**
 * Fast C preprocessor implementation.
 *
 * This is not a compliant implementation, but it supports most common features.
 *
 * What is not supported:
 * - Trigraphs.
 * - Backslash at end of a line does not continue a token.
 * - Error checking is incomplete.
 *
 * Unsupported preprocessor directives (like #include, #line, #warning and #error) are left
 * untouched.
 */
struct Preprocessor {
 private:
  AtomicLexer lex_;

  /* Destination for errors triggered by invalid input. */
  parser::ErrorHandler &error_handler_;

  OutputStream out_stream_;

  /* Cache the expression lexer to avoid memory allocations. */
  parser::ExpressionParser expression_parser;

  struct TokenStreamPool {
    /* Reference to lexer only for atom value lookups. */
    AtomicLexer &lex_;
    int allocated = 0;
    int used = 0;
    std::deque<TokenStream> pool;
    std::vector<int> free_indices;

    struct Deleter {
      TokenStreamPool *stack;
      int index;

      void operator()(TokenStream * /*stream*/)
      {
        stack->free_indices.push_back(index);
      }
    };

    using Ptr = std::unique_ptr<TokenStream, Deleter>;

    Ptr alloc()
    {
      int target_idx;
      if (free_indices.empty()) {
        target_idx = int(pool.size());
        pool.emplace_back(lex_);
      }
      else {
        target_idx = free_indices.back();
        free_indices.pop_back();
      }

      TokenStream &s = pool[target_idx];
      s.clear();
      return Ptr(&s, Deleter{this, target_idx});
    }
  };

  using TokenStreamPtr = TokenStreamPool::Ptr;

  struct Macro {
    Directive id;
    TokenStreamPtr definition;
    std::vector<TokenAtom> params;
    bool is_function = false;
    bool contains_concat = false;

    Macro(Directive id) : id(id) {}

    bool is_empty() const
    {
      return definition->tokens.empty();
    }
  };

  /* When evaluating a condition directive inside this stack, disregard the directive and jump to
   * the matching #endif. */
  std::vector<Directive> jump_stack;
  /* Own stack to avoid memory allocation during recursive expansion parsing. */
  TokenStreamPool stream_pool = {lex_};
  /* Set of visited macros during recursion (blue painting stack). Using a vector for speed. */
  std::vector<Directive> visited_macros;

  /* Maps containing currently active macros. Map their keyword to their definition. Includes the
   * macros defined by other source files. */
  std::unordered_map<TokenAtom, Directive> defines;
  /* Macros defined outside of the current source file. Their definitions are prepended to the
   * source as `#define` directives so that they are parsed as regular macros. Macros defined in
   * this file that are still defined at the end of the file are written back into this map. */
  std::unordered_map<std::string, std::string> &external_defines_;
  /* Cached parsed data for each Macro. Allow lazy parsing. Indexed by Directive. */
  std::vector<std::unique_ptr<Macro>> parsed_macro;
  /* Allows fast checking of tokens not matching any declared macro. One bit per TokenAtom. */
  std::vector<bool> enabled_macros;

  /**
   * State Tracking.
   */

  /* Next preprocessor directive to evaluate. Might be overwritten by conditional evaluation. */
  Directive next_directive = Directive::invalid();
  /* End of the last evaluated directive. Might be overwritten by conditional evaluation.
   * Used to resume token expansion after this line. */
  Line last_directive_end = Line::invalid();

  /* Cached keyword identifier. */
  TokenAtom defined_atom;
  TokenAtom va_args_atom;

 public:
  Preprocessor(std::string_view str,
               std::unordered_map<std::string, std::string> &external_defines,
               parser::ErrorHandler &error_handler)
      : lex_(str),
        error_handler_(error_handler),
        external_defines_(external_defines),
        enabled_macros(lex_.max_atom_value()),
        defined_atom(lex_.hash("defined")),
        va_args_atom(lex_.hash("__VA_ARGS__"))
  {
    /* From our stats. Should be enough for 100% of our cases. */
    defines.reserve(1000);
    /* Ensure one slot for each directive. */
    parsed_macro.resize(lex_.directive_lines.size());

    /* NOTE: The external definitions are not parsed here. The preprocess() interface function
     * prepends them to \a str as `#define` directives, so they are evaluated as regular macros.
     * NOTE: Macros that are still defined at the end of the file are written back into the map
     * by export_macro_definitions().
     */
  }

  void preprocess()
  {
    if (lex_.directive_lines.empty()) {
      out_stream_ << TokenRange<Token>{.begin = lex_.front(), .end = lex_.back()};
      return;
    }

    last_directive_end = lex_.line(0);
    next_directive = lex_.directive(0);
    /* Expand until the first directive. */
    if (lex_.line(0) != next_directive.first()) {
      expand_macros_in_range(lex_.line(0), next_directive.first().prev());
    }

    while (!next_directive.is_last()) {
      Directive id = next_directive;
      /* The next directive might be overwritten by evaluate_directive. Increment before call. */
      next_directive = id.next();
      evaluate_directive(id);

      expand_macros_in_range(last_directive_end.next(), next_directive.first().prev());
    }
    /* Evaluate last directive without calling next and creating an invalid ID. */
    evaluate_directive(next_directive);

    if (!last_directive_end.is_last()) {
      Line last_line = lex_.line(lex_.line_count() - 1);
      expand_macros_in_range(last_directive_end.next(), last_line);
    }

    export_macro_definitions();
  }

  std::string result_get()
  {
    return out_stream_.result;
  }

 private:
  /* Return valid value if hash is a known string. Is full hash lookup + hashing. */
  TokenAtom get_atom(std::string_view str)
  {
    return lex_.hash(str);
  }

  /* Return the macro definition or an invalid directive when not found. */
  Directive lookup_macro(TokenAtom atom) const
  {
    const auto it = defines.find(atom);
    return (it != defines.end()) ? it->second : Directive::invalid();
  }

  void evaluate_directive(Directive dir)
  {
    DirectiveType dir_type = dir.type();

    /* Note: gets overwritten by conditional processing. */
    last_directive_end = dir.last();

    switch (dir_type) {
      case DirectiveType::Define:
        define_macro(dir);
        break;
      case DirectiveType::Undef:
        undefine_macro(dir);
        break;
      case DirectiveType::If:
      case DirectiveType::Ifdef:
      case DirectiveType::Ifndef:
      case DirectiveType::Elif:
      case DirectiveType::Else:
        process_conditional(dir, dir_type);
        break;
      case DirectiveType::Endif:
        erase_lines(dir.first(), dir.last());
        break;
      /* Unsupported directives are left untouched. */
      case DirectiveType::Pragma:
      case DirectiveType::Other:
        out_stream_ << dir.str_with_whitespace();
        break;
    }
  }

  /**
   * Macro Management.
   */

  /**
   * Parse macro parameters and advance the token cursor.
   */
  std::vector<TokenAtom> parse_macro_params(Token &tok)
  {
    std::vector<TokenAtom> macro_parameters;
    const Token par_open = tok;
    while (true) {
      /* Continue to the next name. */
      tok = skip_directive_newlines(tok.next());
      if (ELEM(tok, NewLine, EndOfFile)) {
        error_handler_.report(par_open, "Missing ')' in macro parameter list.");
        /* Leave the cursor at the end of the directive. */
        return macro_parameters;
      }
      if (tok == ParClose) {
        break;
      }
      macro_parameters.push_back(tok.str() == "..." ? va_args_atom : tok.atom());
      /* Continue to the next separator. */
      tok = skip_directive_newlines(tok.next());
      if (ELEM(tok, NewLine, EndOfFile)) {
        error_handler_.report(par_open, "Missing ')' in macro parameter list.");
        /* Leave the cursor at the end of the directive. */
        return macro_parameters;
      }
      if (tok == ParClose) {
        break;
      }
    }
    /* Skip closing parenthesis. */
    tok = tok.next();

    return macro_parameters;
  }

  TokenStreamPtr parse_macro_definition(Token definition_start_tok, bool &contains_concat)
  {
    TokenStreamPtr definition = stream_pool.alloc();

    Token tok = definition_start_tok;
    while (true) {
      Token tok_next = tok.next();
      if (ELEM(tok, NewLine, EndOfFile)) {
        break;
      }
      if (tok == Backslash && tok_next == NewLine) {
        /* Preprocessor new line. Skip and continue. */
        tok = tok.next(2);
        /* Still insert a space to avoid merging tokens. */
        *definition << TokenStream::Space{};
        continue;
      }
      if (tok == Hash && tok_next == Hash) {
        /* Token Pasting operator. Emit a single Hash token. */
        *definition << tok;
        contains_concat = true;
        tok = tok.next(2);
        continue;
      }
      /* A single `#` here is the stringify operator. The `##` pasting operator is handled
       * above. */
      if (tok == Hash) {
        error_handler_.report(tok, "Stringify operator is not supported.");
      }
      *definition << tok;
      tok = tok_next;
    }
    return definition;
  }

  void define_macro(Directive dir)
  {
    const Token name = dir.identifier().next();
    if (name != Word) {
      /* Don't register a bogus definition, it would corrupt the token expansion. */
      error_handler_.report(name, "#define expects an identifier.");
      erase_lines(dir.first(), dir.last());
      return;
    }
    defines.insert_or_assign(name.atom(), dir);
    enabled_macros[name.atom()] = true;
    erase_lines(dir.first(), dir.last());
  }

  Macro &get_macro(Directive dir)
  {
    if (parsed_macro[int(dir)] == nullptr) {
      const Token name = dir.identifier().next();
      const Token after_name = name.next();
      Token cursor = after_name;

      auto macro = std::make_unique<Macro>(dir);
      macro->is_function = (after_name == ParOpen) && !name.followed_by_whitespace();
      if (macro->is_function) {
        macro->params = parse_macro_params(cursor);
      }
      macro->definition = parse_macro_definition(cursor, macro->contains_concat);

      parsed_macro[int(dir)] = std::move(macro);
    }
    return *parsed_macro[int(dir)];
  }

  void undefine_macro(Directive dir)
  {
    const Token name = dir.identifier().next();
    if (name != Word) {
      /* Don't unregister through a bogus atom, it would corrupt the token expansion. */
      error_handler_.report(name, "#undef expects an identifier.");
      erase_lines(dir.first(), dir.last());
      return;
    }
    enabled_macros[name.atom()] = false;
    defines.erase(name.atom());
    /* An external definition is canceled as well. */
    external_defines_.erase(std::string(name.str()));
    erase_lines(dir.first(), dir.last());
  }

  /**
   * Write the macros that are still defined at the end of the file back into the map of external
   * definitions so that they can be used by the other source files. The definitions are stored as
   * the raw source text following the macro name (including the parameter list for function-like
   * macros). External definitions that are still defined are written back as well. Surrounding
   * whitespace is trimmed, except for a single leading space before object-like definitions.
   */
  void export_macro_definitions()
  {
    for (const auto &[atom, dir] : defines) {
      const Token name = dir.identifier().next();
      const Token body_start = name.next();
      const Token body_end = dir.last().last();

      std::string_view definition;
      if (body_start.is_valid() && int(body_start) <= int(body_end)) {
        definition = lex_.substr(body_start, body_end);
        /* Trim surrounding whitespace. */
        while (!definition.empty() && ELEM(definition.front(), ' ', '\t', '\r', '\n')) {
          definition.remove_prefix(1);
        }
        /* Also trim line continuations, which would otherwise continue the definition onto the
         * next line when written back. */
        while (!definition.empty() && ELEM(definition.back(), ' ', '\t', '\r', '\n', '\\')) {
          definition.remove_suffix(1);
        }
      }
      /* Keep a leading space for object-like macros, so that a definition starting with a
       * parenthesis is not read back as a function-like macro. */
      const bool is_function = (body_start == ParOpen) && !name.followed_by_whitespace();
      const std::string prefix = (is_function || definition.empty()) ? "" : " ";
      external_defines_.insert_or_assign(std::string(name.str()),
                                         prefix + std::string(definition));
    }
  }

  /**
   * Condition directives.
   */

  void process_conditional(const Directive dir, const DirectiveType dir_type)
  {
    /* If this is part of an already evaluated statement. */
    if (!jump_stack.empty() && jump_stack.back() == dir) {
      jump_stack.pop_back();
      /* Find matching endif. */
      Directive endif = find_next_matching_conditional(dir, error_handler_);
      if (!endif.is_valid()) {
        /* Error already reported. */
        return;
      }
      while (endif.type() != DirectiveType::Endif) {
        endif = find_next_matching_conditional(endif, error_handler_);
        if (!endif.is_valid()) {
          /* Error already reported. */
          return;
        }
      }
      if (endif.is_last()) {
        /* Erase everything this and the last directive. */
        Line last_before_endif = endif.first().prev();
        erase_lines(dir.first(), last_before_endif);
        next_directive = endif;
        /* Don't expand inside this section. */
        last_directive_end = last_before_endif;
      }
      else {
        /* Erase everything between this directive and the #endif (inclusive). */
        Line endif_end = endif.last();
        erase_lines(dir.first(), endif_end);
        /* Evaluate after the endif. */
        next_directive = endif.next();
        /* Don't expand inside this section. */
        last_directive_end = endif_end;
      }
      return;
    }

    const Line dir_line_start = dir.first();
    const Line dir_line_end = dir.last();
    const Token dir_tok = dir.identifier();
    /* Evaluate condition. */
    const Token cond_start = dir_tok.next();
    const Token cond_end = dir_line_end.last();
    const bool condition_result = evaluate_condition(dir_type, cond_start, cond_end);

    /* Find matching endif or else. */
    const Directive next_condition = find_next_matching_conditional(dir, error_handler_);
    if (!next_condition.is_valid()) {
      /* Error already reported. */
      return;
    }

    if (condition_result) {
      /* If is followed by else statement. */
      DirectiveType next_dir_type = next_condition.type();
      if (ELEM(next_dir_type, DirectiveType::Elif, DirectiveType::Else)) {
        /* Record a jump statement at the next #else statement to jump & erase to the #endif. */
        jump_stack.push_back(next_condition);
      }
      /* Erase condition and continue parsing content.
       * The #endif will just be erased later. */
      erase_lines(dir_line_start, dir_line_end);
    }
    else {
      Line last_before_next_cond = next_condition.first().prev();
      /* Erase everything until next condition (this directive included). */
      erase_lines(dir_line_start, last_before_next_cond);
      /* Jump to next condition. */
      next_directive = next_condition;
      /* Don't expand inside this section. */
      last_directive_end = last_before_next_cond;
    }
  }

  bool evaluate_condition(const DirectiveType dir_type, Token start, Token end)
  {
    switch (dir_type) {
      case DirectiveType::Else:
        return true;
      case DirectiveType::Ifdef:
        return defines.contains(start.atom());
      case DirectiveType::Ifndef:
        return !defines.contains(start.atom());
      case DirectiveType::If:
      case DirectiveType::Elif:
        return evaluate_expression(start, end);
      default:
        assert(false && "Unreachable.");
        return true;
    }
  }

  bool evaluate_expression(const Token start, const Token end)
  {
    /* Expand expression into integer ops string. */
    TokenStreamPtr expand = expand_expression(start, end);

    /* Early out simple cases. */
    if (expand->tokens.size() == 1) {
      const auto &token = expand->tokens.front();
      std::string_view str = token.str();
      if (str == "0") {
        return false;
      }
      if (str == "1") {
        return true;
      }
    }

    try {
      /* TODO(fclem): Do not parse again. Simply use the token stream. */
      std::string str = expand->str();
      expression_parser.lexical_analysis(str);
      return expression_parser.eval() != 0;
    }
    catch (const std::exception &e) {
      error_handler_.report(start, std::string("Invalid condition expression: ") + e.what());
      return false;
    }
  }

  /**
   * Macro Expansion.
   */

  void expand_macros_in_range(const Line start_line, const Line end_line)
  {
    int start = int(start_line.first());
    int end = int(end_line.end());
    if (start > end) {
      return;
    }
    if (start == end) {
      out_stream_ << lex_[start];
      return;
    }

    const std::vector<int> &candidates = gather_candidate_in_range(start, end);

    Token after_last_emitted = lex_[start];

    for (const int *it = candidates.data(); it != candidates.data() + candidates.size();) {
      const Token tok = lex_[*it];
      const Directive macro_id = lookup_macro(tok.atom());
      /* Emit tokens between the last emitted token and this one. */
      if (int(after_last_emitted) < *it) {
        out_stream_ << TokenRange<Token>{after_last_emitted, tok.prev()};
      }

      if (macro_id == Directive::invalid()) {
        out_stream_ << tok;
        after_last_emitted = tok.next();
        ++it;
        continue;
      }

      const Token end_tok = expand_and_replace(tok, macro_id);
      after_last_emitted = end_tok.next();
      /* Skip candidates already expanded. */
      while (it != candidates.data() + candidates.size() && *it <= int(end_tok)) {
        ++it;
      }
    }

    const Token last_tok = lex_[end];
    out_stream_ << TokenRange<Token>{after_last_emitted, last_tok};
  }

  /* Cached vector to avoid reallocation. */
  std::vector<int> expand_candidates_;

  /* Perform coarse check using small cache table of defined macros.
   * Returns a vector of token index that can potentially expand.
   * This avoid costly hash table lookups for every token. */
  const std::vector<int> &gather_candidate_in_range(int start, int end)
  {
    expand_candidates_.clear();
    expand_candidates_.resize(end - start + 1);
    int candidates_count = 0;
    /* TODO(fclem): This is the major bottleneck after the actual expansion.
     * Can be sped up using SIMD. */
    for (int i = start; i <= end; i++) {
      /* Branchless insertion. Faster than. */
      expand_candidates_[candidates_count] = i;
      candidates_count += enabled_macros[lex_.atoms_[i]];
    }
    expand_candidates_.resize(candidates_count);
    return expand_candidates_;
  }

  Token expand_and_replace(const Token tok, const Directive macro_id)
  {
    auto [replacement, end] = expand_macro(tok, get_macro(macro_id));
    out_stream_ << *replacement;
    return end;
  }

  /* Parse and expand with the current set of macro identifier. */
  TokenStreamPtr parse_and_expand(const TokenStream &tok_stream)
  {
    auto result = stream_pool.alloc();

    for (auto tok = tok_stream.begin(), end = tok_stream.end(); tok != end; ++tok) {
      if (tok == Word) {
        /* Try to match the token pointed at by cursor with a defined macro. If that happen advance
         * the cursor to the end of the macro (in case of functional macro). */
        Directive macro_id = lookup_macro(tok.atom());
        if (macro_id != Directive::invalid()) {
          auto [replacement, end] = expand_macro(tok, get_macro(macro_id));
          *result << *replacement;
          tok = end;
          continue;
        }
      }
      *result << tok;
    }
    return result;
  }

  template<typename IToken> struct ExpandedResult {
    /* Replacement content. */
    TokenStreamPtr output;
    /* End of range to replace. */
    IToken end_of_expansion;
  };

  /**
   * \arg tok : Opening parenthesis token of the argument list.
   */
  template<typename IToken>
  std::vector<TokenRange<IToken>> parse_macro_args(const std::vector<TokenAtom> &params,
                                                   IToken &tok)
  {
    std::vector<TokenRange<IToken>> args;
    for (size_t i = 0; i < params.size(); i++) {
      const TokenAtom param_atom = params[i];
      IToken param_start = tok;
      IToken param_end = get_end_of_parameter(param_start);

      if (param_atom == va_args_atom) {
        /* Seek end of argument list for variadic arguments. */
        param_end = get_end_of_parameter(param_start, true);
      }

      args.push_back({param_start.next(), param_end});
      /* Continue to the next separator. */
      tok = param_end;
      if (!tok.is_valid()) {
        break;
      }
      if (tok == ParClose && i + 1 < params.size()) {
        /* Error: too few arguments provided to function-like macro invocation. */
        /* Cancel expansion. */
        return {};
      }
    }
    /* No parameter case. */
    if (params.empty()) {
      /* Continue to end parenthesis. */
      tok = tok.next();
    }
    if (!tok.is_valid()) {
      /* Error: missing closing parenthesis. */
      /* Cancel expansion. */
      return {};
    }
    if (tok != ParClose) {
      /* Error: too many arguments provided to function-like macro invocation. */
      /* Cancel expansion. */
      return {};
    }
    return args;
  }

  template<typename IToken>
  TokenStreamPtr expand_macro_args(const Macro &macro,
                                   const std::vector<TokenRange<IToken>> &macro_args)
  {
    TokenStreamPtr ts = stream_pool.alloc();
    for (const auto &def_tok : *macro.definition) {
      if (def_tok.type() == Hash) {
        *ts << TokenStream::Concatenate{};
        continue;
      }
      if (def_tok.type() == Word && !macro_args.empty()) {
        /* Lookup macro arguments. */
        const auto param_it = std::ranges::find(macro.params, def_tok.atom());
        if (param_it != macro.params.end()) {
          const int arg_id = int(param_it - macro.params.begin());
          const TokenRange<IToken> &macro_value = macro_args[arg_id];

          if (def_tok.prev() == Hash || def_tok.next() == Hash) {
            /* Token pasting. Do not expand now. */
            *ts << macro_value;
          }
          else {
            /* Expand argument. Can expand to the same macro (finite recursion). */
            TokenStreamPtr stream = stream_pool.alloc();
            *stream << macro_value;
            *ts << *parse_and_expand(*stream);
          }

          if (def_tok.followed_by_whitespace()) {
            /* Don't lose whitespace after macro token. */
            *ts << TokenStream::Space{};
          }
          continue;
        }
      }
      *ts << def_tok;
    }
    return ts;
  }

  template<typename IToken>
  ExpandedResult<IToken> expand_macro(const IToken expanded_tok, const Macro &macro)
  {
    if (std::ranges::find(visited_macros, macro.id) != visited_macros.end()) {
      /* Recursion. Do not expand. */
      /* Currently still replace by the original token (noop).
       * Would be better to not bypass replacement altogether. */
      TokenStreamPtr expanded = stream_pool.alloc();
      *expanded << expanded_tok;
      return {std::move(expanded), expanded_tok};
    }

    IToken end_of_expansion = expanded_tok;

    std::vector<TokenRange<IToken>> fn_arguments;
    if (macro.is_function) {
      IToken tok = expanded_tok;
      tok = tok.next();
      if (tok != ParOpen) {
        /* Macro doesn't have parameters. It should not expand. */
        /* Currently still replace by the original token (noop).
         * Would be better to bypass replacement altogether. */
        TokenStreamPtr expanded = stream_pool.alloc();
        *expanded << expanded_tok;
        return {std::move(expanded), expanded_tok};
      }

      fn_arguments = parse_macro_args(macro.params, tok);
      /* Argument count alone doesn't detect errors for macros without parameters. */
      if (fn_arguments.size() != macro.params.size() || tok != ParClose) {
        /* Invalid invocation. Don't expand, so that it is reported as an error later on. */
        TokenStreamPtr expanded = stream_pool.alloc();
        *expanded << expanded_tok;
        return {std::move(expanded), expanded_tok};
      }
      /* Make sure to replace the whole call. */
      end_of_expansion = tok;
    }

    if (macro.is_empty()) {
      /* Empty definition. */
      TokenStreamPtr expanded = stream_pool.alloc();
      return {std::move(expanded), end_of_expansion};
    }

    TokenStreamPtr result;

    if (!macro.is_function && !macro.contains_concat) {
      /* Fast Path. */
      visited_macros.push_back(macro.id);
      result = parse_and_expand(*macro.definition);
      visited_macros.pop_back();
    }
    else {
      TokenStreamPtr expanded = expand_macro_args(macro, fn_arguments);
      /* Add to the set to avoid infinite recursion. */
      visited_macros.push_back(macro.id);
      result = parse_and_expand(*expanded);
      visited_macros.pop_back();
    }

    if (end_of_expansion.followed_by_whitespace()) {
      *result << TokenStream::Space{};
    }

    return {std::move(result), end_of_expansion};
  }

  /* Expand token range for condition evaluation (e.g. '#if'). */
  TokenStreamPtr expand_expression(const Token start, const Token end)
  {
    TokenStreamPtr result = stream_pool.alloc();

    Token tok = start;
    while (true) {
      if (!tok.is_valid()) {
        /* Malformed expression, the end token was never reached before the end of file. */
        error_handler_.report(start, "Invalid condition expression.");
        break;
      }
      TokenAtom tok_atom = tok == Word ? tok.atom() : TokenAtom(0);

      Directive macro_id = lookup_macro(tok.atom());

      if (tok_atom == TokenAtom(0)) {
        /* Non word. */
        *result << lex_[int(tok)];
      }
      else if (macro_id != Directive::invalid()) {
        Macro &macro = get_macro(macro_id);
        auto [replacement, macro_end] = expand_macro(Token(lex_[int(tok)]), macro);
        *result << *replacement;
        tok = lex_[int(macro_end)];
      }
      else if (tok_atom == defined_atom) {
        /* Parenthesis or space */
        tok = tok.next();
        const bool is_function = (tok == ParOpen);
        /* Token to search. */
        if (is_function) {
          tok = tok.next();
        }
        else {
          if (tok != Word) {
            error_handler_.report(tok, "'defined' expects an identifier.");
          }
        }
        if (defines.contains(tok.atom())) {
          *result << TokenStream::True{};
        }
        else {
          *result << TokenStream::False{};
        }
        if (is_function) {
          /* End parenthesis. */
          tok = tok.next();
        }
      }
      else {
        /* Substitution failure. */
        *result << lex_[int(tok)];
      }
      if (tok == end) {
        break;
      }
      tok = skip_directive_newlines(tok.next());
    }

    return result;
  }

  /**
   * Utilities.
   */

  void erase_lines(Line start, Line end)
  {
    if (int(end) > int(start)) {
      out_stream_ << new_lines(start, end);
    }
    out_stream_ << end.end().str_with_whitespace();
  }

  /* Buffer of newlines since the std::string_view must stay valid until result string is built.
   * Since this is only to replace content, we cannot have more lines than there is.
   * Avoid reallocation and persistent storage logic for a few KB of memory. */
  std::string new_lines_buf = std::string(lex_.line_count() + 1, '\n');

  /* Return a string with the amount of newline character between line_start and line_end. */
  std::string_view new_lines(Line line_start, Line line_end)
  {
    return std::string_view(new_lines_buf).substr(0, int(line_end) - int(line_start));
  }

  Token skip_directive_newlines(Token tok)
  {
    while (tok == Backslash && tok.next() == NewLine) {
      tok = tok.next().next();
    }
    return tok;
  }

  /**
   * Return next `,` or `)` skipping occurrences contained in parenthesis.
   * Return invalid token on failure.
   */
  template<typename IToken>
  static IToken get_end_of_parameter(IToken tok, bool skip_to_end = false)
  {
    /* Avoid matching comma inside parameter function calls. */
    int stack = 1;
    tok = tok.next();
    while (tok.is_valid()) {
      if (tok == ParOpen) {
        stack++;
      }
      else if (tok == ParClose) {
        stack--;
      }
      if (stack == 0) {
        return tok;
      }
      if (stack == 1 && tok == Comma && !skip_to_end) {
        return tok;
      }
      tok = tok.next();
    }
    return tok;
  }
};

/** \} */

/* -------------------------------------------------------------------- */
/** \name Interface.
 * \{ */

/**
 * Build a `#define` directive line for each external macro definition so that they are parsed by
 * the regular directive evaluation, exactly like the definitions of the source itself. The
 * definitions are expected to be the raw text following the macro name, as written back by
 * export_macro_definitions() (including the parameter list for function-like macros).
 */
static std::string build_external_defines_source(
    const std::unordered_map<std::string, std::string> &external_defines)
{
  std::string source;
  for (const auto &[name, definition] : external_defines) {
    source += "#define ";
    source += name;
    std::string sanitized;
    sanitized.reserve(definition.size());
    for (size_t i = 0; i < definition.size(); i++) {
      /* Write the definition on a single line, as newlines would break out of the directive.
       * Line continuations become a space, like during macro expansion. The lexer allows
       * whitespace between the backslash and the newline (e.g. `1.0f \ ` then `+ 2.0f`). */
      if (definition[i] == '\\') {
        const size_t next = definition.find_first_not_of(" \t\r", i + 1);
        if (next != std::string::npos && definition[next] == '\n') {
          sanitized += ' ';
          i = next;
          continue;
        }
      }
      sanitized += (definition[i] == '\n') ? ' ' : definition[i];
    }
    /* The parameter list of a function-like macro has to directly follow its name, or the macro
     * would not be detected as function-like. */
    if (sanitized.empty() || sanitized[0] != '(') {
      source += ' ';
    }
    source += sanitized;
    source += '\n';
  }
  return source;
}

std::string preprocess(std::string_view source,
                       std::unordered_map<std::string, std::string> &external_defines,
                       parser::ErrorHandler &error_handler)
{
  assert(source.find("//") == std::string_view::npos &&
         source.find("/*") == std::string_view::npos &&
         "Input source to the preprocessor should have no comments.");

  if (source.empty()) {
    return {};
  }

  /* Always defined at runtime, see `standard_defines()` in `gpu_shader.cc`. */
  external_defines.try_emplace("GPU_SHADER", "");

  /* The external macro definitions are prepended to the source as `#define` directives so that
   * they go through the same parsing as the definitions of the source itself. */
  const std::string external_source = build_external_defines_source(external_defines);
  /* Each prepended directive is erased into newlines by the preprocessor. They are stripped from
   * the result and the reported error line numbers are offset accordingly, so that the line
   * numbers stay consistent with the input source. */
  const int line_offset = int(std::count(external_source.begin(), external_source.end(), '\n'));

  /* Terminate the last line, as a directive on an unterminated last line is not fully erased. */
  const bool add_newline = source.back() != '\n';

  std::string all_source;
  std::string_view all_source_view = source;
  if (!external_source.empty() || add_newline) {
    all_source = external_source + std::string(source);
    if (add_newline) {
      all_source += '\n';
    }

    all_source_view = all_source;
  }

  Preprocessor processor(all_source_view, external_defines, error_handler);
  processor.preprocess();

  std::string result = processor.result_get();
  assert(result.substr(0, size_t(line_offset)).find_first_not_of('\n') == std::string::npos);
  result.erase(0, size_t(line_offset));
  return result;
}

/** \} */

}  // namespace blender::gpu::shader
