#include "script/lexer.hpp"
#include <array>
#include <cmath>
#include <cstdlib>
#include <string>

namespace script {
namespace {
// Limits for untrusted text, well above what the installed scripts hold: 183 KB in a file,
// identifiers of 48 bytes, string literals of 389 and numbers of 12 characters.
constexpr std::size_t max_source = 4 << 20, max_identifier = 256, max_string = 4096, max_number = 64;

struct Spelling {
    std::string_view text;
    Kind kind;
};

constexpr Spelling keywords[]{
    {"if", Kind::if_}, {"else", Kind::else_}, {"for", Kind::for_}, {"while", Kind::while_}, {"switch", Kind::switch_},
    {"case", Kind::case_}, {"default", Kind::default_}, {"break", Kind::break_}, {"continue", Kind::continue_},
    {"return", Kind::return_}, {"const", Kind::const_}, {"static", Kind::static_}, {"void", Kind::void_}, {"bool", Kind::bool_},
    {"char", Kind::char_}, {"short", Kind::short_}, {"int", Kind::int_}, {"float", Kind::float_}, {"double", Kind::double_},
    {"unsigned", Kind::unsigned_}, {"true", Kind::true_}, {"false", Kind::false_}, {"enum", Kind::enum_},
    {"struct", Kind::struct_}, {"class", Kind::class_}, {"object", Kind::object}, {"public", Kind::public_},
    {"protected", Kind::protected_}, {"delete", Kind::delete_}, {"reinterpret_cast", Kind::reinterpret_cast_},
};

// C++ keywords the installed scripts never use (inventory section 2).
constexpr std::string_view unsupported_keywords[]{
    "asm", "auto", "catch", "const_cast", "do", "dynamic_cast", "explicit", "extern", "friend", "goto", "inline", "long",
    "mutable", "namespace", "new", "operator", "private", "register", "signed", "sizeof", "static_cast", "template", "this",
    "throw", "try", "typedef", "typeid", "typename", "union", "using", "virtual", "volatile", "wchar_t",
};

// Longest first, so that "<=" is taken before "<".
constexpr Spelling punctuation[]{
    {"<<=", Kind::unsupported}, {">>=", Kind::unsupported}, {"->*", Kind::unsupported}, {"...", Kind::unsupported},
    {"::", Kind::scope}, {"->", Kind::arrow}, {"++", Kind::increment}, {"--", Kind::decrement}, {"<=", Kind::less_equal},
    {">=", Kind::greater_equal}, {"==", Kind::equal}, {"!=", Kind::not_equal}, {"&&", Kind::and_and}, {"||", Kind::or_or},
    {"+=", Kind::plus_assign}, {"-=", Kind::minus_assign}, {"*=", Kind::star_assign}, {"/=", Kind::slash_assign},
    {"%=", Kind::percent_assign}, {"&=", Kind::amp_assign}, {"|=", Kind::pipe_assign}, {"^=", Kind::unsupported},
    {"<<", Kind::unsupported}, {">>", Kind::unsupported}, {".*", Kind::unsupported}, {"{", Kind::left_brace},
    {"}", Kind::right_brace}, {"(", Kind::left_paren}, {")", Kind::right_paren}, {"[", Kind::left_bracket},
    {"]", Kind::right_bracket}, {";", Kind::semicolon}, {":", Kind::colon}, {",", Kind::comma}, {".", Kind::dot},
    {"?", Kind::question}, {"+", Kind::plus}, {"-", Kind::minus}, {"*", Kind::star}, {"/", Kind::slash}, {"%", Kind::percent},
    {"&", Kind::amp}, {"|", Kind::pipe}, {"!", Kind::bang}, {"~", Kind::tilde}, {"<", Kind::less}, {">", Kind::greater},
    {"=", Kind::assign}, {"^", Kind::unsupported},
};

bool is_digit(char c) { return c >= '0' && c <= '9'; }
bool starts_identifier(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_'; }
bool continues_identifier(char c) { return starts_identifier(c) || is_digit(c); }

int digit_value(char c) {
    if (is_digit(c)) return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return 99;
}

std::string hex_byte(char c) {
    constexpr char digits[] = "0123456789ABCDEF";
    const auto byte = static_cast<unsigned char>(c);
    return {'0', 'x', digits[byte >> 4], digits[byte & 15]};
}

class Lexer {
public:
    Lexer(std::string_view file, std::string_view text) : file_(file), text_(text) {}

    std::vector<Token> tokens() {
        if (text_.size() > max_source) fail({1, 1}, "the script is larger than 4 MiB");
        std::vector<Token> result;
        for (skip_space(); at_ < text_.size(); skip_space()) result.push_back(token());
        result.push_back(Token{.kind = Kind::end, .where = here()});
        return result;
    }

private:
    Location here() const { return {line_, static_cast<std::uint32_t>(at_ - line_start_ + 1)}; }
    char peek(std::size_t ahead = 0) const { return at_ + ahead < text_.size() ? text_[at_ + ahead] : '\0'; }
    [[noreturn]] void fail(Location where, std::string message) const { throw Error(std::string(file_), where, std::move(message)); }

    // White space and comments. Lines end at LF; a CR before it is white space.
    void skip_space() {
        while (at_ < text_.size()) {
            const char c = text_[at_];
            if (c == '\n') {
                line_start_ = ++at_;
                ++line_;
            } else if (c == ' ' || c == '\t' || c == '\r') {
                ++at_;
            } else if (c == '/' && peek(1) == '/') {
                while (at_ < text_.size() && text_[at_] != '\n') ++at_;
            } else if (c == '/' && peek(1) == '*') {
                const Location start = here();
                const std::size_t close = text_.find("*/", at_ + 2);
                if (close == std::string_view::npos) fail(start, "a comment is not closed");
                for (; at_ < close + 2; ++at_) {
                    if (text_[at_] == '\n') {
                        line_start_ = at_ + 1;
                        ++line_;
                    }
                }
            } else {
                return;
            }
        }
    }

    Token token() {
        const Location where = here();
        const char c = text_[at_];
        if (starts_identifier(c)) return word(where);
        if (is_digit(c) || (c == '.' && is_digit(peek(1)))) return number(where);
        if (c == '"') return string(where);
        if (c == '\'') fail(where, "character literals are not supported");
        if (c == '#') fail(where, "preprocessor directives are not supported");
        for (const Spelling& spelling : punctuation) {
            if (text_.substr(at_).starts_with(spelling.text)) {
                at_ += spelling.text.size();
                return Token{.kind = spelling.kind, .where = where, .text = spelling.text};
            }
        }
        if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) >= 0x7F) fail(where, "unexpected byte " + hex_byte(c));
        fail(where, std::string("unexpected character '") + c + "'");
    }

