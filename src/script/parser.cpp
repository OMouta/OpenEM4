#include "content/files.hpp"
#include "content/packed.hpp"
#include "script/lexer.hpp"
#include "script/syntax.hpp"
#include <algorithm>
#include <cstdio>
#include <map>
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
        while (!at(Kind::end)) item(result);
        return result;
    }

    // The engine's rewrite of a script, as a .pscript holds it (inventory section 3):
    //   namespace _<file><hex> { const int PROCESS_ID=<n>;
    //   ... the script, each object Name : Base written as
    //   class CLASS_Name :  public  Base { public: ... CLASS_Name() : Base("CLASS_Name", "Name") { ... } ... };
    //   CLASS_Name Name;
    //   };
    // read back into the tree the script itself gives, with what the rewrite adds kept in rewrite.
    Script rewrite(Rewrite& rewrite) {
        rewrite_ = &rewrite;
        Script result{.file = std::string(file_), .items = {}};
        if (!(at(Kind::unsupported) && peek().text == "namespace")) fail_expected("the rewrite's 'namespace'");
        take();
        const Token& space = expect(Kind::identifier, "the namespace's name");
        if (space.text != rewrite.space) fail(space, "the namespace '" + std::string(space.text) + "' is not '" + rewrite.space + "', which the payload names");
        expect(Kind::left_brace, "'{'");
        expect(Kind::const_, "'const int PROCESS_ID'");
        expect(Kind::int_, "'int PROCESS_ID'");
        if (!(at(Kind::identifier) && peek().text == "PROCESS_ID")) fail_expected("'PROCESS_ID'");
        take();
        expect(Kind::assign, "'='");
        const Token& id = expect(Kind::integer, "a number");
        if (id.integer > 0x7FFFFFFF) fail(id, "PROCESS_ID " + std::string(id.text) + " does not fit in an int");
        rewrite.process_id = static_cast<std::int32_t>(id.integer);
        expect(Kind::semicolon, "';'");
        while (!at(Kind::right_brace)) {
            if (at(Kind::end)) fail_expected("'}' closing the namespace");
            if (!instance()) item(result);
        }
        const Token& close = take();
        accept(Kind::semicolon);
        if (!at(Kind::end)) fail_expected("the end of the rewrite");
        for (const Rewrite::Object& object : rewrite.objects) {
            if (object.instance.line == 0) fail(close, "the rewrite makes no instance of 'CLASS_" + object.name + "'");
        }
        return result;
    }

