#pragma once
#include "content/error.hpp"
#include <cstddef>
#include <cstdint>
#include <memory>
#include <optional>
#include <span>
#include <string>
#include <variant>
#include <vector>

// The syntax tree of an EM4 script, in the dialect plan/OpenEM4-Script-Inventory.md describes.
namespace script {
// Lines and columns count from 1. A column counts bytes, so a tab is one column.
struct Location {
    std::uint32_t line = 0;
    std::uint32_t column = 0;
    bool operator==(const Location&) const = default;
};

// Script text the front end rejects. what() reads "file:line:column: message".
struct Error : content::Error {
    Error(std::string file, Location where, std::string message);
    std::string file;
    Location where;
    std::string message;
};

// A name, qualified by one class or engine scope as in Game::GetTime, or not.
struct Name {
    std::string scope;  // Empty when unqualified.
    std::string name;
};

// The builtin types the installed scripts declare.
enum class Builtin : std::uint8_t { none, void_, bool_, char_, short_, unsigned_short, int_, float_, double_ };

struct Type {
    Builtin builtin = Builtin::none;
    Name name;  // The class, struct or enum when builtin is none.
    bool is_const = false;
    bool pointer = false;
    bool reference = false;
};

struct Expression;

struct IntegerLiteral {
    std::int64_t value = 0;
};
struct FloatLiteral {
    double value = 0;
    bool single = false;  // Written with an f suffix. value is then a float's.
};
struct StringLiteral {
    std::string bytes;  // As written, in Windows-1252. The dialect has no escapes.
};
struct BoolLiteral {
    bool value = false;
};

enum class UnaryOp : std::uint8_t { logical_not, negate, address_of, dereference, pre_increment, pre_decrement, post_increment, post_decrement };
struct Unary {
    UnaryOp op;
    std::unique_ptr<Expression> operand;
};

enum class BinaryOp : std::uint8_t {
    logical_or, logical_and, bit_or, bit_and, equal, not_equal, less, greater, less_equal, greater_equal,
    add, subtract, multiply, divide, remainder
};
struct Binary {
    BinaryOp op;
    std::unique_ptr<Expression> left, right;
};

enum class AssignOp : std::uint8_t { assign, add, subtract, multiply, divide, remainder, bit_and, bit_or };
struct Assign {
    AssignOp op;
    std::unique_ptr<Expression> target, value;
};

struct Conditional {
    std::unique_ptr<Expression> condition, then, otherwise;
};
// A method call is a call whose callee is a Member. Vector(1, 2, 3) is a call of the type's name.
struct Call {
    std::unique_ptr<Expression> callee;
    std::vector<Expression> arguments;
};
struct Member {
    std::unique_ptr<Expression> object;
    std::string name;
    bool arrow = false;  // -> rather than .
};
struct Subscript {
    std::unique_ptr<Expression> array, index;
};
// (T)e, or reinterpret_cast<T>(e) when reinterpret is set.
struct Cast {
    Type type;
    std::unique_ptr<Expression> operand;
    bool reinterpret = false;
};
struct Delete {
    std::unique_ptr<Expression> operand;
};

// Parentheses leave no node. An expression is located at its operator, a call at its '(', a
// member access at the member's name, and anything else at its first token.
struct Expression {
    Location where;
    std::variant<IntegerLiteral, FloatLiteral, StringLiteral, BoolLiteral, Name, Unary, Binary, Assign, Conditional, Call, Member,
                 Subscript, Cast, Delete>
        node;
};

struct Statement;

struct BraceList {
    std::vector<Expression> items;
};
struct Arguments {
    std::vector<Expression> items;
};

// A variable, field or parameter.
struct Variable {
    Location where;  // The name.
    std::string name;
    Type type;
    // One entry per [ ]: the size, or nothing for [] sized by the initializer.
    std::vector<std::optional<Expression>> dimensions;
    // Nothing, = e, = { ... }, or the arguments of Vehicle v(Caller).
    std::variant<std::monostate, Expression, BraceList, Arguments> initializer;
};

struct Declaration {
    bool is_static = false;
    std::vector<Variable> variables;
};

struct Empty {};
struct Block {
    std::vector<Statement> statements;
};
struct ExpressionStatement {
    Expression expression;
};
struct Branch {
    Expression condition;
    std::unique_ptr<Statement> body;
};
// if, its else if branches in order, and its else.
struct If {
    std::vector<Branch> branches;
    std::unique_ptr<Statement> otherwise;  // Null without an else.
};
struct While {
    Expression condition;
    std::unique_ptr<Statement> body;
};
struct For {
    std::unique_ptr<Statement> init;  // A Declaration or an ExpressionStatement, or null.
    std::optional<Expression> condition, step;
    std::unique_ptr<Statement> body;
};
// A case or default label. Labels stand directly in their switch's braces.
struct Case {
    Location where;
    std::optional<Expression> value;  // Absent for default.
    std::size_t first = 0;            // The index in the switch body of the statement after the label.
};
struct Switch {
    Expression subject;
    std::vector<Statement> body;
    std::vector<Case> cases;  // In source order.
};
struct Break {};
struct Continue {};
struct Return {
    std::optional<Expression> value;
};

// A statement is located at its first token.
struct Statement {
    Location where;
    std::variant<Empty, Block, ExpressionStatement, Declaration, If, While, For, Switch, Break, Continue, Return> node;
};

// A function body that does not parse. A call to the function fails with this location and
// message; the rest of the file still loads (inventory section 2, syntax errors).
struct BodyError {
    Location where;
    std::string message;
    std::uint64_t tokens = 0;  // A hash of the body's tokens as written, so that two copies of it compare.
};

enum class FunctionKind : std::uint8_t { function, constructor, destructor };

struct Function {
    Location where;  // The name.
    Location end;    // The brace that closes the body.
    FunctionKind kind = FunctionKind::function;
    std::string name;  // A destructor's as written after '~', which may name another class.
    std::optional<Type> result;  // Absent for constructors, destructors and methods written without one.
    std::vector<Variable> parameters;
    std::vector<Statement> body;
    std::optional<BodyError> error;  // Set when the body does not parse. body is then empty.
};

struct Enumerator {
    Location where;
    std::string name;
    std::optional<Expression> value;
};
struct Enum {
    Location where;    // The name, or the keyword if there is none.
    std::string name;  // Empty if anonymous.
    std::vector<Enumerator> enumerators;
};

enum class ClassKind : std::uint8_t { object, class_, struct_ };

// object Name : Base { ... }; also class Name : Base and struct Name.
struct Class {
    Location where;  // The name.
    ClassKind kind = ClassKind::object;
    std::string name;
    std::string base;  // Empty for a struct.
    std::vector<Declaration> fields;
    std::vector<Function> methods;
    std::vector<Enum> enums;
};

// A file-scope item. Statements are global declarations, and the statements one mod runs at
// file scope (inventory section 2).
using Item = std::variant<Class, Function, Enum, Statement>;

struct Script {
    std::string file;
    std::vector<Item> items;  // In source order.
};

// Reads a script. file names it in errors. Throws Error for text outside the dialect. A function
// body that does not parse is kept with its error instead. No tree is deeper than a few hundred
// levels, so code that walks one recursively stays within a thread's stack.
Script parse_script(std::string file, std::span<const std::byte> source);

// A type as a declaration spells it, such as "const char*" or "Mission::MissionScoring*".
std::string to_string(const Type& type);

// A .pscript file: the engine's rewrite of a mission script in the packed container (inventory
// sections 3 and 5), read back into the dialect's tree. Which of a script and its rewrite the
// original runs is open (inventory section 8, probe 1); nothing here loads a rewrite to run it.
struct Rewrite {
    std::uint32_t tag = 0;        // The payload's first four bytes, little-endian. Their meaning is open.
    std::string source;           // The logical path of the script it was made from, as the payload spells it.
    std::string suffix;           // The hex digits after that path, which also end the namespace's name.
    std::string space;            // The namespace: '_', the source's base name and the suffix.
    std::int32_t process_id = 0;  // The PROCESS_ID the rewrite declares first.
    std::size_t text_bytes = 0;   // Of the rewritten text.
    // Each object the rewrite makes a class CLASS_<name> of.
    struct Object {
        std::string name;        // As the script names it.
        Location instance;       // The one global instance, CLASS_<name> <name>;.
        bool base_call = false;  // Its constructor passes "CLASS_<name>" and "<name>" to the base's.
    };
    std::vector<Object> objects;
    // The text with the rewrite undone: each class CLASS_<name> is object <name> again, with its
    // constructor and destructor named so; the namespace, PROCESS_ID and instances are taken out.
    // Locations are the script's where the rewrite's #line directives give them.
    Script script;
};

// Reads a .pscript. file names it in errors. Throws content::Error for a container or payload
// that is not laid out as the installed files are, and Error for text that is not the rewrite of
// a script in the dialect. A function body that does not parse is kept with its error.
Rewrite read_rewrite(std::string file, std::span<const std::byte> data);

// A way a rewrite differs from the script it was made from, comparing declarations by content and
// then by line.
struct Difference {
    enum class Kind : std::uint8_t {
        differs,       // In both, with other content. For a function, the first statement that differs.
        only_script,   // Not in the rewrite.
        only_rewrite,  // Not in the script.
        added,         // The empty constructor the rewrite gives an object that has none.
        moved,         // The same content on another line.
    };
    Kind kind;
    std::string what;  // Such as "global NAME_SOUND" or "Mission01::OnTimer(const char*, float)".
    std::optional<Location> script, rewrite;
};
std::vector<Difference> compare(const Script& script, const Script& rewrite);
}
