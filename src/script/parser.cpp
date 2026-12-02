#include "script/lexer.hpp"
#include "script/syntax.hpp"
#include <algorithm>
#include <utility>

namespace script {
namespace {
// How deeply statements and parenthesized or prefixed expressions may nest, and how tall an
// expression tree may grow. The parser, the tree's destructor and an interpreter all recurse
// through them, so hostile input fails here instead of overflowing a stack. The installed
// scripts reach depth 23 and height 21.
constexpr std::size_t max_depth = 128, max_height = 256;

constexpr std::pair<std::string_view, Builtin> builtins[]{
    {"void", Builtin::void_}, {"bool", Builtin::bool_},   {"char", Builtin::char_},   {"short", Builtin::short_},
    {"unsigned short", Builtin::unsigned_short},         {"int", Builtin::int_},     {"float", Builtin::float_},
    {"double", Builtin::double_},
};

bool is_builtin(Kind kind) {
    switch (kind) {
    case Kind::void_:
    case Kind::bool_:
    case Kind::char_:
    case Kind::short_:
    case Kind::int_:
    case Kind::float_:
    case Kind::double_:
    case Kind::unsigned_: return true;
    default: return false;
    }
}

std::optional<AssignOp> assign_operator(Kind kind) {
    switch (kind) {
    case Kind::assign: return AssignOp::assign;
    case Kind::plus_assign: return AssignOp::add;
    case Kind::minus_assign: return AssignOp::subtract;
    case Kind::star_assign: return AssignOp::multiply;
    case Kind::slash_assign: return AssignOp::divide;
    case Kind::percent_assign: return AssignOp::remainder;
    case Kind::amp_assign: return AssignOp::bit_and;
    case Kind::pipe_assign: return AssignOp::bit_or;
    default: return std::nullopt;
    }
}

struct Operator {
    BinaryOp op;
    int precedence;      // Higher binds tighter, as in C++.
    std::size_t tokens;  // 2 for "< =" written with a space.
};

std::unique_ptr<Expression> box(Expression&& expression) { return std::make_unique<Expression>(std::move(expression)); }
std::unique_ptr<Statement> box(Statement&& statement) { return std::make_unique<Statement>(std::move(statement)); }

enum class Scope { file, member, local };

class Parser {
public:
    Parser(std::string_view file, std::vector<Token> tokens) : file_(file), tokens_(std::move(tokens)) {}

    Script script() {
        Script result{.file = std::string(file_), .items = {}};
        while (!at(Kind::end)) {
            if (accept(Kind::semicolon)) continue;  // An empty declaration. 14 files have them.
            if (at(Kind::object) || at(Kind::class_) || at(Kind::struct_) || capitalised_object()) {
                result.items.emplace_back(class_definition());
            } else if (at(Kind::enum_)) {
                result.items.emplace_back(enumeration());
                expect(Kind::semicolon, "';'");
            } else if (starts_declaration()) {
                std::variant<Function, Statement> item = declaration_or_function(Scope::file);
                if (Function* function = std::get_if<Function>(&item)) result.items.emplace_back(std::move(*function));
                else result.items.emplace_back(std::get<Statement>(std::move(item)));
            } else {
                // A statement at file scope: one mod fills a global array with 20 of them
                // (inventory section 2).
                result.items.emplace_back(statement());
            }
        }
        return result;
    }

private:
    // Counts how deeply the parser has recursed into statements and expressions.
    class Depth {
    public:
        explicit Depth(Parser& parser) : parser_(parser) {
            if (parser_.depth_ == max_depth) parser_.fail(parser_.peek(), "nesting is deeper than " + std::to_string(max_depth) + " levels");
            ++parser_.depth_;
        }
        ~Depth() { --parser_.depth_; }
        Depth(const Depth&) = delete;
        Depth& operator=(const Depth&) = delete;

    private:
        Parser& parser_;
    };

    const Token& peek(std::size_t ahead = 0) const { return tokens_[std::min(at_ + ahead, tokens_.size() - 1)]; }
    bool at(Kind kind, std::size_t ahead = 0) const { return peek(ahead).kind == kind; }
    const Token& take() {
        const Token& token = tokens_[at_];
        if (token.kind != Kind::end) ++at_;
        return token;
    }
    bool accept(Kind kind) {
        if (!at(kind)) return false;
        take();
        return true;
    }
    const Token& expect(Kind kind, std::string_view what) {
        if (!at(kind)) fail_expected(what);
        return take();
    }

