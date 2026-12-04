#include "content/files.hpp"
#include "heap.hpp"
#include "script/syntax.hpp"
#include <catch2/catch_test_macros.hpp>
#include <algorithm>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <sstream>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace {
std::span<const std::byte> bytes_of(std::string_view text) { return std::as_bytes(std::span(text.data(), text.size())); }

script::Script parse(std::string_view text) { return script::parse_script("test.script", bytes_of(text)); }

script::Error error_of(std::string_view text) {
    try {
        parse(text);
    } catch (const script::Error& error) {
        return error;
    }
    FAIL("the script parsed: " << text);
    return script::Error("", {}, "");
}

template <typename T, typename Variant>
const T& as(const Variant& variant) {
    const T* value = std::get_if<T>(&variant);
    REQUIRE(value != nullptr);
    return *value;
}

const script::Function& method(const script::Class& owner, std::string_view name) {
    const auto found = std::ranges::find(owner.methods, name, &script::Function::name);
    REQUIRE(found != owner.methods.end());
    return *found;
}

// Spells a tree in prefix form, such as "(+ a (* b c))", so that a test states its shape in one line.
std::string spell(const script::Expression& expression);
std::string spell(const script::Statement& statement);
std::string spell(const script::Variable& variable);
std::string spell(const script::Declaration& declaration);

template <typename Items>
std::string spell_all(const Items& items) {
    std::string text;
    for (const auto& item : items) text += (text.empty() ? "" : " ") + spell(item);
    return text;
}

std::string spell(const script::Expression& expression) {
    using namespace script;
    constexpr const char* unary[]{"!", "-", "&", "*", "++", "--", "post++", "post--"};
    constexpr const char* binary[]{"||", "&&", "|", "&", "==", "!=", "<", ">", "<=", ">=", "+", "-", "*", "/", "%"};
    constexpr const char* assign[]{"=", "+=", "-=", "*=", "/=", "%=", "&=", "|="};
    const auto& node = expression.node;
    if (const auto* x = std::get_if<IntegerLiteral>(&node)) return std::to_string(x->value);
    if (const auto* x = std::get_if<FloatLiteral>(&node)) {
        std::ostringstream text;
        text << x->value << (x->single ? "f" : "");
        return text.str();
    }
    if (const auto* x = std::get_if<StringLiteral>(&node)) return '"' + x->bytes + '"';
    if (const auto* x = std::get_if<BoolLiteral>(&node)) return x->value ? "true" : "false";
    if (const auto* x = std::get_if<Name>(&node)) return x->scope.empty() ? x->name : x->scope + "::" + x->name;
    if (const auto* x = std::get_if<Unary>(&node)) return std::string("(") + unary[static_cast<int>(x->op)] + " " + spell(*x->operand) + ")";
    if (const auto* x = std::get_if<Binary>(&node)) return std::string("(") + binary[static_cast<int>(x->op)] + " " + spell(*x->left) + " " + spell(*x->right) + ")";
    if (const auto* x = std::get_if<Assign>(&node)) return std::string("(") + assign[static_cast<int>(x->op)] + " " + spell(*x->target) + " " + spell(*x->value) + ")";
    if (const auto* x = std::get_if<Conditional>(&node)) return "(? " + spell(*x->condition) + " " + spell(*x->then) + " " + spell(*x->otherwise) + ")";
    if (const auto* x = std::get_if<Call>(&node)) return "(call " + spell(*x->callee) + (x->arguments.empty() ? "" : " " + spell_all(x->arguments)) + ")";
    if (const auto* x = std::get_if<Member>(&node)) return std::string(x->arrow ? "(-> " : "(. ") + spell(*x->object) + " " + x->name + ")";
    if (const auto* x = std::get_if<Subscript>(&node)) return "([] " + spell(*x->array) + " " + spell(*x->index) + ")";
    if (const auto* x = std::get_if<Cast>(&node)) return std::string(x->reinterpret ? "(reinterpret_cast " : "(cast ") + to_string(x->type) + " " + spell(*x->operand) + ")";
    return "(delete " + spell(*as<Delete>(node).operand) + ")";
}

std::string spell(const script::Variable& variable) {
    std::string text = to_string(variable.type) + " " + variable.name;
    for (const auto& size : variable.dimensions) text += size ? "[" + spell(*size) + "]" : "[]";
    if (const auto* value = std::get_if<script::Expression>(&variable.initializer)) text += " = " + spell(*value);
    if (const auto* list = std::get_if<script::BraceList>(&variable.initializer)) text += " = {" + spell_all(list->items) + "}";
    if (const auto* arguments = std::get_if<script::Arguments>(&variable.initializer)) text += "(" + spell_all(arguments->items) + ")";
    return text;
}

std::string spell(const script::Declaration& declaration) {
    std::string text = declaration.is_static ? "(decl static " : "(decl ";
    for (const script::Variable& variable : declaration.variables) text += (&variable == &declaration.variables.front() ? "" : ", ") + spell(variable);
    return text + ")";
}

std::string spell(const script::Statement& statement) {
    using namespace script;
    const auto& node = statement.node;
    if (std::get_if<Empty>(&node)) return ";";
    if (const auto* x = std::get_if<Block>(&node)) return "{" + spell_all(x->statements) + "}";
    if (const auto* x = std::get_if<ExpressionStatement>(&node)) return spell(x->expression);
    if (const auto* x = std::get_if<Declaration>(&node)) return spell(*x);
    if (const auto* x = std::get_if<If>(&node)) {
        std::string text = "(if";
        for (const Branch& branch : x->branches) text += (&branch == &x->branches.front() ? " " : " elif ") + spell(branch.condition) + " " + spell(*branch.body);
        return text + (x->otherwise ? " else " + spell(*x->otherwise) : "") + ")";
    }
    if (const auto* x = std::get_if<While>(&node)) return "(while " + spell(x->condition) + " " + spell(*x->body) + ")";
    if (const auto* x = std::get_if<For>(&node)) {
        return "(for " + (x->init ? spell(*x->init) : "_") + "; " + (x->condition ? spell(*x->condition) : "_") + "; " + (x->step ? spell(*x->step) : "_") + " " +
               spell(*x->body) + ")";
    }
    if (const auto* x = std::get_if<Switch>(&node)) {
        std::string text = "(switch " + spell(x->subject);
        for (std::size_t i = 0; i <= x->body.size(); ++i) {
            for (const Case& label : x->cases) {
                if (label.first == i) text += label.value ? " case " + spell(*label.value) + ":" : " default:";
            }
            if (i < x->body.size()) text += " " + spell(x->body[i]);
        }
        return text + ")";
    }
    if (std::get_if<Break>(&node)) return "break";
    if (std::get_if<Continue>(&node)) return "continue";
    const Return& result = as<Return>(node);
    return result.value ? "(return " + spell(*result.value) + ")" : "return";
}

