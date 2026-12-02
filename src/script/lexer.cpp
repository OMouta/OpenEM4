#include "script/lexer.hpp"
#include <array>
#include <cmath>
#include <cstdlib>
#include <optional>
#include <string>

namespace script {
namespace {
// Limits for untrusted text, well above what the installed scripts hold: 183 KB in a file,
// identifiers of 48 bytes, string literals of 389 and numbers of 12 characters.
constexpr std::size_t max_source = 4 << 20, max_identifier = 256, max_string = 4096, max_number = 64;
// A #line directive's largest number. Lines counted after it stay within 32 bits.
constexpr std::int64_t max_line = 1'000'000'000;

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
    Lexer(std::string_view file, std::string_view text, Lexing lexing) : file_(file), text_(text), lexing_(lexing) {}

    std::vector<Token> tokens() {
        if (text_.size() > max_source) throw Error(std::string(file_), {1, 1}, "the script is larger than 4 MiB");
        std::vector<Token> result;
        for (;;) {
            if (std::optional<Token> problem = skip_space()) {
                result.push_back(*problem);
                continue;
            }
            if (at_ >= text_.size()) break;
            result.push_back(token());
        }
        result.push_back(Token{.kind = Kind::end, .where = here()});
        return result;
    }

private:
    Location here() const { return {line_, static_cast<std::uint32_t>(at_ - line_start_ + 1)}; }
    Location at(std::size_t offset) const { return {line_, static_cast<std::uint32_t>(offset - line_start_ + 1)}; }
    char peek(std::size_t ahead = 0) const { return at_ + ahead < text_.size() ? text_[at_ + ahead] : '\0'; }
    static Token invalid(Location where, Problem problem, std::string_view text) {
        return Token{.kind = Kind::invalid, .problem = problem, .where = where, .text = text};
    }
    void new_line() {
        line_start_ = ++at_;
        ++line_;
    }

    // White space and comments. Lines end at LF; a CR before it is white space. Returns an invalid
    // token for an unclosed comment or a malformed #line, after which lexing goes on.
    std::optional<Token> skip_space() {
        while (at_ < text_.size()) {
            const char c = text_[at_];
            if (c == '\n') {
                new_line();
            } else if (c == ' ' || c == '\t' || c == '\r') {
                ++at_;
            } else if (c == '/' && peek(1) == '/') {
                while (at_ < text_.size() && text_[at_] != '\n') ++at_;
            } else if (c == '/' && peek(1) == '*') {
                const Location start = here();
                const std::size_t close = text_.find("*/", at_ + 2);
                if (close == std::string_view::npos) {
                    // Everything after it is comment, so nothing can be skipped past it.
                    const std::string_view rest = text_.substr(at_);
                    at_ = text_.size();
                    return invalid(start, Problem::comment, rest);
                }
                for (; at_ < close + 2; ++at_) {
                    if (text_[at_] == '\n') {
                        line_start_ = at_ + 1;
                        ++line_;
                    }
                }
            } else if (c == '#' && lexing_ == Lexing::rewrite && starts_line() && text_.substr(at_).starts_with("#line")) {
                if (std::optional<Token> problem = line_directive()) return problem;
            } else {
                return std::nullopt;
            }
        }
        return std::nullopt;
    }

    bool starts_line() const {
        for (std::size_t i = line_start_; i < at_; ++i) {
            if (text_[i] != ' ' && text_[i] != '\t') return false;
        }
        return true;
    }

    // "#line <n>", which numbers the next line n.
    std::optional<Token> line_directive() {
        const Location where = here();
        const std::size_t start = at_;
        at_ += 5;
        while (peek() == ' ' || peek() == '\t') ++at_;
        std::int64_t number = 0;
        std::size_t digits = 0;
        for (; is_digit(peek()) && digits < 11; ++digits, ++at_) number = number * 10 + (peek() - '0');
        while (peek() == ' ' || peek() == '\t' || peek() == '\r') ++at_;
        const bool valid = digits > 0 && !is_digit(peek()) && number >= 1 && number <= max_line && (at_ == text_.size() || peek() == '\n');
        while (at_ < text_.size() && text_[at_] != '\n') ++at_;
        if (!valid) return invalid(where, Problem::line_directive, text_.substr(start, at_ - start));
        // The newline after the directive starts line number.
        line_ = static_cast<std::uint32_t>(number - 1);
        return std::nullopt;
    }