    // A parse stops at an invalid token without consuming it, so whatever stops there reports the
    // token's own problem.
    [[noreturn]] void fail(const Token& token, std::string message) const {
        if (token.kind == Kind::invalid) throw Error(std::string(file_), token.where, describe(token));
        throw Error(std::string(file_), token.where, std::move(message));
    }
    // Names the token if the dialect never uses it, so that a construct outside the dialect is
    // reported as such rather than as a misplaced token.
    [[noreturn]] void fail_expected(std::string_view what) const {
        const Token& token = peek();
        if (token.kind == Kind::unsupported) fail(token, "'" + std::string(token.text) + "' is not supported");
        const std::string found = token.kind == Kind::end      ? "the end of the file"
                                  : token.kind == Kind::string ? "a string literal"
                                                               : "'" + std::string(token.text) + "'";
        fail(token, "expected " + std::string(what) + ", found " + found);
    }
    void set_height(const Token& token, std::size_t height) {
        if (height > max_height) fail(token, "an expression is more than " + std::to_string(max_height) + " levels deep");
        height_ = height;
    }

    // `Object` for `object`, in 3 files (inventory section 2).
    bool capitalised_object() const { return at(Kind::identifier) && peek().text == "Object" && at(Kind::identifier, 1) && at(Kind::colon, 2); }

    Class class_definition() {
        const Kind keyword = take().kind;
        const Token& name = expect(Kind::identifier, "a name");
        Class result{.where = name.where,
                     .kind = keyword == Kind::struct_ ? ClassKind::struct_ : keyword == Kind::class_ ? ClassKind::class_ : ClassKind::object,
                     .name = std::string(name.text)};
        if (result.kind != ClassKind::struct_) {
            expect(Kind::colon, "':'");
            result.base = expect(Kind::identifier, "a base class").text;
        }
        expect(Kind::left_brace, "'{'");
        while (!accept(Kind::right_brace)) member(result);
        expect(Kind::semicolon, "';'");
        return result;
    }

    void member(Class& owner) {
        if (accept(Kind::semicolon)) return;
        // Access specifiers, in one file. They change nothing the interpreter does.
        if ((at(Kind::public_) || at(Kind::protected_)) && at(Kind::colon, 1)) {
            at_ += 2;
            return;
        }
        if (at(Kind::enum_)) {
            owner.enums.push_back(enumeration());
            expect(Kind::semicolon, "';'");
            return;
        }
        if (accept(Kind::tilde)) {
            // Two destructors name another class (inventory section 2). The name is kept as written.
            const Token& name = expect(Kind::identifier, "a destructor name");
            Function destructor{.where = name.where, .kind = FunctionKind::destructor, .name = std::string(name.text)};
            no_parameters("destructor");
            function_body(destructor);
            owner.methods.push_back(std::move(destructor));
            return;
        }
        if (at(Kind::identifier) && at(Kind::left_paren, 1)) {
            const Token& name = take();
            Function function{.where = name.where, .name = std::string(name.text)};
            if (name.text == owner.name) {
                function.kind = FunctionKind::constructor;
                no_parameters("constructor");
                if (at(Kind::colon)) fail(peek(), "constructor initializer lists are not supported");
            } else {
                // A method written without a return type: mission 9's OnContact and LA mission 6's
                // constructor misnamed Mission06 (inventory section 2).
                function.parameters = parameters();
            }
            function_body(function);
            owner.methods.push_back(std::move(function));
            return;
        }
        if (!starts_declaration()) fail_expected("a member");
        std::variant<Function, Statement> item = declaration_or_function(Scope::member);
        if (Function* function = std::get_if<Function>(&item)) owner.methods.push_back(std::move(*function));
        else owner.fields.push_back(std::get<Declaration>(std::move(std::get<Statement>(item).node)));
    }

    void no_parameters(const char* what) {
        expect(Kind::left_paren, "'('");
        if (!at(Kind::right_paren)) fail(peek(), std::string(what) + " parameters are not supported");
        take();
    }