// Written for these tests. It uses every construct the syntax tree models, and the tolerances.
const std::string authored = std::string(R"(// Authored for the script front-end tests.
/* A block comment over two lines,
   with a byte above 127: )") + "\xE4" + R"( */
const char DUMMY[] = "DummyPatrol";
const int LIMIT = 0x0100;
int gCount = 00;
float gTable[2][3] = {1.f, .5f, 2., 1e30f, 1.5, -3,};
;
enum Phase { PHASE_START, PHASE_RUN = 4, PHASE_DONE, };
enum { FLAG_A = 1, FLAG_B = FLAG_A | 2 };
struct Entry { int id; float weights[4]; };
object Patrol : CommandScript
{
public:
	Entry mEntries[2];
	bool mActive = false;
	enum Mode { MODE_IDLE, MODE_BUSY };
	Patrol() { SetIcon("patr)" + "\xF6" + R"(l"); }
	~Patrol() {}
	;
	bool CheckPossible(GameObject *Caller) { return Caller->IsValid() && !mActive; }
	char *Describe(float &x, int list[], const char *name) { static int calls = 0; calls++; return 0; }
	void PushActions(GameObject *Caller, Actor *Target, int childID)
	{
		Vehicle v(Caller);
		Person p = list.GetObject(0);
		GameObject *obj = Caller;
		Mission::MissionScoring *score;
		if (childID == 1) v.PushActionWait(ACTION_NEWLIST, 1.f);
		else if (childID == 2) { int n = 1; int n = 2; }
		else return;
		if (v.IsValid()) if (obj) Kill(); else Live();
		for (int i = 0; i < 3; i++) continue;
		for (; gCount < LIMIT;) break;
		for (gCount = 0; ; gCount++) ;
		while (!v.IsValid()) { Wait(); }
		switch (childID)
		{
			case 0:
			case 1: obj = 0; break;
			default: int k = 2; return;
		}
		{ int late = 1; }
		late = 2;
	}
};
Object Lifted : CommandScript { Lifted() {} };
class Helpers : CommandScript { int Twice(int v) { return v * 2; } };
object Story : MissionScript
{
	Story() {}
	~Chapter() {}
	OnContact(GameObject *other) {}
	void Broken() { if (gCount) && LIMIT) { return; } }
	void OnTimer(const char *timer, float time)
	{
		switch (timer) { case DUMMY: case "Literal": Game::ExecuteCommand(DUMMY, 0, 0); break; }
	}
	void Precedence(int a, int b, int c, int d)
	{
		a || b && c;
		a + b * c - d;
		a - b - c;
		a - -b;
		a = b = c;
		a ? b : c ? d : a;
		-a[b];
		*a++;
		!!a.Valid();
		(float)a * b;
		a & b == c;
		a | b & c;
		a < b == c > d;
		a % b + c / d;
		a += b * 2;
		a < = b;
		a > = b;
		&a; ++a; --a; a--;
		a -= 1; a *= 2; a /= 2; a %= 3; a &= 1; a |= 2;
		Game::GetTime(a, b, c);
		a->GetPosition().x;
		reinterpret_cast<float*>(a->Parameters[0].pValue);
		(Person*)a;
		(Phase)b;
		Vector(1, 2, 3);
		delete a;
		a = b < c ? b : c;
	}
};
bool OnLoad() { gCount = 1; return true; }
gCount = LIMIT;
)";
}

