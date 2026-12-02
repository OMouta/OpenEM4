#include "script/internal.hpp"
#include "script/lexer.hpp"
#include <algorithm>
#include <cstdio>

namespace script {
namespace {
std::pair<std::string_view, std::string_view> split_scope(std::string_view name) {
    const std::size_t colons = name.find("::");
    if (colons == std::string_view::npos) return {{}, name};
    return {name.substr(0, colons), name.substr(colons + 2)};
}

// Reads a host declaration such as "bool GameObject::HasCommand(const char*)".
class SignatureParser {
public:
    SignatureParser(const Host& host, std::string_view signature) : host_(host), signature_(signature), tokens_(lex("host signature", signature)) {}

    struct Result {
        enum class Kind : std::uint8_t { function, constructor, destructor } kind = Kind::function;
        bool is_static = false;
        std::string scope, name;
        NativeEntry entry;
    };

    Result parse() {
        for (const Token& token : tokens_) {
            if (token.kind == script::Kind::invalid) fail(token.where, describe(token));
        }
        Result result;
        result.entry.signature = std::string(signature_);
        result.is_static = accept(script::Kind::static_);
        if (accept(script::Kind::tilde)) {
            result.kind = Result::Kind::destructor;
            result.scope = expect_identifier();
            result.name = "~";
            expect(script::Kind::left_paren, "'('");
            expect(script::Kind::right_paren, "')'");
        } else if (at(script::Kind::identifier) && at(script::Kind::left_paren, 1)) {
            result.kind = Result::Kind::constructor;
            result.scope = expect_identifier();
            parameters(result.entry);
        } else {
            result.entry.result = shape();
            if (at_operator()) {
                operator_name(result);
            } else {
                result.name = expect_identifier();
                if (accept(script::Kind::scope)) {
                    result.scope = std::move(result.name);
                    result.name = expect_identifier();
                }
                parameters(result.entry);
            }
        }
        if (!at(script::Kind::end)) fail("unexpected '" + std::string(peek().text) + "'");
        return result;
    }

private:
    const Token& peek(std::size_t ahead = 0) const { return tokens_[std::min(at_ + ahead, tokens_.size() - 1)]; }
    bool at(script::Kind kind, std::size_t ahead = 0) const { return peek(ahead).kind == kind; }
    bool accept(script::Kind kind) {
        if (!at(kind)) return false;
        ++at_;
        return true;
    }
    [[noreturn]] void fail(const std::string& message) const { fail(peek().where, message); }
    [[noreturn]] void fail(Location where, const std::string& message) const { throw Error("host signature '" + std::string(signature_) + "'", where, message); }
    void expect(script::Kind kind, const char* what) {
        if (!accept(kind)) fail(std::string("expected ") + what);
    }
    std::string expect_identifier() {
        if (!at(script::Kind::identifier)) fail("expected a name");
        return std::string(tokens_[at_++].text);
    }
    bool at_ellipsis() const { return at(script::Kind::unsupported) && peek().text == "..."; }
    bool at_operator() const { return at(script::Kind::unsupported) && peek().text == "operator"; }