    Enum enumeration() {
        Enum result{.where = take().where};
        if (at(Kind::identifier)) {
            result.where = peek().where;
            result.name = take().text;
        }
        expect(Kind::left_brace, "'{'");
        while (!at(Kind::right_brace)) {
            const Token& name = expect(Kind::identifier, "an enumerator");
            Enumerator enumerator{.where = name.where, .name = std::string(name.text)};
            if (accept(Kind::assign)) enumerator.value = conditional();
            result.enumerators.push_back(std::move(enumerator));
            if (!accept(Kind::comma)) break;
        }
        expect(Kind::right_brace, "'}'");
        return result;
    }

    // Whether a declaration starts here rather than an expression. The parser has no table of
    // type names. Two names in a row (Vehicle v, Mission::MissionScoring s), or a name, '*' or
    // '&' and a name followed by what ends a declarator (GameObject *obj =), start one.
    bool starts_declaration() const {
        const Kind kind = peek().kind;
        if (kind == Kind::const_ || kind == Kind::static_ || is_builtin(kind)) return true;
        if (kind != Kind::identifier) return false;
        const std::size_t i = at(Kind::scope, 1) && at(Kind::identifier, 2) ? 3 : 1;
        if (at(Kind::identifier, i)) return true;
        if (!(at(Kind::star, i) || at(Kind::amp, i)) || !at(Kind::identifier, i + 1)) return false;
        switch (peek(i + 2).kind) {
        case Kind::assign:
        case Kind::semicolon:
        case Kind::comma:
        case Kind::left_bracket:
        case Kind::left_paren: return true;
        default: return false;
        }
    }

    // Variables, or at file and member scope a function definition.
    std::variant<Function, Statement> declaration_or_function(Scope scope) {
        const Token& first = peek();
        Declaration declaration;
        bool is_const = false;
        for (;;) {
            if (accept(Kind::static_)) declaration.is_static = true;
            else if (accept(Kind::const_)) is_const = true;
            else break;
        }
        Type base = type_name();
        base.is_const = is_const;
        do {
            Variable variable = declarator(base);
            if (scope != Scope::local && declaration.variables.empty() && at(Kind::left_paren)) {
                if (declaration.is_static) fail(first, "static functions are not supported");
                return function(std::move(variable));
            }
            dimensions(variable);
            if (accept(Kind::assign)) {
                if (at(Kind::left_brace)) variable.initializer = brace_list();
                else variable.initializer = assignment();
            } else if (scope == Scope::local && accept(Kind::left_paren)) {
                std::size_t height = 0;
                variable.initializer = Arguments{arguments(height)};
            }
            declaration.variables.push_back(std::move(variable));
        } while (accept(Kind::comma));
        expect(Kind::semicolon, "';'");
        return Statement{.where = first.where, .node = std::move(declaration)};
    }

    Type type_name() {
        const Token& first = peek();
        Type type;
        if (!is_builtin(first.kind)) {
            if (!at(Kind::identifier)) fail_expected("a type");
            type.name = name();
            return type;
        }
        std::string spelled(take().text);
        if (is_builtin(peek().kind)) spelled += " " + std::string(take().text);
        const auto found = std::ranges::find(builtins, spelled, &std::pair<std::string_view, Builtin>::first);
        if (found == std::end(builtins) || is_builtin(peek().kind)) fail(first, "type '" + spelled + (is_builtin(peek().kind) ? " ..." : "") + "' is not supported");
        type.builtin = found->second;
        return type;
    }

    Name name() {
        Name result{.scope = {}, .name = std::string(expect(Kind::identifier, "a name").text)};
        if (at(Kind::scope) && at(Kind::identifier, 1)) {
            take();
            result.scope = std::move(result.name);
            result.name = take().text;
            if (at(Kind::scope)) fail(peek(), "names with more than one '::' are not supported");
        }
        return result;
    }

    // The pointer or reference mark and the name.
    Variable declarator(const Type& base) {
        Variable variable{.type = base};
        if (accept(Kind::star)) {
            variable.type.pointer = true;
            if (at(Kind::star)) fail(peek(), "pointers to pointers are not supported");
        }
        if (at(Kind::amp)) {
            if (variable.type.pointer) fail(peek(), "references to pointers are not supported");
            take();
            variable.type.reference = true;
        }
        const Token& name = expect(Kind::identifier, "a name");
        variable.where = name.where;
        variable.name = name.text;
        return variable;
    }