TEST_CASE("An authored script parses into the tree its constructs describe") {
    using namespace script;
    const Script script = parse(authored);
    REQUIRE(script.file == "test.script");
    REQUIRE(script.items.size() == 13);

    SECTION("globals keep their types, sizes and converted literals") {
        const auto global = [&](std::size_t item) -> const Variable& {
            const Declaration& declaration = as<Declaration>(as<Statement>(script.items[item]).node);
            REQUIRE(declaration.variables.size() == 1);
            return declaration.variables[0];
        };
        REQUIRE(spell(global(0)) == "const char DUMMY[] = \"DummyPatrol\"");
        REQUIRE(global(0).where == Location{4, 12});
        REQUIRE(as<IntegerLiteral>(std::get<Expression>(global(1).initializer).node).value == 256);
        REQUIRE(spell(global(2)) == "int gCount = 0");
        REQUIRE(spell(global(3)) == "float gTable[2][3] = {1f 0.5f 2 1e+30f 1.5 (- 3)}");
        const BraceList& table = as<BraceList>(global(3).initializer);
        REQUIRE(as<FloatLiteral>(table.items[3].node).value == static_cast<double>(1e30f));
        REQUIRE_FALSE(as<FloatLiteral>(table.items[2].node).single);
    }

    SECTION("enums, a struct and the object forms") {
        const Enum& phase = as<Enum>(script.items[4]);
        REQUIRE(phase.name == "Phase");
        REQUIRE(phase.enumerators.size() == 3);
        REQUIRE_FALSE(phase.enumerators[0].value);
        REQUIRE(spell(*phase.enumerators[1].value) == "4");
        const Enum& flags = as<Enum>(script.items[5]);
        REQUIRE(flags.name.empty());
        REQUIRE(spell(*flags.enumerators[1].value) == "(| FLAG_A 2)");

        const Class& entry = as<Class>(script.items[6]);
        REQUIRE(entry.kind == ClassKind::struct_);
        REQUIRE(entry.base.empty());
        REQUIRE(spell(entry.fields[1]) == "(decl float weights[4])");

        const Class& patrol = as<Class>(script.items[7]);
        REQUIRE(patrol.kind == ClassKind::object);
        REQUIRE(patrol.name == "Patrol");
        REQUIRE(patrol.base == "CommandScript");
        REQUIRE(patrol.where == Location{12, 8});
        REQUIRE(spell_all(patrol.fields) == "(decl Entry mEntries[2]) (decl bool mActive = false)");
        REQUIRE(patrol.enums.at(0).name == "Mode");
        REQUIRE(patrol.methods.size() == 5);
        REQUIRE(patrol.methods[0].kind == FunctionKind::constructor);
        REQUIRE(as<StringLiteral>(as<Call>(as<ExpressionStatement>(patrol.methods[0].body[0].node).expression.node).arguments[0].node).bytes == "patr\xF6l");
        REQUIRE(patrol.methods[1].kind == FunctionKind::destructor);
        REQUIRE(patrol.methods[1].name == "Patrol");

        // "Object" for "object", and a class used as a namespace of helpers.
        REQUIRE(as<Class>(script.items[8]).kind == ClassKind::object);
        REQUIRE(as<Class>(script.items[8]).name == "Lifted");
        REQUIRE(as<Class>(script.items[9]).kind == ClassKind::class_);
        REQUIRE(spell_all(method(as<Class>(script.items[9]), "Twice").body) == "(return (* v 2))");
    }

    SECTION("functions keep their signatures") {
        const Class& patrol = as<Class>(script.items[7]);
        const Function& check = method(patrol, "CheckPossible");
        REQUIRE(to_string(*check.result) == "bool");
        REQUIRE(spell(check.parameters[0]) == "GameObject* Caller");
        REQUIRE(spell_all(check.body) == "(return (&& (call (-> Caller IsValid)) (! mActive)))");
        const Function& describe = method(patrol, "Describe");
        REQUIRE(to_string(*describe.result) == "char*");
        REQUIRE(spell(describe.parameters[0]) == "float& x");
        REQUIRE(spell(describe.parameters[1]) == "int list[]");
        REQUIRE(spell(describe.parameters[2]) == "const char* name");
        REQUIRE(spell(describe.body[0]) == "(decl static int calls = 0)");

        const Function& load = as<Function>(script.items[11]);
        REQUIRE(load.name == "OnLoad");
        REQUIRE(spell_all(load.body) == "(= gCount 1) (return true)");
        REQUIRE(load.end == Location{90, 42});
        // A statement at file scope, as one mod writes.
        REQUIRE(spell(as<Statement>(script.items[12])) == "(= gCount LIMIT)");
    }

    SECTION("statements, declarations and the switch") {
        const Function& push = method(as<Class>(script.items[7]), "PushActions");
        const std::vector<std::string> expected{
            "(decl Vehicle v(Caller))",
            "(decl Person p = (call (. list GetObject) 0))",
            "(decl GameObject* obj = Caller)",
            "(decl Mission::MissionScoring* score)",
            // else if continues the chain. The same name declared twice in one block is kept twice.
            "(if (== childID 1) (call (. v PushActionWait) ACTION_NEWLIST 1f) elif (== childID 2) {(decl int n = 1) (decl int n = 2)} else return)",
            // The else belongs to the nearer if.
            "(if (call (. v IsValid)) (if obj (call Kill) else (call Live)))",
            "(for (decl int i = 0); (< i 3); (post++ i) continue)",
            "(for _; (< gCount LIMIT); _ break)",
            "(for (= gCount 0); _; (post++ gCount) ;)",
            "(while (! (call (. v IsValid))) {(call Wait)})",
            "(switch childID case 0: case 1: (= obj 0) break default: (decl int k = 2) return)",
            // A local used after its block, which the scripts rely on, parses as any name does.
            "{(decl int late = 1)}",
            "(= late 2)",
        };
        std::vector<std::string> actual;
        for (const Statement& statement : push.body) actual.push_back(spell(statement));
        REQUIRE(actual == expected);
        const Switch& choice = as<Switch>(push.body[10].node);
        REQUIRE(choice.cases[0].first == 0);
        REQUIRE(choice.cases[1].first == 0);
        REQUIRE(choice.cases[2].first == 2);
        REQUIRE(choice.cases[2].where == Location{41, 4});
    }

    SECTION("operators bind as in C++, with \"< =\" read as \"<=\"") {
        const Function& precedence = method(as<Class>(script.items[10]), "Precedence");
        const std::vector<std::string> expected{
            "(|| a (&& b c))",
            "(- (+ a (* b c)) d)",
            "(- (- a b) c)",
            "(- a (- b))",
            "(= a (= b c))",
            "(? a b (? c d a))",
            "(- ([] a b))",
            "(* (post++ a))",
            "(! (! (call (. a Valid))))",
            "(* (cast float a) b)",
            "(& a (== b c))",
            "(| a (& b c))",
            "(== (< a b) (> c d))",
            "(+ (% a b) (/ c d))",
            "(+= a (* b 2))",
            "(<= a b)",
            "(>= a b)",
            "(& a)", "(++ a)", "(-- a)", "(post-- a)",
            "(-= a 1)", "(*= a 2)", "(/= a 2)", "(%= a 3)", "(&= a 1)", "(|= a 2)",
            "(call Game::GetTime a b c)",
            "(. (call (-> a GetPosition)) x)",
            "(reinterpret_cast float* (. ([] (-> a Parameters) 0) pValue))",
            "(cast Person* a)",
            "(cast Phase b)",
            "(call Vector 1 2 3)",
            "(delete a)",
            "(= a (? (< b c) b c))",
        };
        std::vector<std::string> actual;
        for (const Statement& statement : precedence.body) actual.push_back(spell(statement));
        REQUIRE(actual == expected);
        // An expression is located at its operator, a statement at its first token.
        REQUIRE(precedence.body[1].where == Location{62, 3});
        REQUIRE(as<ExpressionStatement>(precedence.body[1].node).expression.where == Location{62, 13});
    }

    SECTION("a mission keeps its odd members, and a body that does not parse keeps its error") {
        const Class& story = as<Class>(script.items[10]);
        REQUIRE(story.base == "MissionScript");
        REQUIRE(method(story, "Chapter").kind == FunctionKind::destructor);
        const Function& contact = method(story, "OnContact");
        REQUIRE(contact.kind == FunctionKind::function);
        REQUIRE_FALSE(contact.result);
        REQUIRE(spell(contact.parameters[0]) == "GameObject* other");

        const Function& broken = method(story, "Broken");
        REQUIRE(broken.where == Location{54, 7});
        REQUIRE(broken.end == Location{54, 52});
        REQUIRE(broken.body.empty());
        REQUIRE(broken.error);
        REQUIRE(broken.error->where == Location{54, 30});
        REQUIRE(broken.error->message == "expected an expression, found '&&'");

        const Function& timer = method(story, "OnTimer");
        REQUIRE_FALSE(timer.error);
        REQUIRE(spell_all(timer.body) == "(switch timer case DUMMY: case \"Literal\": (call Game::ExecuteCommand DUMMY 0 0) break)");
    }
}