private:
    // A file-scope item.
    void item(Script& result) {
        if (accept(Kind::semicolon)) return;  // An empty declaration. 14 files have them.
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

    // CLASS_<name> <name>; after an object's class: the rewrite's one global instance of it.
    bool instance() {
        if (!(at(Kind::identifier) && peek().text.starts_with("CLASS_") && at(Kind::identifier, 1) && at(Kind::semicolon, 2))) return false;
        const Token& type = take();
        const Token& name = take();
        take();
        const auto object = std::ranges::find(rewrite_->objects, type.text.substr(6), &Rewrite::Object::name);
        if (object == rewrite_->objects.end()) fail(type, "'" + std::string(type.text) + "' is not a class of the rewrite");
        if (name.text != object->name) fail(name, "the instance of '" + std::string(type.text) + "' is named '" + std::string(name.text) + "', not '" + object->name + "'");
        if (object->instance.line != 0) fail(type, "the rewrite makes a second instance of '" + std::string(type.text) + "'");
        object->instance = type.where;
        return true;
    }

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
            if (rewrite_) accept(Kind::public_);  // class CLASS_Name :  public  Base
            result.base = expect(Kind::identifier, "a base class").text;
        }
        written_ = name.text;
        object_ = nullptr;
        if (rewrite_ && keyword == Kind::class_ && name.text.starts_with("CLASS_") && name.text.size() > 6) {
            // The rewrite's form of object Name : Base.
            result.kind = ClassKind::object;
            result.name = name.text.substr(6);
            if (std::ranges::find(rewrite_->objects, result.name, &Rewrite::Object::name) != rewrite_->objects.end()) {
                fail(name, "the rewrite declares '" + std::string(name.text) + "' twice");
            }
            object_ = &rewrite_->objects.emplace_back(Rewrite::Object{.name = result.name, .instance = {}, .base_call = false});
        }
        expect(Kind::left_brace, "'{'");
        while (!accept(Kind::right_brace)) member(result);
        expect(Kind::semicolon, "';'");
        object_ = nullptr;
        return result;
    }

    // The rewrite's call of the base class's constructor, : Base("CLASS_Name", "Name"), after the
    // constructor's parentheses.
    void base_call(const Class& owner) {
        take();
        const Token& base = expect(Kind::identifier, "the base class");
        if (base.text != owner.base) fail(base, "the constructor calls '" + std::string(base.text) + "', not the base class '" + owner.base + "'");
        expect(Kind::left_paren, "'('");
        const Token& written = expect(Kind::string, "the class's name");
        expect(Kind::comma, "','");
        const Token& name = expect(Kind::string, "the object's name");
        expect(Kind::right_paren, "')'");
        if (written.text != written_ || name.text != owner.name) {
            fail(written, "the base call passes \"" + std::string(written.text) + "\" and \"" + std::string(name.text) + "\", not \"" + std::string(written_) + "\" and \"" + owner.name + "\"");
        }
        object_->base_call = true;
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
            // Two destructors name another class (inventory section 2). The name is kept as written,
            // except that the rewrite's ~CLASS_Name is the script's ~Name.
            const Token& name = expect(Kind::identifier, "a destructor name");
            Function destructor{.where = name.where, .kind = FunctionKind::destructor, .name = std::string(name.text)};
            if (object_ && name.text == written_) destructor.name = owner.name;
            no_parameters("destructor");
            function_body(destructor);
            owner.methods.push_back(std::move(destructor));
            return;
        }
        if (at(Kind::identifier) && at(Kind::left_paren, 1)) {
            const Token& name = take();
            Function function{.where = name.where, .name = std::string(name.text)};
            if (name.text == written_) {
                function.kind = FunctionKind::constructor;
                function.name = owner.name;
                no_parameters("constructor");
                // The rewrite's base call. In one mod's rewrite it fell inside a // comment
                // (inventory section 3), so a constructor may lack it.
                if (object_ && at(Kind::colon)) base_call(owner);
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
            function.error = BodyError{.where = error.where, .message = error.message, .tokens = 0};
            at_ = start;
            std::uint64_t hash = 14695981039346656037u;  // FNV-1a over each token's kind and text.
            const auto mix = [&](unsigned char byte) { hash = (hash ^ byte) * 1099511628211u; };
            for (std::size_t open_braces = 0;;) {
                const Token& token = take();
                // Nothing after an unclosed comment can close the body.
                if (token.kind == Kind::invalid && token.problem == Problem::comment) fail(token, {});
                if (token.kind == Kind::end) fail(open, "the body of '" + function.name + "' is not closed");
                mix(static_cast<unsigned char>(token.kind));
                for (const char c : token.text) mix(static_cast<unsigned char>(c));
                mix(0);
                if (token.kind == Kind::left_brace) ++open_braces;
                if (token.kind == Kind::right_brace && --open_braces == 0) {
                    function.end = token.where;
                    function.error->tokens = hash;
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
        // Mission 9's Start writes `mHotel = (OpenHouse*)obj);`, one ')' too many before the ';'
        // (inventory section 2), and the original runs that mission. The ')' is skipped there and
        // nowhere else. Chosen without evidence; probe 47 in inventory section 8.
        if (at(Kind::right_paren) && at(Kind::semicolon, 1)) take();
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
            } else if (const std::size_t i = at(Kind::const_) ? 1 : 0; is_builtin(peek(i).kind) && at(Kind::identifier, i + 1) && at(Kind::colon, i + 2)) {
                // Mission d01's OnTrigger writes `const char NAME_TRIGGER_HALFWAY:` after a
                // `break` where `case NAME_TRIGGER_HALFWAY:` was meant (inventory section 2). It is
                // read as the declaration it spells, with ':' for ';', and not as a label, so the
                // block after it is never reached. Chosen without evidence; probe 47 in inventory
                // section 8.
                Variable variable{.where = peek(i + 1).where, .name = std::string(peek(i + 1).text), .type = {}};
                variable.type.is_const = accept(Kind::const_);
                variable.type.builtin = type_name().builtin;
                take();
                take();
                Declaration declaration;
                declaration.variables.push_back(std::move(variable));
                result.body.push_back(Statement{label.where, std::move(declaration)});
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
        const Token* negation = nullptr;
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
                // Mission 8's OnTimer writes `v.!IsCivilCar()` for `!v.IsCivilCar()` (inventory
                // section 2). A '!' after the member operator negates the rest of the chain.
                // Chosen without evidence; probe 47 in inventory section 8.
                if (!negation && at(Kind::bang) && at(Kind::identifier, 1)) negation = &take();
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
        if (negation) {
            result = Expression{negation->where, Unary{UnaryOp::logical_not, box(std::move(result))}};
            set_height(*negation, ++height);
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
    Rewrite* rewrite_ = nullptr;  // Set while reading a rewrite.
    std::string_view written_;      // The class being read, as written: its constructor's name.
    Rewrite::Object* object_ = nullptr;  // The rewrite's object being read, if it is one.
};
}

Error::Error(std::string file_name, Location location, std::string text)
    : content::Error(file_name + ":" + std::to_string(location.line) + ":" + std::to_string(location.column) + ": " + text),
      file(std::move(file_name)), where(location), message(std::move(text)) {}

Script parse_script(std::string file, std::span<const std::byte> source) {
    std::vector<Token> tokens = lex(file, std::string_view(reinterpret_cast<const char*>(source.data()), source.size()));
    return Parser(file, std::move(tokens)).script();
}

namespace {
// The largest payload a .pscript may declare: the text limit and room for the two names. The
// installed rewrites inflate to at most 123 KB, 9.8 times their packed size.
constexpr std::size_t max_payload = (4 << 20) + 8192;

std::uint32_t u32_at(std::span<const std::byte> data, std::size_t at) {
    std::uint32_t value = 0;
    for (std::size_t i = 0; i < 4; ++i) value |= std::to_integer<std::uint32_t>(data[at + i]) << (8 * i);
    return value;
}

bool printable(std::string_view text) {
    return std::ranges::all_of(text, [](char c) { return c >= 0x20 && c < 0x7F; });
}

bool is_hex(char c) { return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }

char lower(char c) { return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c; }
}

Rewrite read_rewrite(std::string file, std::span<const std::byte> data) {
    const auto refuse = [&](const std::string& message) { throw content::Error(file + ": " + message); };
    // The container: the 20-byte header and one zlib stream (inventory section 5).
    if (!content::is_packed(data) || data.size() < 20) refuse("not a packed file");
    if (u32_at(data, 8) > max_payload) refuse("the header declares " + std::to_string(u32_at(data, 8)) + " bytes, more than a rewritten script may hold");
    const std::vector<std::byte> payload = content::reading(file, [&] { return content::inflate_packed(data); });

    // The payload: four bytes, then three fields of a 32-bit length and that many bytes.
    Rewrite rewrite;
    if (payload.size() < 4) refuse("the payload is shorter than its first four bytes");
    rewrite.tag = u32_at(payload, 0);
    std::size_t at = 4;
    std::string_view fields[3];
    constexpr const char* names[]{"the source path", "the namespace's name", "the text"};
    for (std::size_t i = 0; i < 3; ++i) {
        if (payload.size() - at < 4) refuse("the payload ends before the length of " + std::string(names[i]));
        const std::uint32_t length = u32_at(payload, at);
        at += 4;
        if (length > payload.size() - at) refuse(std::string(names[i]) + " is " + std::to_string(length) + " bytes, and " + std::to_string(payload.size() - at) + " remain");
        fields[i] = std::string_view(reinterpret_cast<const char*>(payload.data() + at), length);
        at += length;
    }
    if (at != payload.size()) refuse(std::to_string(payload.size() - at) + " bytes follow the text");

    // mod:Scripts/Game/Mission/1.script622f5 and _1622f5.
    const std::string_view path = fields[0];
    if (!printable(path) || !printable(fields[1])) refuse("the source path or the namespace's name holds a byte that is not printable ASCII");
    std::size_t digits = 0;
    while (digits < path.size() && is_hex(path[path.size() - 1 - digits])) ++digits;
    // The suffix starts after .script; the last letter of "script" is no hex digit.
    const std::string_view source = path.substr(0, path.size() - digits);
    std::string extension(source.substr(source.size() - std::min<std::size_t>(source.size(), 7)));
    std::ranges::transform(extension, extension.begin(), lower);
    if (digits == 0 || extension != ".script") refuse("the source path '" + std::string(path) + "' is not a .script name and a hex string");
    rewrite.source = source;
    rewrite.suffix = path.substr(source.size());
    const std::size_t slash = source.find_last_of("/\\:");
    const std::string_view stem = source.substr(slash == std::string_view::npos ? 0 : slash + 1, source.size() - 7 - (slash == std::string_view::npos ? 0 : slash + 1));
    rewrite.space = fields[1];
    if (rewrite.space != "_" + std::string(stem) + rewrite.suffix) refuse("the namespace's name '" + rewrite.space + "' is not '_" + std::string(stem) + rewrite.suffix + "'");

    const std::string_view text = fields[2];
    rewrite.text_bytes = text.size();
    std::vector<Token> tokens = lex(file, text, Lexing::rewrite);
    rewrite.script = Parser(file, std::move(tokens)).rewrite(rewrite);
    return rewrite;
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

namespace script {
namespace {
// Spells a tree in prefix form without locations, so that two copies of a declaration compare.
std::string spell(const Expression& expression);
std::string spell(const Statement& statement);

template <typename Items>
std::string spell_all(const Items& items) {
    std::string text;
    for (const auto& item : items) text += (text.empty() ? "" : " ") + spell(item);
    return text;
}

std::string spell(const Expression& expression) {
    constexpr const char* unary[]{"!", "-", "&", "*", "++", "--", "post++", "post--"};
    constexpr const char* binary[]{"||", "&&", "|", "&", "==", "!=", "<", ">", "<=", ">=", "+", "-", "*", "/", "%"};
    constexpr const char* assign[]{"=", "+=", "-=", "*=", "/=", "%=", "&=", "|="};
    const auto& node = expression.node;
    if (const auto* x = std::get_if<IntegerLiteral>(&node)) return std::to_string(x->value);
    if (const auto* x = std::get_if<FloatLiteral>(&node)) {
        char text[64];
        std::snprintf(text, sizeof text, "%a%s", x->value, x->single ? "f" : "");
        return text;
    }
    if (const auto* x = std::get_if<StringLiteral>(&node)) return '"' + x->bytes + '"';  // A literal holds no quote.
    if (const auto* x = std::get_if<BoolLiteral>(&node)) return x->value ? "true" : "false";
    if (const auto* x = std::get_if<Name>(&node)) return x->scope.empty() ? x->name : x->scope + "::" + x->name;
    if (const auto* x = std::get_if<Unary>(&node)) return std::string("(") + unary[static_cast<int>(x->op)] + " " + spell(*x->operand) + ")";
    if (const auto* x = std::get_if<Binary>(&node)) return std::string("(") + binary[static_cast<int>(x->op)] + " " + spell(*x->left) + " " + spell(*x->right) + ")";
    if (const auto* x = std::get_if<Assign>(&node)) return std::string("(") + assign[static_cast<int>(x->op)] + " " + spell(*x->target) + " " + spell(*x->value) + ")";
    if (const auto* x = std::get_if<Conditional>(&node)) return "(? " + spell(*x->condition) + " " + spell(*x->then) + " " + spell(*x->otherwise) + ")";
    if (const auto* x = std::get_if<Call>(&node)) return "(call " + spell(*x->callee) + " " + spell_all(x->arguments) + ")";
    if (const auto* x = std::get_if<Member>(&node)) return std::string(x->arrow ? "(-> " : "(. ") + spell(*x->object) + " " + x->name + ")";
    if (const auto* x = std::get_if<Subscript>(&node)) return "([] " + spell(*x->array) + " " + spell(*x->index) + ")";
    if (const auto* x = std::get_if<Cast>(&node)) return std::string(x->reinterpret ? "(reinterpret_cast " : "(cast ") + to_string(x->type) + " " + spell(*x->operand) + ")";
    return "(delete " + spell(*std::get<Delete>(node).operand) + ")";
}

std::string spell(const Variable& variable) {
    std::string text = to_string(variable.type) + " " + variable.name;
    for (const auto& size : variable.dimensions) text += size ? "[" + spell(*size) + "]" : "[]";
    if (const auto* value = std::get_if<Expression>(&variable.initializer)) text += " = " + spell(*value);
    if (const auto* list = std::get_if<BraceList>(&variable.initializer)) text += " = {" + spell_all(list->items) + "}";
    if (const auto* arguments = std::get_if<Arguments>(&variable.initializer)) text += "(" + spell_all(arguments->items) + ")";
    return text;
}

std::string spell(const Declaration& declaration) {
    std::string text = declaration.is_static ? "(static" : "(decl";
    for (const Variable& variable : declaration.variables) text += " " + spell(variable) + ";";
    return text + ")";
}

std::string spell(const Statement& statement) {
    const auto& node = statement.node;
    if (std::holds_alternative<Empty>(node)) return ";";
    if (const auto* x = std::get_if<Block>(&node)) return "{" + spell_all(x->statements) + "}";
    if (const auto* x = std::get_if<ExpressionStatement>(&node)) return spell(x->expression) + ";";
    if (const auto* x = std::get_if<Declaration>(&node)) return spell(*x);
    if (const auto* x = std::get_if<If>(&node)) {
        std::string text = "(if";
        for (const Branch& branch : x->branches) text += " " + spell(branch.condition) + " " + spell(*branch.body);
        return text + (x->otherwise ? " else " + spell(*x->otherwise) : "") + ")";
    }
    if (const auto* x = std::get_if<While>(&node)) return "(while " + spell(x->condition) + " " + spell(*x->body) + ")";
    if (const auto* x = std::get_if<For>(&node)) {
        return "(for " + (x->init ? spell(*x->init) : "_") + " " + (x->condition ? spell(*x->condition) : "_") + " " + (x->step ? spell(*x->step) : "_") + " " +
               spell(*x->body) + ")";
    }
    if (const auto* x = std::get_if<Switch>(&node)) {
        std::string text = "(switch " + spell(x->subject);
        for (const Case& label : x->cases) text += label.value ? " (case " + spell(*label.value) + " " + std::to_string(label.first) + ")" : " (default " + std::to_string(label.first) + ")";
        return text + " " + spell_all(x->body) + ")";
    }
    if (std::holds_alternative<Break>(node)) return "break";
    if (std::holds_alternative<Continue>(node)) return "continue";
    const Return& result = std::get<Return>(node);
    return result.value ? "(return " + spell(*result.value) + ")" : "return";
}

std::string spell(const Enum& declaration) {
    std::string text = "(enum " + declaration.name;
    for (const Enumerator& enumerator : declaration.enumerators) text += " " + enumerator.name + (enumerator.value ? "=" + spell(*enumerator.value) : "");
    return text + ")";
}

// "OnTimer(const char*, float)", "~Mission01()": a function as Difference::what names it.
std::string signature(const Function& function) {
    std::string text = (function.kind == FunctionKind::destructor ? "~" : "") + function.name + "(";
    for (const Variable& parameter : function.parameters) text += (&parameter == &function.parameters.front() ? "" : ", ") + to_string(parameter.type);
    return text + ")";
}

std::string spell_head(const Function& function) {
    std::string text = std::to_string(static_cast<int>(function.kind)) + " " + (function.result ? to_string(*function.result) : "-") + " " + function.name + "(";
    for (const Variable& parameter : function.parameters) text += spell(parameter) + ",";
    return text + ")";
}

std::string spell_function(const Function& function) {
    if (function.error) return spell_head(function) + " unparsed " + function.error->message + " " + std::to_string(function.error->tokens);
    return spell_head(function) + " {" + spell_all(function.body) + "}";
}

struct Entry {
    std::string key;
    std::string content;
    Location where;
    const Function* function = nullptr;
};

std::vector<Entry> entries_of(const Script& script) {
    std::vector<Entry> entries;
    std::map<std::string, int> seen;
    const auto add = [&](std::string key, std::string content, Location where, const Function* function) {
        if (const int count = ++seen[key]; count > 1) key += " #" + std::to_string(count);
        entries.push_back({std::move(key), std::move(content), where, function});
    };
    const auto enum_key = [](const Enum& declaration, int& anonymous) { return declaration.name.empty() ? "enum #" + std::to_string(++anonymous) : "enum " + declaration.name; };
    int anonymous = 0, statements = 0;
    for (const Item& item : script.items) {
        if (const auto* owner = std::get_if<Class>(&item)) {
            constexpr const char* kinds[]{"object ", "class ", "struct "};
            add(kinds[static_cast<int>(owner->kind)] + owner->name, owner->base, owner->where, nullptr);
            int inner = 0;
            for (const Declaration& fields : owner->fields) {
                for (const Variable& field : fields.variables) add(owner->name + "::" + field.name, (fields.is_static ? "static " : "") + spell(field), field.where, nullptr);
            }
            for (const Enum& declaration : owner->enums) add(owner->name + "::" + enum_key(declaration, inner), spell(declaration), declaration.where, nullptr);
            for (const Function& method : owner->methods) add(owner->name + "::" + signature(method), spell_function(method), method.where, &method);
        } else if (const auto* function = std::get_if<Function>(&item)) {
            add("function " + signature(*function), spell_function(*function), function->where, function);
        } else if (const auto* declaration = std::get_if<Enum>(&item)) {
            add(enum_key(*declaration, anonymous), spell(*declaration), declaration->where, nullptr);
        } else {
            const Statement& statement = std::get<Statement>(item);
            if (const auto* globals = std::get_if<Declaration>(&statement.node)) {
                for (const Variable& variable : globals->variables) add("global " + variable.name, (globals->is_static ? "static " : "") + spell(variable), variable.where, nullptr);
            } else {
                add("statement #" + std::to_string(++statements), spell(statement), statement.where, nullptr);
            }
        }
    }
    return entries;
}

// Where two versions of a declaration first differ: for functions with the same head, the first
// statement of their bodies that differs, or the closing brace of the shorter.
std::pair<Location, Location> first_difference(const Entry& script, const Entry& rewrite) {
    const Function* a = script.function;
    const Function* b = rewrite.function;
    if (!a || !b || a->error || b->error || spell_head(*a) != spell_head(*b)) return {script.where, rewrite.where};
    std::size_t i = 0;
    while (i < a->body.size() && i < b->body.size() && spell(a->body[i]) == spell(b->body[i])) ++i;
    return {i < a->body.size() ? a->body[i].where : a->end, i < b->body.size() ? b->body[i].where : b->end};
}
}

std::vector<Difference> compare(const Script& script, const Script& rewrite) {
    const std::vector<Entry> ours = entries_of(script);
    const std::vector<Entry> theirs = entries_of(rewrite);
    std::map<std::string_view, const Entry*> by_key;
    for (const Entry& entry : theirs) by_key.emplace(entry.key, &entry);
    std::vector<Difference> differences;
    for (const Entry& entry : ours) {
        const auto found = by_key.find(entry.key);
        if (found == by_key.end()) {
            differences.push_back({Difference::Kind::only_script, entry.key, entry.where, std::nullopt});
            continue;
        }
        const Entry& other = *found->second;
        by_key.erase(found);
        if (entry.content != other.content) {
            const auto [here, there] = first_difference(entry, other);
            differences.push_back({Difference::Kind::differs, entry.key, here, there});
        } else if (entry.where.line != other.where.line) {
            differences.push_back({Difference::Kind::moved, entry.key, entry.where, other.where});
        }
    }
    for (const Entry& entry : theirs) {
        if (!by_key.contains(entry.key)) continue;
        // The rewrite gives an object without a constructor an empty one (inventory section 3).
        const bool added = entry.function && entry.function->kind == FunctionKind::constructor && !entry.function->error && entry.function->body.empty();
        differences.push_back({added ? Difference::Kind::added : Difference::Kind::only_rewrite, entry.key, std::nullopt, entry.where});
    }
    return differences;
}
}
