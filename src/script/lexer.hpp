#pragma once
#include "script/syntax.hpp"
#include <cstdint>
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
    left_brace, right_brace, left_paren, right_paren, left_bracket, right_bracket, semicolon, colon, scope, comma, dot, arrow,
    question, plus, minus, star, slash, percent, amp, pipe, bang, tilde, less, greater, less_equal, greater_equal, equal,
    not_equal, and_and, or_or, increment, decrement, assign, plus_assign, minus_assign, star_assign, slash_assign,
    percent_assign, amp_assign, pipe_assign
};

struct Token {
    Kind kind = Kind::end;
    Location where;
    std::string_view text;     // As written. A string literal's bytes between its quotes.
    std::int64_t integer = 0;  // An integer literal's value.
    double real = 0;           // A real literal's value, rounded to a float's when single.
    bool single = false;       // A real literal with an f suffix.
};

// Splits source into tokens, ending with Kind::end, and drops comments and white space. The
// tokens' text points into source. Throws Error, naming file, for text outside the dialect's
// lexical rules or over a length limit.
std::vector<Token> lex(std::string_view file, std::string_view source);
}