    void dimensions(Variable& variable) {
        while (accept(Kind::left_bracket)) {
            if (accept(Kind::right_bracket)) {
                variable.dimensions.emplace_back();
                continue;
            }
            variable.dimensions.emplace_back(full_expression());
            expect(Kind::right_bracket, "']'");
        }
    }

    BraceList brace_list() {
        expect(Kind::left_brace, "'{'");
        BraceList list;
        while (!at(Kind::right_brace)) {
            if (at(Kind::left_brace)) fail(peek(), "nested brace initializers are not supported");
            list.items.push_back(assignment());
            if (!accept(Kind::comma)) break;
        }
        expect(Kind::right_brace, "'}'");
        return list;
    }

    Function function(Variable&& head) {
        Function result{.where = head.where, .name = std::move(head.name), .result = std::move(head.type), .parameters = parameters()};
        function_body(result);
        return result;
    }

    std::vector<Variable> parameters() {
        expect(Kind::left_paren, "'('");
        std::vector<Variable> result;
        if (accept(Kind::right_paren)) return result;
        do {
            const bool is_const = accept(Kind::const_);
            Type type = type_name();
            type.is_const = is_const;
            Variable parameter = declarator(type);
            dimensions(parameter);
            if (at(Kind::assign)) fail(peek(), "default arguments are not supported");
            result.push_back(std::move(parameter));
        } while (accept(Kind::comma));
        expect(Kind::right_paren, "')'");
        return result;
    }

    void function_body(Function& function) {
        if (at(Kind::semicolon)) fail(peek(), "function declarations without a body are not supported");
        const Token& open = expect(Kind::left_brace, "'{'");
        const std::size_t start = at_ - 1;
        try {
            function.body = statements_until_brace();
            function.end = tokens_[at_ - 1].where;
        } catch (const Error& error) {
            // Some installed function bodies do not parse, and the original loaded those files
            // (inventory section 2). The body is skipped to its closing brace and its error kept
            // for a call to report. A lexical error costs only its body as well: no installed
            // script has one, and CINT, which the manual credits, reads a body a statement at a
            // time. Chosen without evidence; probe C in inventory section 2.
            function.body.clear();
            function.error = BodyError{.where = error.where, .message = error.message};
            at_ = start;
            for (std::size_t open_braces = 0;;) {
                const Token& token = take();
                // Nothing after an unclosed comment can close the body.
                if (token.kind == Kind::invalid && token.problem == Problem::comment) fail(token, {});
                if (token.kind == Kind::end) fail(open, "the body of '" + function.name + "' is not closed");
                if (token.kind == Kind::left_brace) ++open_braces;
                if (token.kind == Kind::right_brace && --open_braces == 0) {
                    function.end = token.where;
                    return;
                }
            }
        }
    }

    std::vector<Statement> statements_until_brace() {
        std::vector<Statement> statements;
        while (!accept(Kind::right_brace)) {
            if (at(Kind::end)) fail_expected("'}'");
            statements.push_back(statement());
        }
        return statements;
    }

    Statement statement() {
        const Depth depth(*this);
        const Token& first = peek();
        switch (first.kind) {
        case Kind::left_brace: take(); return {first.where, Block{statements_until_brace()}};
        case Kind::semicolon: take(); return {first.where, Empty{}};
        case Kind::if_: return {first.where, if_statement()};
        case Kind::while_: {
            take();
            Expression condition = parenthesized();
            return {first.where, While{std::move(condition), box(statement())}};
        }
        case Kind::for_: return {first.where, for_statement()};
        case Kind::switch_: return {first.where, switch_statement()};
        case Kind::break_:
            take();
            expect(Kind::semicolon, "';'");
            return {first.where, Break{}};
        case Kind::continue_:
            take();
            expect(Kind::semicolon, "';'");
            return {first.where, Continue{}};
        case Kind::return_: {
            take();
            Return result;
            if (!at(Kind::semicolon)) result.value = full_expression();
            expect(Kind::semicolon, "';'");
            return {first.where, std::move(result)};
        }
        case Kind::case_:
        case Kind::default_: fail(first, "'" + std::string(first.text) + "' is outside the braces of a switch");
        default: break;
        }
        if (starts_declaration()) return std::get<Statement>(declaration_or_function(Scope::local));
        if (at(Kind::identifier) && at(Kind::colon, 1)) fail(first, "labels are not supported");
        Expression expression = full_expression();
        expect(Kind::semicolon, "';'");
        return {first.where, ExpressionStatement{std::move(expression)}};
    }