    Token token() {
        const Location where = here();
        const char c = text_[at_];
        if (starts_identifier(c)) return word(where);
        if (is_digit(c) || (c == '.' && is_digit(peek(1)))) return number(where);
        if (c == '"') return string(where);
        if (c == '\'') return character(where);
        if (c == '#') return directive(where);
        for (const Spelling& spelling : punctuation) {
            if (text_.substr(at_).starts_with(spelling.text)) {
                at_ += spelling.text.size();
                return Token{.kind = spelling.kind, .where = where, .text = spelling.text};
            }
        }
        return invalid(where, Problem::byte, text_.substr(at_++, 1));
    }

    Token word(Location where) {
        const std::size_t start = at_;
        while (at_ < text_.size() && continues_identifier(text_[at_])) ++at_;
        const std::string_view text = text_.substr(start, at_ - start);
        if (text.size() > max_identifier) return invalid(where, Problem::identifier_length, text);
        if ((peek() == '"' || peek() == '\'') && (text == "L" || text == "u" || text == "U" || text == "u8")) return invalid(where, Problem::wide, text);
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
    // A malformed number is skipped with the letters, digits and points that follow it.
    Token number(Location where) {
        const std::size_t start = at_;
        const auto rest = [&](Problem problem) {
            while (continues_identifier(peek()) || peek() == '.') ++at_;
            return invalid(where, problem, text_.substr(start, at_ - start));
        };
        const bool hex = peek() == '0' && (peek(1) == 'x' || peek(1) == 'X');
        bool real = false;
        if (hex) {
            at_ += 2;
            while (digit_value(peek()) < 16) ++at_;
            if (at_ == start + 2) return rest(Problem::hex_digits);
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
                if (!is_digit(peek())) return rest(Problem::exponent_digits);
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
            if (at_ - start <= max_number) return invalid(where, Problem::suffix, text_.substr(start, at_ - start));
        }
        token.text = text_.substr(start, at_ - start);
        if (token.text.size() > max_number) return invalid(where, Problem::number_length, token.text);

        if (real) {
            // strtod reads the C locale's decimal point. The program never sets another locale.
            std::array<char, max_number + 1> buffer{};
            digits.copy(buffer.data(), digits.size());
            char* end = nullptr;
            token.real = token.single ? std::strtof(buffer.data(), &end) : std::strtod(buffer.data(), &end);
            if (end != buffer.data() + digits.size() || std::isinf(token.real)) return invalid(where, Problem::range, token.text);
            return token;
        }
        const int base = hex ? 16 : digits.size() > 1 && digits[0] == '0' ? 8 : 10;
        std::uint64_t value = 0;
        for (const char c : digits.substr(hex ? 2 : 0)) {
            if (digit_value(c) >= base) return invalid(where, Problem::octal, digits);
            value = value * base + digit_value(c);
            if (value > 0xFFFFFFFF) return invalid(where, Problem::width, digits);
        }
        token.integer = static_cast<std::int64_t>(value);
        return token;
    }

    // The dialect has no escapes. A string with one, or with a control byte, is skipped to its
    // closing quote, taking a backslash and the byte after it as one, as C reads them.
    Token string(Location where) {
        const std::size_t start = ++at_;
        Problem problem = Problem::none;
        Location found;
        std::string_view byte;
        for (; peek() != '"'; ++at_) {
            if (at_ >= text_.size() || text_[at_] == '\n' || text_[at_] == '\r') {
                if (problem == Problem::none) return invalid(where, Problem::string_line, text_.substr(start, at_ - start));
                break;
            }
            if (text_[at_] == '\\') {
                if (problem == Problem::none) {
                    problem = Problem::escape;
                    found = here();
                }
                if (peek(1) != '\n' && peek(1) != '\r' && at_ + 1 < text_.size()) ++at_;
            } else if (static_cast<unsigned char>(text_[at_]) < 0x20 && text_[at_] != '\t' && problem == Problem::none) {
                problem = Problem::string_byte;
                found = here();
                byte = text_.substr(at_, 1);
            }
        }
        const std::string_view text = text_.substr(start, at_ - start);
        if (peek() == '"') ++at_;
        if (problem != Problem::none) return invalid(found, problem, problem == Problem::string_byte ? byte : text);
        if (text.size() > max_string) return invalid(where, Problem::string_length, text);
        return Token{.kind = Kind::string, .where = where, .text = text};
    }

    // Skipped to its closing quote, or to the end of its line.
    Token character(Location where) {
        const std::size_t start = at_++;
        while (at_ < text_.size() && text_[at_] != '\n' && text_[at_] != '\'') {
            if (text_[at_] == '\\' && at_ + 1 < text_.size() && text_[at_ + 1] != '\n') ++at_;
            ++at_;
        }
        if (peek() == '\'') ++at_;
        return invalid(where, Problem::character, text_.substr(start, at_ - start));
    }

    // Skipped to the end of its line, and of the next while a line ends in a backslash.
    Token directive(Location where) {
        const std::size_t start = at_;
        for (;;) {
            while (at_ < text_.size() && text_[at_] != '\n') ++at_;
            std::size_t last = at_;
            while (last > start && text_[last - 1] == '\r') --last;
            if (at_ == text_.size() || last == start || text_[last - 1] != '\\') break;
            new_line();
        }
        return invalid(where, Problem::directive, text_.substr(start, at_ - start));
    }

    std::string_view file_;
    std::string_view text_;
    Lexing lexing_;
    std::size_t at_ = 0;
    std::size_t line_start_ = 0;
    std::uint32_t line_ = 1;
};
}

std::vector<Token> lex(std::string_view file, std::string_view source, Lexing lexing) { return Lexer(file, source, lexing).tokens(); }

std::string describe(const Token& token) {
    const std::string text(token.text);
    switch (token.problem) {
    case Problem::none: break;
    case Problem::comment: return "a comment is not closed";
    case Problem::string_line: return "a string literal is not closed on its line";
    case Problem::escape: return "escape sequences are not supported";
    case Problem::string_byte: return "unexpected byte " + hex_byte(token.text[0]) + " in a string literal";
    case Problem::string_length: return "a string literal is longer than " + std::to_string(max_string) + " bytes";
    case Problem::character: return "character literals are not supported";
    case Problem::directive: return "preprocessor directives are not supported";
    case Problem::byte: {
        const char c = token.text[0];
        if (static_cast<unsigned char>(c) < 0x20 || static_cast<unsigned char>(c) >= 0x7F) return "unexpected byte " + hex_byte(c);
        return std::string("unexpected character '") + c + "'";
    }
    case Problem::identifier_length: return "an identifier is longer than " + std::to_string(max_identifier) + " bytes";
    case Problem::wide: return "wide and Unicode literals are not supported";
    case Problem::hex_digits: return "a hexadecimal number has no digits";
    case Problem::exponent_digits: return "an exponent has no digits";
    case Problem::suffix: return "number '" + text + "' is malformed or has an unsupported suffix";
    case Problem::number_length: return "a number is longer than " + std::to_string(max_number) + " characters";
    case Problem::range: return "number '" + text + "' is out of range";
    case Problem::octal: return "number '" + text + "' has a digit that is not octal";
    case Problem::width: return "number '" + text + "' does not fit in 32 bits";
    case Problem::line_directive: return "a #line directive takes a line number from 1 to " + std::to_string(max_line);
    }
    return "invalid token";
}
}