    // "operator-" and the like: a free function whose operands include a registered struct.
    void operator_name(Result& result) {
        ++at_;
        const Token& symbol = peek();
        constexpr script::Kind binary[]{script::Kind::plus,   script::Kind::minus,     script::Kind::star,          script::Kind::slash,
                                        script::Kind::percent, script::Kind::equal,    script::Kind::not_equal,     script::Kind::less,
                                        script::Kind::greater, script::Kind::less_equal, script::Kind::greater_equal, script::Kind::amp,
                                        script::Kind::pipe};
        constexpr script::Kind compound[]{script::Kind::plus_assign, script::Kind::minus_assign,   script::Kind::star_assign, script::Kind::slash_assign,
                                          script::Kind::percent_assign, script::Kind::amp_assign, script::Kind::pipe_assign};
        const bool is_binary = std::ranges::find(binary, symbol.kind) != std::end(binary);
        const bool is_compound = std::ranges::find(compound, symbol.kind) != std::end(compound);
        if (!is_binary && !is_compound) fail("expected an operator the dialect has after 'operator'");
        ++at_;
        result.name = "operator" + std::string(symbol.text);
        parameters(result.entry);
        const std::vector<Shape>& operands = result.entry.parameters;
        const bool counted = operands.size() == 2 || (operands.size() == 1 && symbol.kind == script::Kind::minus);
        if (!counted || result.entry.variadic) fail(symbol.where, "'" + result.name + "' takes " + (symbol.kind == script::Kind::minus ? "one or two" : "two") + " parameters");
        if (std::ranges::none_of(operands, [](const Shape& operand) { return operand.of == Of::record; })) {
            fail(symbol.where, "'" + result.name + "' needs a registered struct as a parameter");
        }
        if (is_compound && !(operands[0].of == Of::record && operands[0].reference && !operands[0].constant)) {
            fail(symbol.where, "'" + result.name + "' takes the struct it changes first, by reference");
        }
    }

    Shape shape() {
        Type type;
        type.is_const = accept(script::Kind::const_);
        std::string spelled;
        while (at(script::Kind::void_) || at(script::Kind::bool_) || at(script::Kind::char_) || at(script::Kind::short_) ||
               at(script::Kind::int_) || at(script::Kind::float_) || at(script::Kind::double_) || at(script::Kind::unsigned_)) {
            spelled += (spelled.empty() ? "" : " ") + std::string(tokens_[at_++].text);
        }
        Named named;
        if (spelled.empty()) {
            const Location where = peek().where;
            std::string name = expect_identifier();
            if (accept(script::Kind::scope)) name += "::" + expect_identifier();
            const TypeId id = host_.find_type(name);
            if (id == 0) fail(where, "type '" + name + "' is not registered");
            const HostType& registered = host_.type(id);
            named = registered.form == HostType::Form::class_    ? Named{Of::object, id, nullptr}
                    : registered.form == HostType::Form::struct_ ? Named{Of::record, id, registered.layout.get()}
                                                                 : Named{Of::int_, id, nullptr};
        } else {
            constexpr std::pair<std::string_view, Builtin> builtins[]{
                {"void", Builtin::void_}, {"bool", Builtin::bool_},  {"char", Builtin::char_},   {"short", Builtin::short_},
                {"unsigned short", Builtin::unsigned_short},        {"int", Builtin::int_},     {"float", Builtin::float_},
                {"double", Builtin::double_},
            };
            const auto found = std::ranges::find(builtins, spelled, &std::pair<std::string_view, Builtin>::first);
            if (found == std::end(builtins)) fail("type '" + spelled + "' is not supported");
            type.builtin = found->second;
        }
        type.pointer = accept(script::Kind::star);
        type.reference = accept(script::Kind::amp);
        return shape_of(type, named);
    }

    void parameters(NativeEntry& entry) {
        expect(script::Kind::left_paren, "'('");
        if (accept(script::Kind::right_paren)) return;
        do {
            if (at_ellipsis()) {
                ++at_;
                entry.variadic = true;
                break;
            }
            Shape parameter = shape();
            if (at(script::Kind::identifier)) ++at_;
            if (accept(script::Kind::left_bracket)) {
                // An array parameter, as in float m[], is a pointer to its first element.
                expect(script::Kind::right_bracket, "']'");
                if (parameter.of == Of::char_) parameter.of = Of::string;
                else parameter = Shape{.of = Of::pointer, .pointee = parameter.of, .type = parameter.type, .layout = parameter.layout};
            }
            if (parameter.of == Of::void_) fail("a parameter cannot be void");
            entry.parameters.push_back(parameter);
        } while (accept(script::Kind::comma));
        expect(script::Kind::right_paren, "')'");
    }