    Expression parenthesized() {
        expect(Kind::left_paren, "'('");
        Expression expression = full_expression();
        expect(Kind::right_paren, "')'");
        return expression;
    }

    // An else if continues the chain rather than nesting, so that long chains stay shallow.
    If if_statement() {
        If result;
        take();
        do {
            Expression condition = parenthesized();
            result.branches.push_back(Branch{std::move(condition), box(statement())});
            if (!accept(Kind::else_)) return result;
        } while (accept(Kind::if_));
        result.otherwise = box(statement());
        return result;
    }

    For for_statement() {
        take();
        expect(Kind::left_paren, "'('");
        For result;
        const Token& init = peek();
        if (starts_declaration()) {
            result.init = box(std::get<Statement>(declaration_or_function(Scope::local)));
        } else if (!accept(Kind::semicolon)) {
            Expression expression = full_expression();
            expect(Kind::semicolon, "';'");
            result.init = box(Statement{init.where, ExpressionStatement{std::move(expression)}});
        }
        if (!at(Kind::semicolon)) result.condition = full_expression();
        expect(Kind::semicolon, "';'");
        if (!at(Kind::right_paren)) result.step = full_expression();
        expect(Kind::right_paren, "')'");
        result.body = box(statement());
        return result;
    }

    Switch switch_statement() {
        take();
        Switch result{.subject = parenthesized()};
        expect(Kind::left_brace, "'{'");
        while (!accept(Kind::right_brace)) {
            const Token& label = peek();
            if (accept(Kind::case_)) {
                Expression value = conditional();
                expect(Kind::colon, "':'");
                result.cases.push_back(Case{.where = label.where, .value = std::move(value), .first = result.body.size()});
            } else if (accept(Kind::default_)) {
                expect(Kind::colon, "':'");
                result.cases.push_back(Case{.where = label.where, .value = std::nullopt, .first = result.body.size()});
            } else {
                if (at(Kind::end)) fail_expected("'}'");
                result.body.push_back(statement());
            }
        }
        return result;
    }

    // Each expression parser leaves the height of the tree it returns in height_.

    Expression full_expression() {
        Expression expression = assignment();
        if (at(Kind::comma)) fail(peek(), "the comma operator is not supported");
        return expression;
    }

    Expression assignment() {
        const Depth depth(*this);
        Expression target = conditional();
        const std::optional<AssignOp> op = assign_operator(peek().kind);
        if (!op) return target;
        const std::size_t height = height_;
        const Token& token = take();
        Expression value = assignment();
        set_height(token, std::max(height, height_) + 1);
        return {token.where, Assign{*op, box(std::move(target)), box(std::move(value))}};
    }

    Expression conditional() {
        Expression condition = binary(1);
        if (!at(Kind::question)) return condition;
        std::size_t height = height_;
        const Token& question = take();
        Expression then = assignment();
        height = std::max(height, height_);
        expect(Kind::colon, "':'");
        Expression otherwise = assignment();
        set_height(question, std::max(height, height_) + 1);
        return {question.where, Conditional{box(std::move(condition)), box(std::move(then)), box(std::move(otherwise))}};
    }