TEST_CASE("Lines end at LF or CRLF, columns count bytes, and bytes above 127 stay as written") {
    using namespace script;
    const Script script = parse("// \xFC\r\nconst char A[] = \"\xE4\";\n\tint\r\n  b = 1;");
    REQUIRE(script.items.size() == 2);
    const Variable& a = as<Declaration>(as<Statement>(script.items[0]).node).variables[0];
    REQUIRE(a.where == Location{2, 12});
    REQUIRE(as<StringLiteral>(std::get<Expression>(a.initializer).node).bytes == "\xE4");
    REQUIRE(as<Statement>(script.items[1]).where == Location{3, 2});
    REQUIRE(as<Declaration>(as<Statement>(script.items[1]).node).variables[0].where == Location{4, 3});
}

TEST_CASE("A body that does not parse is kept with its error, and the functions around it load") {
    using namespace script;
    const Script script = parse("void f() { switch (a) { case 1: break; } default: return; }\n"
                                "int g() { return 1; }\n"
                                "void h() { if (a) { goto done; } }\n");
    const Function& f = as<Function>(script.items[0]);
    REQUIRE(f.error->where == Location{1, 42});
    REQUIRE(f.error->message == "'default' is outside the braces of a switch");
    REQUIRE(f.end == Location{1, 59});
    REQUIRE_FALSE(as<Function>(script.items[1]).error);
    REQUIRE(spell_all(as<Function>(script.items[1]).body) == "(return 1)");
    const Function& h = as<Function>(script.items[2]);
    REQUIRE(h.error->where == Location{3, 21});
    REQUIRE(h.error->message == "'goto' is not supported");
}

// Missions 8, 9 and d01 each hold one fault in a body the original runs (inventory section 2).
// Each is read in the one form the mission writes, and the same mistake elsewhere still fails.
TEST_CASE("The faults of missions 8, 9 and d01 parse as they are read, and nothing wider does") {
    using namespace script;
    const Script script = parse("void f() { if (v.IsValid() && v.!IsCivilCar()) return; }\n"
                                "void g() { x = (OpenHouse*)obj); }\n"
                                "void h() { switch (t) { case A: break; const char B: { x = 1; } break; } }\n");
    REQUIRE(spell_all(as<Function>(script.items[0]).body) == "(if (&& (call (. v IsValid)) (! (call (. v IsCivilCar)))) return)");
    REQUIRE(spell_all(as<Function>(script.items[1]).body) == "(= x (cast OpenHouse* obj))");
    REQUIRE(spell_all(as<Function>(script.items[2]).body) == "(switch t case A: break (decl const char B) {(= x 1)} break)");

    const Script others = parse("void f() { v.!(x); }\n"
                                "void g() { if (a) && b) return; }\n"
                                "void h() { return x); }\n"
                                "void k() { const char B: }\n");
    REQUIRE(as<Function>(others.items[0]).error->message == "expected a member name, found '!'");
    REQUIRE(as<Function>(others.items[1]).error->message == "expected an expression, found '&&'");
    REQUIRE(as<Function>(others.items[2]).error->message == "expected ';', found ')'");
    REQUIRE(as<Function>(others.items[3]).error->message == "expected ';', found ':'");
}