    Token word(Location where) {
        const std::size_t start = at_;
        while (at_ < text_.size() && continues_identifier(text_[at_])) ++at_;
        const std::string_view text = text_.substr(start, at_ - start);
        if (text.size() > max_identifier) fail(where, "an identifier is longer than " + std::to_string(max_identifier) + " bytes");
        if ((peek() == '"' || peek() == '\'') && (text == "L" || text == "u" || text == "U" || text == "u8")) {
            fail(where, "wide and Unicode literals are not supported");
        }
        Token token{.kind = Kind::identifier, .where = where, .text = text};
        for (const Spelling& keyword : keywords) {
            if (keyword.text == text) token.kind = keyword.kind;
        }
        for (const std::string_view keyword : unsupported_keywords) {
            if (keyword == text) token.kind = Kind::unsupported;
        }
        return token;
    }

    // Decimal, hexadecimal and 0-prefixed octal integers, and reals with a point, an exponent or
    // both and an optional f suffix: the forms the installed scripts use (inventory section 2).
    Token number(Location where) {
        const std::size_t start = at_;
        const bool hex = peek() == '0' && (peek(1) == 'x' || peek(1) == 'X');
        bool real = false;
        if (hex) {
            at_ += 2;
            while (digit_value(peek()) < 16) ++at_;
            if (at_ == start + 2) fail(where, "a hexadecimal number has no digits");
        } else {
            while (is_digit(peek())) ++at_;
            if (peek() == '.') {
                real = true;
                ++at_;
                while (is_digit(peek())) ++at_;
            }
            if (peek() == 'e' || peek() == 'E') {
                real = true;
                ++at_;
                if (peek() == '+' || peek() == '-') ++at_;
                if (!is_digit(peek())) fail(where, "an exponent has no digits");
                while (is_digit(peek())) ++at_;
            }
        }
        const std::string_view digits = text_.substr(start, at_ - start);
        Token token{.kind = real ? Kind::real : Kind::integer, .where = where};
        if (real && (peek() == 'f' || peek() == 'F')) {
            token.single = true;
            ++at_;
        }
        if (continues_identifier(peek()) || peek() == '.') {
            while (continues_identifier(peek()) || peek() == '.') ++at_;
            if (at_ - start <= max_number) fail(where, "number '" + std::string(text_.substr(start, at_ - start)) + "' is malformed or has an unsupported suffix");
        }
        token.text = text_.substr(start, at_ - start);
        if (token.text.size() > max_number) fail(where, "a number is longer than " + std::to_string(max_number) + " characters");

        if (real) {
            // strtod reads the C locale's decimal point. The program never sets another locale.
            std::array<char, max_number + 1> buffer{};
            digits.copy(buffer.data(), digits.size());
            char* end = nullptr;
            token.real = token.single ? std::strtof(buffer.data(), &end) : std::strtod(buffer.data(), &end);
            if (end != buffer.data() + digits.size() || std::isinf(token.real)) fail(where, "number '" + std::string(token.text) + "' is out of range");
            return token;
        }
        const int base = hex ? 16 : digits.size() > 1 && digits[0] == '0' ? 8 : 10;
        std::uint64_t value = 0;
        for (const char c : digits.substr(hex ? 2 : 0)) {
            if (digit_value(c) >= base) fail(where, "number '" + std::string(digits) + "' has a digit that is not octal");
            value = value * base + digit_value(c);
            if (value > 0xFFFFFFFF) fail(where, "number '" + std::string(digits) + "' does not fit in 32 bits");
        }
        token.integer = static_cast<std::int64_t>(value);
        return token;
    }

    Token string(Location where) {
        const std::size_t start = ++at_;
        for (; peek() != '"'; ++at_) {
            if (at_ >= text_.size() || text_[at_] == '\n' || text_[at_] == '\r') fail(where, "a string literal is not closed on its line");
            if (text_[at_] == '\\') fail(here(), "escape sequences are not supported");
            if (static_cast<unsigned char>(text_[at_]) < 0x20 && text_[at_] != '\t') fail(here(), "unexpected byte " + hex_byte(text_[at_]) + " in a string literal");
        }
        if (at_ - start > max_string) fail(where, "a string literal is longer than " + std::to_string(max_string) + " bytes");
        return Token{.kind = Kind::string, .where = where, .text = text_.substr(start, at_++ - start)};
    }

    std::string_view file_;
    std::string_view text_;
    std::size_t at_ = 0;
    std::size_t line_start_ = 0;
    std::uint32_t line_ = 1;
};
}

std::vector<Token> lex(std::string_view file, std::string_view source) { return Lexer(file, source).tokens(); }
}