    std::optional<Operator> binary_operator() const {
        switch (peek().kind) {
        case Kind::or_or: return Operator{BinaryOp::logical_or, 1, 1};
        case Kind::and_and: return Operator{BinaryOp::logical_and, 2, 1};
        case Kind::pipe: return Operator{BinaryOp::bit_or, 3, 1};
        case Kind::amp: return Operator{BinaryOp::bit_and, 4, 1};
        case Kind::equal: return Operator{BinaryOp::equal, 5, 1};
        case Kind::not_equal: return Operator{BinaryOp::not_equal, 5, 1};
        // "<=" and ">=" written with a space, as in "a < = b": 6 files (inventory section 2).
        case Kind::less: return at(Kind::assign, 1) ? Operator{BinaryOp::less_equal, 6, 2} : Operator{BinaryOp::less, 6, 1};
        case Kind::greater: return at(Kind::assign, 1) ? Operator{BinaryOp::greater_equal, 6, 2} : Operator{BinaryOp::greater, 6, 1};
        case Kind::less_equal: return Operator{BinaryOp::less_equal, 6, 1};
        case Kind::greater_equal: return Operator{BinaryOp::greater_equal, 6, 1};
        case Kind::plus: return Operator{BinaryOp::add, 7, 1};
        case Kind::minus: return Operator{BinaryOp::subtract, 7, 1};
        case Kind::star: return Operator{BinaryOp::multiply, 8, 1};
        case Kind::slash: return Operator{BinaryOp::divide, 8, 1};
        case Kind::percent: return Operator{BinaryOp::remainder, 8, 1};
        default: return std::nullopt;
        }
    }

    // Operators of at least min_precedence, grouped from the left.
    Expression binary(int min_precedence) {
        Expression left = unary();
        std::size_t height = height_;
        for (std::optional<Operator> op = binary_operator(); op && op->precedence >= min_precedence; op = binary_operator()) {
            const Token& token = peek();
            at_ += op->tokens;
            Expression right = binary(op->precedence + 1);
            height = std::max(height, height_) + 1;
            set_height(token, height);
            left = Expression{token.where, Binary{op->op, box(std::move(left)), box(std::move(right))}};
        }
        height_ = height;
        return left;
    }

    Expression unary() {
        const Token& token = peek();
        UnaryOp op{};
        switch (token.kind) {
        case Kind::bang: op = UnaryOp::logical_not; break;
        case Kind::minus: op = UnaryOp::negate; break;
        case Kind::amp: op = UnaryOp::address_of; break;
        case Kind::star: op = UnaryOp::dereference; break;
        case Kind::increment: op = UnaryOp::pre_increment; break;
        case Kind::decrement: op = UnaryOp::pre_decrement; break;
        case Kind::plus: fail(token, "unary '+' is not supported");
        case Kind::tilde: fail(token, "operator '~' is not supported");
        case Kind::delete_: {
            const Depth depth(*this);
            take();
            Expression operand = unary();
            set_height(token, height_ + 1);
            return {token.where, Delete{box(std::move(operand))}};
        }
        case Kind::left_paren: return is_cast() ? cast() : postfix();
        default: return postfix();
        }
        const Depth depth(*this);
        take();
        Expression operand = unary();
        set_height(token, height_ + 1);
        return {token.where, Unary{op, box(std::move(operand))}};
    }

    // '(' type ')' before an operand. Without a table of type names, a parenthesized name is a
    // cast only when a name or literal follows it, the one form the installed scripts write:
    // 17 casts such as (State)value, never (State)-value or (State)(value).
    bool is_cast() const {
        std::size_t i = 1;
        const bool is_const = at(Kind::const_, i);
        if (is_const) ++i;
        const bool type_keyword = is_builtin(peek(i).kind);
        if (type_keyword) {
            ++i;
            if (is_builtin(peek(i).kind)) ++i;
        } else if (at(Kind::identifier, i)) {
            ++i;
            if (at(Kind::scope, i) && at(Kind::identifier, i + 1)) i += 2;
        } else {
            return false;
        }
        const bool pointer = at(Kind::star, i);
        if (pointer) ++i;
        if (!at(Kind::right_paren, i)) return false;
        if (is_const || type_keyword || pointer) return true;
        switch (peek(i + 1).kind) {
        case Kind::identifier:
        case Kind::integer:
        case Kind::real:
        case Kind::string:
        case Kind::true_:
        case Kind::false_: return true;
        default: return false;
        }
    }

    Type cast_type() {
        const bool is_const = accept(Kind::const_);
        Type type = type_name();
        type.is_const = is_const;
        if (accept(Kind::star)) {
            type.pointer = true;
            if (at(Kind::star)) fail(peek(), "pointers to pointers are not supported");
        }
        return type;
    }