TEST_CASE("A lexical error in a function body costs only that function, and lexing goes on after it") {
    using namespace script;
    // Several bodies hold a brace inside the text that is rejected, which skipping the body to its
    // closing brace must not count.
    struct Case {
        std::string body;
        std::uint32_t column;
        std::string message;
    };
    const std::vector<Case> cases{
        {"char c = '{';", 11, "character literals are not supported"},
        {"char c = '\\'';", 11, "character literals are not supported"},
        {"Log(\"a\\\"{\");", 8, "escape sequences are not supported"},
        {"Log(\"{ not closed);", 6, "a string literal is not closed on its line"},
        {"Log(\"\x01{\");", 7, "unexpected byte 0x01 in a string literal"},
        {"Log(\"" + std::string(5000, 'x') + "{\");", 6, "a string literal is longer than 4096 bytes"},
        {"#define OPEN {", 2, "preprocessor directives are not supported"},
        {"#define OPEN \\\r\n {", 2, "preprocessor directives are not supported"},
        {"int x = 1 @ 2;", 12, "unexpected character '@'"},
        {"int \xE4x = 1;", 6, "unexpected byte 0xE4"},
        {"int " + std::string(300, 'a') + " = 1;", 6, "an identifier is longer than 256 bytes"},
        {"Log(L\"wide {\");", 6, "wide and Unicode literals are not supported"},
        {"float f = 1.5d;", 12, "number '1.5d' is malformed or has an unsupported suffix"},
        {"int x = 0xg;", 10, "a hexadecimal number has no digits"},
        {"float f = 1e+;", 12, "an exponent has no digits"},
        {"int x = 09;", 10, "number '09' has a digit that is not octal"},
        {"int x = 4294967296;", 10, "number '4294967296' does not fit in 32 bits"},
        {"float f = 1e99f;", 12, "number '1e99f' is out of range"},
        {"int x = " + std::string(70, '1') + ";", 10, "a number is longer than 64 characters"},
    };
    for (const Case& expected : cases) {
        INFO(expected.body.substr(0, 40));
        const Script script = parse("int Before() { return 1; }\nobject Patrol : CommandScript\n{\n\tvoid Broken() {\n\t" + expected.body +
                                    "\n\t\treturn;\n\t}\n\tint After() { return 2; }\n};\nint Last() { return 3; }\n");
        REQUIRE(script.items.size() == 3);
        CHECK_FALSE(as<Function>(script.items[0]).error);
        const Class& patrol = as<Class>(script.items[1]);
        const Function& broken = method(patrol, "Broken");
        REQUIRE(broken.error);
        CHECK(broken.error->where == Location{5, expected.column});
        CHECK(broken.error->message == expected.message);
        CHECK(spell_all(method(patrol, "After").body) == "(return 2)");
        CHECK(spell_all(as<Function>(script.items[2]).body) == "(return 3)");
    }
    // Nothing after an unclosed comment can close the body, so the file is rejected.
    const Error open = error_of("void f() { int a; /* never closed\n}\n");
    CHECK(open.where == Location{1, 19});
    CHECK(open.message == "a comment is not closed");
}

TEST_CASE("Text outside the dialect is rejected with the file, line, column and what was expected") {
    struct Case {
        std::string source;
        script::Location where;
        std::string message;
    };
    const std::vector<Case> cases{
        {"const int A = 1\nconst int B = 2;", {2, 1}, "expected ';', found 'const'"},
        {"int a; /* never closed", {1, 8}, "a comment is not closed"},
        {"const char A[] = \"abc;\nint b;", {1, 18}, "a string literal is not closed on its line"},
        {"int c = 'x';", {1, 9}, "character literals are not supported"},
        {"const char A[] = \"a\\nb\";", {1, 20}, "escape sequences are not supported"},
        {"#include \"x.script\"", {1, 1}, "preprocessor directives are not supported"},
        {"int a;\ngoto done;", {2, 1}, "'goto' is not supported"},
        {"int a = 1 << 2;", {1, 11}, "'<<' is not supported"},
        {"int a = b ^ c;", {1, 11}, "'^' is not supported"},
        {"int x = +1;", {1, 9}, "unary '+' is not supported"},
        {"object A : CommandScript { A() {} }", {1, 36}, "expected ';', found the end of the file"},
        {"void f() { int a;", {1, 10}, "the body of 'f' is not closed"},
        {"void f();", {1, 9}, "function declarations without a body are not supported"},
        {"a = 1, b = 2;", {1, 6}, "the comma operator is not supported"},
        {"int x = 4294967296;", {1, 9}, "number '4294967296' does not fit in 32 bits"},
        {"int x = 09;", {1, 9}, "number '09' has a digit that is not octal"},
        {"float x = 1.5d;", {1, 11}, "number '1.5d' is malformed or has an unsupported suffix"},
        {"int \xE4x;", {1, 5}, "unexpected byte 0xE4"},
        {"int " + std::string(300, 'a') + ";", {1, 5}, "an identifier is longer than 256 bytes"},
        {"void f(GameObject **p) {}", {1, 20}, "pointers to pointers are not supported"},
        {"unsigned int x;", {1, 1}, "type 'unsigned int' is not supported"},
        // Hostile nesting fails before it can exhaust the stack.
        {"int x = " + std::string(200, '(') + "1" + std::string(200, ')') + ";", {1, 137}, "nesting is deeper than 128 levels"},
        {"int x = a" + [] { std::string terms; for (int i = 0; i < 300; ++i) terms += "+a"; return terms; }() + ";", {1, 520},
         "an expression is more than 256 levels deep"},
        {std::string(5 << 20, ' '), {1, 1}, "the script is larger than 4 MiB"},
    };
    for (const Case& expected : cases) {
        INFO(expected.source.substr(0, 80));
        const script::Error error = error_of(expected.source);
        CHECK(error.file == "test.script");
        CHECK(error.where == expected.where);
        CHECK(error.message == expected.message);
    }
    REQUIRE(std::string(error_of("int x = 09;").what()) == "test.script:1:9: number '09' has a digit that is not octal");
}

TEST_CASE("Every truncated or altered authored script parses or is rejected within a bounded heap") {
    // Tokens and the tree take room in proportion to the text: 53 bytes for each byte of the whole
    // authored script at its peak.
    constexpr std::size_t per_byte = 128;
    const std::span<const std::byte> input = bytes_of(authored);
    REQUIRE(sweep(input, heap_for(input, per_byte), [](std::span<const std::byte> data) { script::parse_script("sweep.script", data); }) == "");
}

namespace {
// An authored mission, written for these tests, and its rewrite in the form the installed
// .pscript files hold (inventory section 3): script lines end in CRLF, the lines the rewrite adds in LF.
std::string crlf(std::string_view text) {
    std::string result;
    for (const char c : text) result += c == '\n' ? std::string("\r\n") : std::string(1, c);
    return result;
}

const std::string drill = crlf(R"(// An authored mission, written for the rewrite tests.
const char TIMER_CHECK[] = "Check";
const float INTERVAL = 2.5f;
enum Stage { STAGE_START, STAGE_END };

object Drill : MissionScript
{
	int mStage;
	Drill()
	{
		mStage = STAGE_START;
	}
	~Drill() {}
	void Start() { Mission::StartSingleTimer(TIMER_CHECK, INTERVAL); }
	void OnTimer(const char *timer, float time)
	{
		if (timer == TIMER_CHECK) mStage = STAGE_END;
	}
	void Broken() { if (mStage) && 1) {} }
};
)");