    const Host& host_;
    std::string_view signature_;
    std::vector<Token> tokens_;
    std::size_t at_ = 0;
};
}

Chars::~Chars() {
    if (account) account->live -= bytes;
}

Store::~Store() {
    if (account) account->live -= bytes;
}

Value text(std::string_view text) {
    auto chars = std::make_shared<Chars>();
    chars->text = text.substr(0, text.find('\0'));
    chars->capacity = chars->text.size() + 1;
    chars->constant = true;
    return String{std::move(chars)};
}

namespace {
std::string describe(const std::string& file, Location where, const std::string& message, const std::vector<StackEntry>& stack) {
    std::string text = file + ":" + std::to_string(where.line) + ":" + std::to_string(where.column) + ": " + message;
    for (const StackEntry& frame : stack) {
        text += "\n  in " + frame.function + " at " + frame.file + ":" + std::to_string(frame.where.line) + ":" + std::to_string(frame.where.column);
    }
    return text;
}
}

RuntimeError::RuntimeError(Fault kind, std::string file_name, Location location, std::string text, std::vector<StackEntry> frames)
    : Error(file_name, location, text), fault(kind), stack(std::move(frames)), text_(describe(file_name, location, text, stack)) {}

const char* RuntimeError::what() const noexcept { return text_.c_str(); }

Shape shape_of(const Type& type, const Named& named) {
    Shape shape{.reference = type.reference, .constant = type.is_const};
    Of of = named.of;
    if (type.builtin != Builtin::none) {
        constexpr Of builtins[]{Of::void_, Of::void_, Of::bool_, Of::char_, Of::short_, Of::unsigned_short, Of::int_, Of::float_, Of::double_};
        of = builtins[static_cast<int>(type.builtin)];
    }
    if (of == Of::object) {
        // A pointer to an engine object and a wrapper of one are the same value.
        shape.of = Of::object;
        shape.type = named.type;
    } else if (type.pointer && of == Of::char_) {
        shape.of = Of::string;
    } else if (type.pointer) {
        shape.of = Of::pointer;
        shape.pointee = of;
        shape.layout = named.layout;
    } else {
        shape.of = of;
        shape.layout = named.layout;
    }
    return shape;
}

std::string spell(const Shape& shape, const Host& host) {
    constexpr const char* names[]{"void", "bool", "char", "short", "unsigned short", "int", "float", "double"};
    std::string text;
    switch (shape.of) {
    case Of::string: text = "const char*"; break;
    case Of::object: text = host.type_name(shape.type) + "*"; break;
    case Of::record: text = shape.layout->name; break;
    case Of::pointer:
        text = shape.pointee == Of::record ? shape.layout->name + "*" : std::string(names[static_cast<int>(shape.pointee)]) + "*";
        break;
    default: text = names[static_cast<int>(shape.of)]; break;
    }
    return shape.reference ? text + "&" : text;
}

Host::Host() : data_(std::make_unique<HostData>()) {}
Host::~Host() = default;

TypeId Host::add_class(std::string_view name, std::string_view base) {
    TypeId base_id = 0;
    if (!base.empty()) {
        base_id = find_type(base);
        if (base_id == 0 || type(base_id).form != HostType::Form::class_) throw content::Error("base class '" + std::string(base) + "' of '" + std::string(name) + "' is not registered");
    }
    if (find_type(name) != 0) throw content::Error("type '" + std::string(name) + "' is already registered");
    auto registered = std::make_unique<HostType>();
    registered->name = name;
    registered->base = base_id;
    data_->types.push_back(std::move(registered));
    const auto id = static_cast<TypeId>(data_->types.size());
    data_->type_ids.emplace(name, id);
    return id;
}

TypeId Host::add_struct(std::string_view declaration) {
    // A struct of an engine scope, such as Mission::MissionScoring, which scripts name with its
    // scope (inventory section 3, callbacks), is declared with it. The dialect has no such
    // declaration, so the scope is taken off before the rest is read as a script.
    std::string text(declaration);
    std::string scope;
    const std::vector<Token> head = lex("host struct", declaration);
    if (head.size() > 4 && head[0].kind == script::Kind::struct_ && head[1].kind == script::Kind::identifier && head[2].kind == script::Kind::scope &&
        head[3].kind == script::Kind::identifier) {
        if (head[4].kind == script::Kind::scope) throw content::Error("a host struct's name has one scope at most, not '" + std::string(declaration) + "'");
        scope = head[1].text;
        const auto from = static_cast<std::size_t>(head[1].text.data() - declaration.data());
        const auto to = static_cast<std::size_t>(head[3].text.data() - declaration.data());
        text.erase(from, to - from);
    }
    auto script = std::make_unique<Script>(parse_script("host struct", std::as_bytes(std::span(text.data(), text.size()))));
    const Class* declared = script->items.size() == 1 ? std::get_if<Class>(&script->items[0]) : nullptr;
    if (!declared || declared->kind != ClassKind::struct_ || !declared->methods.empty() || !declared->enums.empty()) {
        throw content::Error("a host struct is declared as 'struct Name { fields };' or 'struct Scope::Name { fields };', not '" + std::string(declaration) + "'");
    }
    const std::string name = scope.empty() ? declared->name : scope + "::" + declared->name;
    if (find_type(name) != 0) throw content::Error("type '" + name + "' is already registered");
    auto layout = std::make_unique<Layout>();
    layout->name = name;
    for (const Declaration& fields : declared->fields) {
        for (const Variable& field : fields.variables) {
            if (field.type.builtin == Builtin::none && find_type(to_string(Type{.name = field.type.name})) == 0) {
                throw content::Error("type '" + to_string(field.type) + "' of field '" + field.name + "' in '" + name + "' is not registered");
            }
            for (const std::optional<Expression>& size : field.dimensions) {
                const auto* number = size ? std::get_if<IntegerLiteral>(&size->node) : nullptr;
                if (!number || number->value <= 0) throw content::Error("field '" + field.name + "' in '" + name + "' needs a positive number as its size");
            }
            if (!std::holds_alternative<std::monostate>(field.initializer)) throw content::Error("field '" + field.name + "' in '" + name + "' cannot have an initializer");
            layout->field_index.emplace(field.name, static_cast<std::uint32_t>(layout->fields.size()));
            layout->fields.push_back(&field);
        }
    }
    auto registered = std::make_unique<HostType>();
    registered->name = name;
    registered->form = HostType::Form::struct_;
    registered->declaration = std::move(script);
    registered->layout = std::move(layout);
    data_->types.push_back(std::move(registered));
    const auto id = static_cast<TypeId>(data_->types.size());
    data_->types.back()->layout->host = id;
    data_->type_ids.emplace(data_->types.back()->name, id);
    return id;
}

void Host::add_enum(std::string_view name) {
    if (find_type(name) != 0) throw content::Error("type '" + std::string(name) + "' is already registered");
    auto registered = std::make_unique<HostType>();
    registered->name = name;
    registered->form = HostType::Form::enum_;
    data_->types.push_back(std::move(registered));
    data_->type_ids.emplace(name, static_cast<TypeId>(data_->types.size()));
}

void Host::add_constant(std::string_view name, Value value) {
    const auto [scope, unqualified] = split_scope(name);
    auto& names = data_->constants.try_emplace(std::string(scope)).first->second;
    if (!names.emplace(std::string(unqualified), std::move(value)).second) throw content::Error("constant '" + std::string(name) + "' is already registered");
}

void Host::add(std::string_view signature, Native native) {
    SignatureParser::Result parsed = SignatureParser(*this, signature).parse();
    parsed.entry.function = std::move(native);
    using Kind = SignatureParser::Result::Kind;
    if (parsed.kind != Kind::function || (!parsed.scope.empty() && find_type(parsed.scope) != 0)) {
        const TypeId id = find_type(parsed.scope);
        if (id == 0 || type(id).form == HostType::Form::enum_) throw content::Error("host signature '" + std::string(signature) + "': '" + parsed.scope + "' is not a registered class or struct");
        HostType& owner = *data_->types[id - 1];
        if (parsed.kind == Kind::constructor) {
            parsed.entry.result = owner.form == HostType::Form::class_ ? Shape{.of = Of::object, .type = id} : Shape{.of = Of::record, .layout = owner.layout.get()};
            owner.constructors.push_back(std::move(parsed.entry));
        } else {
            auto& entries = parsed.is_static ? owner.statics : owner.methods;
            entries.try_emplace(parsed.name).first->second.push_back(std::move(parsed.entry));
        }
        return;
    }
    if (parsed.is_static) throw content::Error("host signature '" + std::string(signature) + "': only a function of a registered type is static");
    data_->functions.try_emplace(parsed.scope).first->second.try_emplace(parsed.name).first->second.push_back(std::move(parsed.entry));
}

TypeId Host::find_type(std::string_view name) const {
    const auto found = data_->type_ids.find(name);
    return found == data_->type_ids.end() ? 0 : found->second;
}

const HostType& Host::type(TypeId id) const { return *data_->types.at(id - 1); }

std::string Host::type_name(TypeId id) const { return id == 0 || id > data_->types.size() ? "?" : data_->types[id - 1]->name; }

const std::vector<NativeEntry>* Host::function(std::string_view scope, std::string_view name) const {
    const auto names = data_->functions.find(scope);
    if (names == data_->functions.end()) return nullptr;
    const auto found = names->second.find(name);
    return found == names->second.end() ? nullptr : &found->second;
}

const Value* Host::constant(std::string_view scope, std::string_view name) const {
    const auto names = data_->constants.find(scope);
    if (names == data_->constants.end()) return nullptr;
    const auto found = names->second.find(name);
    return found == names->second.end() ? nullptr : &found->second;
}

namespace {
std::int32_t integer_argument(const Value& value, char conversion) {
    if (const auto* x = std::get_if<std::int32_t>(&value)) return *x;
    if (const auto* x = std::get_if<bool>(&value)) return *x;
    if (const auto* x = std::get_if<std::int8_t>(&value)) return *x;
    if (const auto* x = std::get_if<std::int16_t>(&value)) return *x;
    if (const auto* x = std::get_if<std::uint16_t>(&value)) return *x;
    throw HostError(std::string("format %") + conversion + " needs an integer argument");
}

double real_argument(const Value& value, char conversion) {
    if (const auto* x = std::get_if<float>(&value)) return *x;
    if (const auto* x = std::get_if<double>(&value)) return *x;
    throw HostError(std::string("format %") + conversion + " needs a float or double argument");
}

const std::string& string_argument(const Value& value) {
    const Chars* chars = nullptr;
    if (const auto* x = std::get_if<String>(&value)) chars = x->chars.get();
    if (const auto* x = std::get_if<CharArray>(&value)) chars = x->chars.get();
    if (!chars) throw HostError(std::holds_alternative<String>(value) ? "format %s got a null string" : "format %s needs a string argument");
    return chars->text;
}

template <typename T>
void append(std::string& out, const std::string& spec, T argument, std::size_t max_length) {
    const int size = std::snprintf(nullptr, 0, spec.c_str(), argument);
    if (size < 0) throw HostError("format '" + spec + "' failed");
    if (out.size() + static_cast<std::size_t>(size) > max_length) throw LengthError("formatted text is longer than " + std::to_string(max_length) + " bytes");
    std::string piece(static_cast<std::size_t>(size) + 1, '\0');
    std::snprintf(piece.data(), piece.size(), spec.c_str(), argument);
    piece.pop_back();
    out += piece;
}
}

std::string format(std::string_view text, std::span<const Value> arguments, std::size_t max_length) {
    std::string out;
    std::size_t next = 0;
    const auto argument = [&]() -> const Value& {
        if (next == arguments.size()) throw HostError("format '" + std::string(text) + "' has more conversions than arguments");
        return arguments[next++];
    };
    // A width or precision in digits or from an argument, bounded so that output stays bounded.
    const auto number = [&](std::size_t& i, bool& negative) -> std::size_t {
        negative = false;
        if (i < text.size() && text[i] == '*') {
            ++i;
            const std::int32_t value = integer_argument(argument(), '*');
            negative = value < 0;
            const auto magnitude = static_cast<std::size_t>(negative ? -static_cast<std::int64_t>(value) : static_cast<std::int64_t>(value));
            if (magnitude > max_length) throw LengthError("format field of " + std::to_string(magnitude) + " bytes is longer than " + std::to_string(max_length));
            return magnitude;
        }
        std::size_t value = 0;
        for (; i < text.size() && text[i] >= '0' && text[i] <= '9'; ++i) {
            value = value * 10 + static_cast<std::size_t>(text[i] - '0');
            if (value > max_length) throw LengthError("format field is longer than " + std::to_string(max_length) + " bytes");
        }
        return value;
    };
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] != '%') {
            if (out.size() == max_length) throw LengthError("formatted text is longer than " + std::to_string(max_length) + " bytes");
            out += text[i];
            continue;
        }
        const std::size_t start = i++;
        std::string spec = "%";
        while (i < text.size() && std::string_view("-+ #0").find(text[i]) != std::string_view::npos) spec += text[i++];
        bool negative = false;
        const bool has_width = i < text.size() && (text[i] == '*' || (text[i] >= '0' && text[i] <= '9'));
        const std::size_t width = number(i, negative);
        if (negative) spec += '-';
        if (has_width) spec += std::to_string(width);
        if (i < text.size() && text[i] == '.') {
            ++i;
            const std::size_t precision = number(i, negative);
            if (!negative) spec += "." + std::to_string(precision);
        }
        std::string length;
        while (i < text.size() && std::string_view("hlLqjztI").find(text[i]) != std::string_view::npos) length += text[i++];
        if (i == text.size()) throw HostError("format '" + std::string(text) + "' ends inside a conversion");
        const char conversion = text[i];
        if (!length.empty() && length != "h" && length != "hh" && length != "l") {
            throw HostError("format length '" + length + "' is not supported");
        }
        switch (conversion) {
        case '%':
            if (i - start != 1) throw HostError("format '" + std::string(text.substr(start, i - start + 1)) + "' is malformed");
            if (out.size() == max_length) throw LengthError("formatted text is longer than " + std::to_string(max_length) + " bytes");
            out += '%';
            break;
        case 'd':
        case 'i': {
            std::int32_t value = integer_argument(argument(), conversion);
            if (length == "h") value = static_cast<std::int16_t>(value);
            if (length == "hh") value = static_cast<std::int8_t>(value);
            append(out, spec + 'd', static_cast<int>(value), max_length);
            break;
        }
        case 'u':
        case 'x':
        case 'X':
        case 'o': {
            auto value = static_cast<std::uint32_t>(integer_argument(argument(), conversion));
            if (length == "h") value = static_cast<std::uint16_t>(value);
            if (length == "hh") value = static_cast<std::uint8_t>(value);
            append(out, spec + conversion, static_cast<unsigned>(value), max_length);
            break;
        }
        case 'c':
            if (length == "l") throw HostError("format %lc is not supported");
            append(out, spec + 'c', static_cast<int>(static_cast<unsigned char>(integer_argument(argument(), conversion))), max_length);
            break;
        case 's':
            if (length == "l") throw HostError("format %ls is not supported");
            append(out, spec + 's', string_argument(argument()).c_str(), max_length);
            break;
        case 'f':
        case 'F':
        case 'e':
        case 'E':
        case 'g':
        case 'G':
        case 'a':
        case 'A': append(out, spec + conversion, real_argument(argument(), conversion), max_length); break;
        default: throw HostError(std::string("format conversion '%") + conversion + "' is not supported");
        }
    }
    return out;
}
}