    Expression cast() {
        const Depth depth(*this);
        const Token& open = take();
        Type type = cast_type();
        expect(Kind::right_paren, "')'");
        Expression operand = unary();
        set_height(open, height_ + 1);
        return {open.where, Cast{std::move(type), box(std::move(operand)), false}};
    }

    Expression postfix() {
        Expression result = primary();
        std::size_t height = height_;
        for (;;) {
            const Token& token = peek();
            if (accept(Kind::left_paren)) {
                std::vector<Expression> items = arguments(height);
                result = Expression{token.where, Call{box(std::move(result)), std::move(items)}};
            } else if (accept(Kind::left_bracket)) {
                Expression index = full_expression();
                height = std::max(height, height_);
                expect(Kind::right_bracket, "']'");
                result = Expression{token.where, Subscript{box(std::move(result)), box(std::move(index))}};
            } else if (accept(Kind::dot) || accept(Kind::arrow)) {
                const Token& name = expect(Kind::identifier, "a member name");
                result = Expression{name.where, Member{box(std::move(result)), std::string(name.text), token.kind == Kind::arrow}};
            } else if (accept(Kind::increment) || accept(Kind::decrement)) {
                const UnaryOp op = token.kind == Kind::increment ? UnaryOp::post_increment : UnaryOp::post_decrement;
                result = Expression{token.where, Unary{op, box(std::move(result))}};
            } else {
                break;
            }
            set_height(token, ++height);
        }
        height_ = height;
        return result;
    }

    // After '(': the arguments and ')'. Raises height to the tallest argument's.
    std::vector<Expression> arguments(std::size_t& height) {
        std::vector<Expression> result;
        if (accept(Kind::right_paren)) return result;
        do {
            result.push_back(assignment());
            height = std::max(height, height_);
        } while (accept(Kind::comma));
        expect(Kind::right_paren, "')'");
        return result;
    }

    Expression primary() {
        const Token& token = peek();
        height_ = 1;
        switch (token.kind) {
        case Kind::integer: take(); return {token.where, IntegerLiteral{token.integer}};
        case Kind::real: take(); return {token.where, FloatLiteral{token.real, token.single}};
        case Kind::string:
            take();
            if (at(Kind::string)) fail(peek(), "adjacent string literals are not supported");
            return {token.where, StringLiteral{std::string(token.text)}};
        case Kind::true_:
        case Kind::false_: take(); return {token.where, BoolLiteral{token.kind == Kind::true_}};
        case Kind::identifier: return {token.where, name()};
        case Kind::left_paren: {
            take();
            Expression inner = full_expression();
            expect(Kind::right_paren, "')'");
            return inner;
        }
        case Kind::reinterpret_cast_: {
            take();
            expect(Kind::less, "'<'");
            Type type = cast_type();
            expect(Kind::greater, "'>'");
            expect(Kind::left_paren, "'('");
            Expression operand = full_expression();
            expect(Kind::right_paren, "')'");
            set_height(token, height_ + 1);
            return {token.where, Cast{std::move(type), box(std::move(operand)), true}};
        }
        default:
            if (is_builtin(token.kind) && at(Kind::left_paren, 1)) fail(token, "functional casts are not supported");
            fail_expected("an expression");
        }
    }

    std::string_view file_;
    std::vector<Token> tokens_;
    std::size_t at_ = 0;
    std::size_t depth_ = 0;
    std::size_t height_ = 0;
};
}

Error::Error(std::string file_name, Location location, std::string text)
    : content::Error(file_name + ":" + std::to_string(location.line) + ":" + std::to_string(location.column) + ": " + text),
      file(std::move(file_name)), where(location), message(std::move(text)) {}

Script parse_script(std::string file, std::span<const std::byte> source) {
    std::vector<Token> tokens = lex(file, std::string_view(reinterpret_cast<const char*>(source.data()), source.size()));
    return Parser(file, std::move(tokens)).script();
}

std::string to_string(const Type& type) {
    std::string text = type.is_const ? "const " : "";
    if (type.builtin == Builtin::none) {
        text += type.name.scope.empty() ? type.name.name : type.name.scope + "::" + type.name.name;
    } else {
        text += std::ranges::find(builtins, type.builtin, &std::pair<std::string_view, Builtin>::second)->first;
    }
    if (type.pointer) text += '*';
    if (type.reference) text += '&';
    return text;
}
}
