#pragma once
#include "script/syntax.hpp"
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace script {
enum class Kind : std::uint8_t {
    end,
    identifier,
    integer,
    real,
    string,
    // The keywords the dialect uses (inventory section 2).
    if_, else_, for_, while_, switch_, case_, default_, break_, continue_, return_, const_, static_, void_, bool_, char_, short_,
    int_, float_, double_, unsigned_, true_, false_, enum_, struct_, class_, object, public_, protected_, delete_, reinterpret_cast_,
    // A C++ keyword or operator the dialect never uses. The parser names it when it meets one.
    unsupported,
    // Text outside the dialect's lexical rules. Token::problem says why.
    invalid,
    left_brace, right_brace, left_paren, right_paren, left_bracket, right_bracket, semicolon, colon, scope, comma, dot, arrow,
    question, plus, minus, star, slash, percent, amp, pipe, bang, tilde, less, greater, less_equal, greater_equal, equal,
    not_equal, and_and, or_or, increment, decrement, assign, plus_assign, minus_assign, star_assign, slash_assign,
    percent_assign, amp_assign, pipe_assign
};

// Why a token is invalid. The lexer goes on after one, so that a function body holding it can be
// skipped to its closing brace like a body with a syntax error.
enum class Problem : std::uint8_t {
    none, comment, string_line, escape, string_byte, string_length, character, directive, byte, identifier_length, wide,
    hex_digits, exponent_digits, suffix, number_length, range, octal, width, line_directive
};

struct Token {
    Kind kind = Kind::end;
    Problem problem = Problem::none;
    Location where;            // Of an invalid token, where its problem is, such as an escape's backslash.
    std::string_view text;     // As written. A string literal's bytes between its quotes.
    std::int64_t integer = 0;  // An integer literal's value.
    double real = 0;           // A real literal's value, rounded to a float's when single.
    bool single = false;       // A real literal with an f suffix.
};

// What the engine's rewrite of a script adds to the dialect's lexical rules: #line directives,
// which set the number of the next line (inventory section 3).
enum class Lexing : std::uint8_t { script, rewrite };

// Splits source into tokens, ending with Kind::end, and drops comments and white space. The
// tokens' text points into source. Text outside the dialect's lexical rules becomes an invalid
// token, and lexing goes on after it: after a character literal or a string at its closing quote
// or line end, after a directive at its line end, after a number or identifier at its last
// character, and after any other byte at the next one. An unclosed comment ends the tokens.
// Throws Error, naming file, only for a source over the size limit.
std::vector<Token> lex(std::string_view file, std::string_view source, Lexing lexing = Lexing::script);

// The message of an invalid token, such as "character literals are not supported".
std::string describe(const Token& invalid);
}