// The rewrite of a script in drill's shape, with members as given after the field.
std::string rewritten(std::string_view members, std::string_view space = "_drill5f1a") {
    return "namespace " + std::string(space) + " { const int PROCESS_ID=98;\n" + crlf(R"(// An authored mission, written for the rewrite tests.
const char TIMER_CHECK[] = "Check";
const float INTERVAL = 2.5f;
enum Stage { STAGE_START, STAGE_END };

)") + "#line 6\n" + crlf("class CLASS_Drill :  public  MissionScript\n") + "{\npublic:\n#line 7\n\r\n" + crlf("\tint mStage;\n") + std::string(members) +
           crlf("};\n") + "\nCLASS_Drill Drill;\n#line 21\n\n};\n";
}

const std::string drill_members = "\tCLASS_Drill()\r\n : MissionScript(\"CLASS_Drill\", \"Drill\")\t{\r\n" + crlf(R"(		mStage = STAGE_START;
	}
	~CLASS_Drill() {}
	void Start() { Mission::StartSingleTimer(TIMER_CHECK, INTERVAL); }
	void OnTimer(const char *timer, float time)
	{
		if (timer == TIMER_CHECK) mStage = STAGE_END;
	}
	void Broken() { if (mStage) && 1) {} }
)");

void u32(std::string& out, std::uint32_t value) {
    for (int i = 0; i < 4; ++i) out += static_cast<char>((value >> (8 * i)) & 0xFF);
}

// The payload: four bytes, then the source path with its hex suffix, the namespace and the text,
// each after its 32-bit length.
std::string payload(std::string_view text, std::string_view source = "mod:Scripts/Game/Mission/drill.script5f1a", std::string_view space = "_drill5f1a") {
    std::string out;
    u32(out, 0x12345678);
    for (const std::string_view field : {source, space, text}) {
        u32(out, static_cast<std::uint32_t>(field.size()));
        out += field;
    }
    return out;
}

// The packed container around a payload, as the installed .pscript files have it: the header and
// one deflate stream that stops without a checksum. One stored block needs no compressor.
std::vector<std::byte> packed(std::string_view payload) {
    std::string out;
    for (const std::uint32_t value : {0x1337C0D3u, 1u, static_cast<std::uint32_t>(payload.size()), 0u, 0xECC83F2Cu}) u32(out, value);
    out += "\x78\x01\x01";
    const auto size = static_cast<std::uint16_t>(payload.size());
    out += static_cast<char>(size & 0xFF);
    out += static_cast<char>(size >> 8);
    out += static_cast<char>(~size & 0xFF);
    out += static_cast<char>((~size >> 8) & 0xFF);
    out += payload;
    const auto bytes = std::as_bytes(std::span(out.data(), out.size()));
    return {bytes.begin(), bytes.end()};
}

script::Rewrite read(std::string_view text) { return script::read_rewrite("drill.pscript", packed(payload(text))); }

std::string spell(const script::Difference& difference) {
    constexpr const char* kinds[]{"differs", "only in script", "only in rewrite", "added", "moved"};
    const auto at = [](const std::optional<script::Location>& where) {
        return where ? std::to_string(where->line) + ":" + std::to_string(where->column) : std::string("-");
    };
    return std::string(kinds[static_cast<int>(difference.kind)]) + " " + difference.what + " " + at(difference.script) + " " + at(difference.rewrite);
}

std::vector<std::string> differences(const script::Script& script, const script::Script& rewrite) {
    std::vector<std::string> lines;
    for (const script::Difference& difference : script::compare(script, rewrite)) lines.push_back(spell(difference));
    return lines;
}
}

TEST_CASE("A .pscript is read back into the script's tree, and differs from its script only by the lines its first line shifts") {
    using namespace script;
    const Rewrite rewrite = read(rewritten(drill_members));
    CHECK(rewrite.tag == 0x12345678);
    CHECK(rewrite.source == "mod:Scripts/Game/Mission/drill.script");
    CHECK(rewrite.suffix == "5f1a");
    CHECK(rewrite.space == "_drill5f1a");
    CHECK(rewrite.process_id == 98);
    CHECK(rewrite.text_bytes == rewritten(drill_members).size());
    REQUIRE(rewrite.objects.size() == 1);
    CHECK(rewrite.objects[0].name == "Drill");
    CHECK(rewrite.objects[0].instance == Location{22, 1});
    CHECK(rewrite.objects[0].base_call);

    // object Drill again, its constructor and destructor named so, at the script's lines.
    const Class& object = as<Class>(rewrite.script.items[3]);
    CHECK(object.kind == ClassKind::object);
    CHECK(object.name == "Drill");
    CHECK(object.base == "MissionScript");
    CHECK(object.where == Location{6, 7});
    CHECK(method(object, "Drill").kind == FunctionKind::constructor);
    CHECK(method(object, "Drill").where == Location{9, 2});
    CHECK(spell_all(method(object, "Drill").body) == "(= mStage STAGE_START)");
    CHECK(method(object, "Drill").end == Location{12, 2});
    CHECK(method(object, "OnTimer").where == Location{15, 7});
    REQUIRE(method(object, "Broken").error);
    CHECK(method(object, "Broken").error->where == Location{19, 30});

    const Script script = parse(drill);
    // Before the first #line, each line is the script's line after it.
    CHECK(differences(script, rewrite.script) == std::vector<std::string>{
              "moved global TIMER_CHECK 2:12 3:12",
              "moved global INTERVAL 3:13 4:13",
              "moved enum Stage 4:6 5:6",
          });
    // An unparsed body compares by its tokens.
    const std::string other = rewritten(std::string(drill_members).replace(drill_members.find("&& 1)"), 5, "&& 2)"));
    CHECK(differences(script, read(other).script).back() == "differs Drill::Broken() 19:7 19:7");
}

TEST_CASE("A rewrite of another version of a script, an object without a constructor and a base call in a comment are reported") {
    using namespace script;
    const Script script = parse(drill);
    SECTION("an older version lacks a method, has another and changes a statement") {
        std::string members = drill_members;
        members.erase(members.find("\tvoid Start()"), members.find("\tvoid OnTimer") - members.find("\tvoid Start()"));
        members.replace(members.find("mStage = STAGE_END"), 18, "mStage = STAGE_START");
        members += crlf("\tvoid Extra() {}\n");
        CHECK(differences(script, read(rewritten(members)).script) == std::vector<std::string>{
                  "moved global TIMER_CHECK 2:12 3:12",
                  "moved global INTERVAL 3:13 4:13",
                  "moved enum Stage 4:6 5:6",
                  "only in script Drill::Start() 14:7 -",
                  "differs Drill::OnTimer(const char*, float) 17:3 16:3",
                  "moved Drill::Broken() 19:7 18:7",
                  "only in rewrite Drill::Extra() - 19:7",
              });
    }
    SECTION("the rewrite gives an object without a constructor an empty one") {
        std::string without = drill;
        without.erase(without.find("\tDrill()"), without.find("\t~Drill") - without.find("\tDrill()"));
        std::string members = drill_members;
        members.erase(0, members.find("\t~CLASS_Drill"));
        members += "\tCLASS_Drill() : MissionScript(\"CLASS_Drill\", \"Drill\") { }\n";
        const std::vector<std::string> found = differences(parse(without), read(rewritten(members)).script);
        CHECK(found.back() == "added Drill::Drill() - 16:2");
    }
    SECTION("a constructor whose base call fell inside a // comment has none") {
        std::string members = drill_members;
        members.replace(0, members.find("\t{"), "\tCLASS_Drill() // starts the drill : MissionScript(\"CLASS_Drill\", \"Drill\")\r\n");
        const Rewrite rewrite = read(rewritten(members));
        CHECK_FALSE(rewrite.objects[0].base_call);
        CHECK(spell_all(method(as<Class>(rewrite.script.items[3]), "Drill").body) == "(= mStage STAGE_START)");
    }
}

TEST_CASE("A .pscript that is not laid out as the installed ones are is rejected with what is wrong") {
    const auto refused = [](const std::vector<std::byte>& data) -> std::string {
        try {
            script::read_rewrite("drill.pscript", data);
        } catch (const content::Error& error) {
            return error.what();
        }
        return "read";
    };
    const std::string text = rewritten(drill_members);
    const auto bytes = [](std::string_view raw) {
        const auto view = std::as_bytes(std::span(raw.data(), raw.size()));
        return std::vector<std::byte>(view.begin(), view.end());
    };
    CHECK(refused(packed(payload(text))) == "read");
    CHECK(refused(bytes(text)) == "drill.pscript: not a packed file");
    std::vector<std::byte> large = packed(payload(text));
    for (std::size_t i = 0; i < 4; ++i) large[8 + i] = static_cast<std::byte>((5'000'000u >> (8 * i)) & 0xFF);
    CHECK(refused(large) == "drill.pscript: the header declares 5000000 bytes, more than a rewritten script may hold");
    std::vector<std::byte> damaged = packed(payload(text));
    damaged[24] = std::byte{0};
    CHECK(refused(damaged).starts_with("drill.pscript: packed stream is damaged"));
    CHECK(refused(packed("\x01\x02")) == "drill.pscript: the payload is shorter than its first four bytes");
    CHECK(refused(packed(payload(text).substr(0, 6))) == "drill.pscript: the payload ends before the length of the source path");
    std::string cut = payload(text);
    cut.resize(cut.size() - 10);
    CHECK(refused(packed(cut)) == "drill.pscript: the text is " + std::to_string(text.size()) + " bytes, and " + std::to_string(text.size() - 10) + " remain");
    CHECK(refused(packed(payload(text) + "xy")) == "drill.pscript: 2 bytes follow the text");
    CHECK(refused(packed(payload(text, "mod:Scripts/Game/Mission/drill.scr5f1a"))) ==
          "drill.pscript: the source path 'mod:Scripts/Game/Mission/drill.scr5f1a' is not a .script name and a hex string");
    CHECK(refused(packed(payload(text, "mod:Scripts/Game/Mission/drill.script"))) ==
          "drill.pscript: the source path 'mod:Scripts/Game/Mission/drill.script' is not a .script name and a hex string");
    CHECK(refused(packed(payload(text, "mod:Scripts/Game/Mission/drill.script5f1a", "_drill5f1b"))) == "drill.pscript: the namespace's name '_drill5f1b' is not '_drill5f1a'");
    CHECK(refused(packed(payload(text, "mod:Scripts/Game/Mission/dr\x01ll.script5f1a"))) ==
          "drill.pscript: the source path or the namespace's name holds a byte that is not printable ASCII");

    const auto replaced = [&](std::string_view from, std::string_view to) {
        std::string changed = text;
        changed.replace(changed.find(from), from.size(), to);
        return refused(packed(payload(changed)));
    };
    CHECK(replaced("namespace _drill5f1a", "namespace _drill5f1b") == "drill.pscript:1:11: the namespace '_drill5f1b' is not '_drill5f1a', which the payload names");
    CHECK(replaced("namespace", "space") == "drill.pscript:1:1: expected the rewrite's 'namespace', found 'space'");
    CHECK(replaced("PROCESS_ID=98", "PROCESS=98") == "drill.pscript:1:34: expected 'PROCESS_ID', found 'PROCESS'");
    CHECK(replaced("CLASS_Drill Drill;", "") == "drill.pscript:22:1: the rewrite makes no instance of 'CLASS_Drill'");
    CHECK(replaced("CLASS_Drill Drill;", "CLASS_Drill Drills;") == "drill.pscript:22:13: the instance of 'CLASS_Drill' is named 'Drills', not 'Drill'");
    CHECK(replaced("CLASS_Drill Drill;", "CLASS_Drill Drill; CLASS_Drill Drill;") == "drill.pscript:22:20: the rewrite makes a second instance of 'CLASS_Drill'");
    CHECK(replaced("(\"CLASS_Drill\", \"Drill\")", "(\"CLASS_Drill\", \"Other\")") ==
          "drill.pscript:10:18: the base call passes \"CLASS_Drill\" and \"Other\", not \"CLASS_Drill\" and \"Drill\"");
    CHECK(replaced(" : MissionScript(", " : CommandScript(") == "drill.pscript:10:4: the constructor calls 'CommandScript', not the base class 'MissionScript'");
    CHECK(replaced("#line 6", "#line 0") == "drill.pscript:7:1: a #line directive takes a line number from 1 to 1000000000");
    CHECK(replaced("#line 6", "#define 6") == "drill.pscript:7:1: preprocessor directives are not supported");
    CHECK(replaced("\n};\n", "\n};\nint late;\n") == "drill.pscript:23:1: expected the end of the rewrite, found 'int'");
}

TEST_CASE("Every truncated or altered authored .pscript is read or rejected within a bounded heap") {
    // The payload is inflated, then tokens and the tree take room in proportion to the text.
    constexpr std::size_t per_byte = 160;
    const std::vector<std::byte> input = packed(payload(rewritten(drill_members)));
    REQUIRE(sweep(input, heap_for(input, per_byte), [](std::span<const std::byte> data) { script::read_rewrite("sweep.pscript", data); }) == "");
}

// Needs a lawful installation. Set OPENEM4_GAME_DATA to the Data directory to run it.
TEST_CASE("Every installed Data .pscript holds its script's declarations unchanged, those before the object a line later") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    if (!data_directory) SKIP("OPENEM4_GAME_DATA is not set");
    const std::filesystem::path missions = std::filesystem::path(data_directory) / "Scripts" / "Game" / "Mission";
    std::size_t files = 0, functions = 0, unparsed = 0, moved = 0;
    std::int32_t lowest = 1 << 30, highest = 0;
    for (const auto& entry : std::filesystem::directory_iterator(missions)) {
        if (entry.path().extension() != ".pscript") continue;
        INFO(entry.path().filename().string());
        const script::Rewrite rewrite = script::read_rewrite(entry.path().generic_string(), content::read_file(entry.path()));
        const script::Script script = script::parse_script(entry.path().generic_string(), content::read_file(std::filesystem::path(entry.path()).replace_extension(".script")));
        ++files;
        lowest = std::min(lowest, rewrite.process_id);
        highest = std::max(highest, rewrite.process_id);
        CHECK(rewrite.source.ends_with(entry.path().stem().string() + ".script"));
        REQUIRE(rewrite.objects.size() == 1);
        CHECK(rewrite.objects[0].base_call);
        const script::Class* object = nullptr;
        for (const script::Item& item : rewrite.script.items) {
            const auto* owner = std::get_if<script::Class>(&item);
            if (!owner) continue;
            if (owner->kind == script::ClassKind::object) object = owner;
            for (const script::Function& method : owner->methods) (method.error ? unparsed : functions) += 1;
        }
        REQUIRE(object);
        for (const script::Difference& difference : script::compare(script, rewrite.script)) {
            CHECK(difference.kind == script::Difference::Kind::moved);
            CHECK(difference.rewrite->line == difference.script->line + 1);
            CHECK(difference.script->line < object->where.line);
            ++moved;
        }
    }
    CHECK(files == 24);
    CHECK(functions == 726);
    CHECK(unparsed == 1);
    CHECK(moved == 2262);
    CHECK(lowest == 98);
    CHECK(highest == 105);
}

// Needs a lawful installation with Los Angeles Mod v2.1. Set OPENEM4_GAME_DATA to the Data
// directory and OPENEM4_LA_MOD to the mod directory to run it.
TEST_CASE("Every installed Data and LA Mod script parses, with the recorded bodies left unparsed") {
    const char* data_directory = std::getenv("OPENEM4_GAME_DATA");
    const char* mod_directory = std::getenv("OPENEM4_LA_MOD");
    if (!data_directory || !mod_directory) SKIP("OPENEM4_GAME_DATA and OPENEM4_LA_MOD are not both set");

    struct Totals {
        std::size_t files = 0;
        std::size_t functions = 0;
        std::vector<std::string> unparsable;  // "file function", sorted.
    };
    const auto parse_root = [](const std::filesystem::path& root) {
        Totals totals;
        for (const auto& entry : std::filesystem::recursive_directory_iterator(root / "Scripts")) {
            std::string extension = entry.path().extension().string();
            std::ranges::transform(extension, extension.begin(), [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
            if (!entry.is_regular_file() || extension != ".script") continue;
            const script::Script script = script::parse_script(entry.path().generic_string(), content::read_file(entry.path()));
            ++totals.files;
            const auto count = [&](const script::Function& function) {
                if (function.error) totals.unparsable.push_back(entry.path().stem().string() + " " + function.name);
                else ++totals.functions;
            };
            for (const script::Item& item : script.items) {
                if (const auto* function = std::get_if<script::Function>(&item)) count(*function);
                if (const auto* owner = std::get_if<script::Class>(&item)) std::ranges::for_each(owner->methods, count);
            }
        }
        std::ranges::sort(totals.unparsable);
        return totals;
    };

    const Totals data = parse_root(data_directory);
    REQUIRE(data.files == 134);
    REQUIRE(data.functions == 1146);
    REQUIRE(data.unparsable == std::vector<std::string>{"15 OnHit", "M19EnterPanelRoom CheckTarget"});
    const Totals mod = parse_root(mod_directory);
    REQUIRE(mod.files == 117);
    REQUIRE(mod.functions == 1164);
    REQUIRE(mod.unparsable == std::vector<std::string>{"LAWye PushActions", "lamod05 OnPreAction"});
}
