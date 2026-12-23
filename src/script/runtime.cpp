#include "script/internal.hpp"
#include <algorithm>
#include <cmath>
#include <deque>
#include <exception>
#include <limits>
#include <optional>
#include <type_traits>
#include <unordered_set>
#include <utility>

namespace script {
namespace detail {
// How deeply statements, expressions and calls may nest in the interpreter's own recursion,
// across every script call of a callback. A test measures the native stack this takes, which must
// stay well inside the 512 KB a secondary thread gets on macOS. The installed scripts nest
// statements 23 deep and expressions 21 tall in one function.
constexpr std::uint32_t max_nesting = 512;
// Bounds on declared types, so that making, copying and freeing a value recurses a bounded
// depth. The installed scripts declare arrays of 2 dimensions and nest structs 2 deep.
constexpr std::size_t max_dimensions = 8;
constexpr std::uint32_t max_record_depth = 16;

// Keeps a helper out of the recursive evaluator's frames, which must stay small.
#if defined(_MSC_VER) && !defined(__clang__)
#define OPENEM4_NOINLINE __declspec(noinline)
#else
#define OPENEM4_NOINLINE __attribute__((noinline))
#endif

static_assert(std::numeric_limits<float>::is_iec559 && std::numeric_limits<double>::is_iec559,
              "float and double arithmetic follows IEEE 754, as the original's x86 build did");

struct Place {
    std::shared_ptr<Store> store;
    std::uint32_t index = 0;
    Value& get() const { return store->slots[index]; }
};

// An evaluated expression: its value, and where it is stored if it is a variable, field or element.
struct Operand {
    Value value;
    std::optional<Place> place;
    const Value& get() const { return place ? place->get() : value; }
};

struct Local {
    std::string_view name;
    Place place;
};

enum class Flow : std::uint8_t { next, break_, continue_, return_ };

struct Frame {
    ModuleData* module = nullptr;
    const Layout* owner = nullptr;  // The class whose method runs.
    std::shared_ptr<Store> self;    // Its instance, or null.
    std::string_view name;          // The function, or what loading does.
    bool function = false;          // Counts toward Limits::calls.
    std::vector<Local> locals;
    Location where;
    Value result;
};
}

using namespace detail;

struct ModuleData {
    std::string file;
    Script script;
    std::unordered_map<std::string_view, std::unique_ptr<Layout>> classes;
    std::unordered_map<std::string_view, std::vector<const Function*>> functions;
    std::unordered_map<std::string_view, Place> globals;
    std::unordered_map<std::string_view, std::int32_t> enumerators;
    std::unordered_set<std::string_view> enums;
    std::unordered_map<std::string_view, std::string> failed;  // Globals whose initializer failed.
    std::unordered_map<const Variable*, Place> statics;
    std::unordered_map<const StringLiteral*, std::shared_ptr<Chars>> literals;
    std::vector<Module::Instance> instances;
    std::vector<std::shared_ptr<Store>> instance_stores;
    std::vector<const Layout*> instance_layouts;
    std::vector<RuntimeError> errors;
    int running = 0;  // Frames of this module on the stack.
};

namespace {
bool is_integral(const Value& v) {
    return std::holds_alternative<bool>(v) || std::holds_alternative<std::int8_t>(v) || std::holds_alternative<std::int16_t>(v) ||
           std::holds_alternative<std::uint16_t>(v) || std::holds_alternative<std::int32_t>(v);
}
bool is_arithmetic(const Value& v) { return is_integral(v) || std::holds_alternative<float>(v) || std::holds_alternative<double>(v); }

// x86 turns NaN and out-of-range values into 0x80000000 where C++ leaves the result undefined.
std::int32_t truncate(double x) {
    if (!(x > -2147483649.0 && x < 2147483648.0)) return std::numeric_limits<std::int32_t>::min();
    return static_cast<std::int32_t>(x);
}

std::int32_t as_int(const Value& v) {
    if (const auto* x = std::get_if<std::int32_t>(&v)) return *x;
    if (const auto* x = std::get_if<bool>(&v)) return *x;
    if (const auto* x = std::get_if<std::int8_t>(&v)) return *x;
    if (const auto* x = std::get_if<std::int16_t>(&v)) return *x;
    if (const auto* x = std::get_if<std::uint16_t>(&v)) return *x;
    if (const auto* x = std::get_if<float>(&v)) return truncate(*x);
    return truncate(std::get<double>(v));
}
double as_double(const Value& v) {
    if (const auto* x = std::get_if<float>(&v)) return *x;
    if (const auto* x = std::get_if<double>(&v)) return *x;
    return as_int(v);
}
float as_float(const Value& v) {
    if (const auto* x = std::get_if<float>(&v)) return *x;
    if (const auto* x = std::get_if<double>(&v)) {
        // Out of float's range is undefined in C++. IEEE rounds it to an infinity.
        if (std::isfinite(*x) && std::fabs(*x) > std::numeric_limits<float>::max()) return *x > 0 ? std::numeric_limits<float>::infinity() : -std::numeric_limits<float>::infinity();
        return static_cast<float>(*x);
    }
    return static_cast<float>(as_int(v));
}

// Integer arithmetic wraps as on two's-complement hardware, where C++ leaves overflow undefined.
std::int32_t wrap(std::int64_t x) { return static_cast<std::int32_t>(static_cast<std::uint32_t>(static_cast<std::uint64_t>(x))); }

Value numeric(const Value& v, Of to) {
    switch (to) {
    case Of::bool_: return std::holds_alternative<float>(v) || std::holds_alternative<double>(v) ? as_double(v) != 0 : as_int(v) != 0;
    case Of::char_: return static_cast<std::int8_t>(as_int(v));
    case Of::short_: return static_cast<std::int16_t>(as_int(v));
    case Of::unsigned_short: return static_cast<std::uint16_t>(as_int(v));
    case Of::int_: return as_int(v);
    case Of::float_: return as_float(v);
    default: return as_double(v);
    }
}

Of of_value(const Value& v) {
    constexpr Of kinds[]{Of::void_, Of::bool_, Of::char_, Of::short_, Of::unsigned_short, Of::int_, Of::float_, Of::double_,
                         Of::string, Of::string, Of::object, Of::record, Of::pointer, Of::pointer};
    return kinds[v.index()];
}

const Chars* chars_of(const Value& v) {
    if (const auto* x = std::get_if<String>(&v)) return x->chars.get();
    if (const auto* x = std::get_if<CharArray>(&v)) return x->chars.get();
    return nullptr;
}

bool is_zero_integer(const Value& v) { return is_integral(v) && as_int(v) == 0; }

std::string label(const Frame& frame) { return frame.owner ? frame.owner->name + "::" + std::string(frame.name) : std::string(frame.name); }

// "file:line:column: message", without the stack.
std::string located(const RuntimeError& error) {
    return error.file + ":" + std::to_string(error.where.line) + ":" + std::to_string(error.where.column) + ": " + error.message;
}
}

struct Runtime::State {
    State(Runtime& owner, const Host& registry, Limits bounds) : runtime(owner), host(registry), limits(bounds) {}

    Runtime& runtime;
    const Host& host;
    Limits limits;
    Account account;
    std::deque<Frame> frames;  // A deque, so that a reference to a frame survives pushing another.
    std::uint64_t steps = 0;
    std::uint32_t nesting = 0;
    std::uint32_t calls = 0;
    std::size_t memory_base = 0;
    int active = 0;

    // ---- Errors and limits ----

    // message is a string, or a function that makes one. Messages are made here rather than in
    // the caller, so that the frames of the recursive evaluator hold no strings.
    template <typename Message>
    [[noreturn]] OPENEM4_NOINLINE void fail(Fault fault, Location where, const Message& message) {
        if constexpr (std::is_invocable_v<const Message&>) raise(fault, where, message());
        else raise(fault, where, std::string(message));
    }

    [[noreturn]] OPENEM4_NOINLINE void raise(Fault fault, Location where, std::string message) {
        std::vector<StackEntry> stack;
        std::string file;
        if (!frames.empty()) {
            frames.back().where = where;
            file = frames.back().module->file;
        }
        for (auto frame = frames.rbegin(); frame != frames.rend(); ++frame) stack.push_back({frame->module->file, label(*frame), frame->where});
        throw RuntimeError(fault, std::move(file), where, std::move(message), std::move(stack));
    }

    void step(Location where) {
        if (++steps > limits.steps) fail(Fault::limit, where, [&] { return "the callback ran more than " + std::to_string(limits.steps) + " steps"; });
    }

    struct Nest {
        Nest(State& state, Location where) : state_(state) {
            if (state_.nesting == max_nesting) state_.fail(Fault::limit, where, [] { return "calls, statements and expressions nest more than " + std::to_string(max_nesting) + " levels deep"; });
            ++state_.nesting;
        }
        ~Nest() { --state_.nesting; }
        Nest(const Nest&) = delete;
        Nest& operator=(const Nest&) = delete;

    private:
        State& state_;
    };

    // Runs f as one bounded unit: a callback, or a step of loading. A unit started inside another
    // counts toward the outer one.
    template <typename F>
    decltype(auto) bounded(F&& f) {
        if (active == 0) {
            steps = 0;
            nesting = 0;
            calls = 0;
            memory_base = account.live;
        }
        ++active;
        struct Leave {
            State& state;
            ~Leave() { --state.active; }
        } leave{*this};
        return f();
    }

    struct Enter {
        Enter(State& state, ModuleData* module, const Layout* owner, const std::shared_ptr<Store>& self, std::string_view name, bool function, Location where)
            : state_(state) {
            state_.push_frame(module, owner, self, name, function, where);
        }
        ~Enter() { state_.pop_frame(); }
        Enter(const Enter&) = delete;
        Enter& operator=(const Enter&) = delete;

    private:
        State& state_;
    };

    OPENEM4_NOINLINE void push_frame(ModuleData* module, const Layout* owner, const std::shared_ptr<Store>& self, std::string_view name, bool function, Location where) {
        if (function && calls == limits.calls) fail(Fault::limit, where, [&] { return "script calls nest more than " + std::to_string(limits.calls) + " deep"; });
        Frame& frame = frames.emplace_back();
        frame.module = module;
        frame.owner = owner;
        frame.self = self;
        frame.name = name;
        frame.function = function;
        frame.where = where;
        calls += function;
        ++module->running;
    }

    OPENEM4_NOINLINE void pop_frame() {
        Frame& frame = frames.back();
        calls -= frame.function;
        --frame.module->running;
        frames.pop_back();
    }

    Frame& frame() { return frames.back(); }

    OPENEM4_NOINLINE void charge(std::size_t bytes, Location where) {
        if (active > 0 && account.live + bytes > memory_base + limits.memory) {
            fail(Fault::limit, where, [&] { return std::string() + "the callback holds more than " + std::to_string(limits.memory) + " bytes of script values"; });
        }
        account.live += bytes;
    }

    OPENEM4_NOINLINE std::shared_ptr<Store> new_store(std::size_t slots, Location where) {
        const std::size_t bytes = sizeof(Store) + 32 + slots * sizeof(Value);
        if (slots > (std::numeric_limits<std::uint32_t>::max)()) fail(Fault::limit, where, [&] { return std::string() + "an array of " + std::to_string(slots) + " elements is too large"; });
        charge(bytes, where);
        auto store = std::make_shared<Store>();
        store->account = &account;
        store->bytes = bytes;
        store->slots.resize(slots);
        return store;
    }

    OPENEM4_NOINLINE std::shared_ptr<Chars> new_chars(std::size_t capacity, Location where) {
        if (capacity > limits.string) fail(Fault::limit, where, [&] { return std::string() + "a string of " + std::to_string(capacity) + " bytes is longer than the limit of " + std::to_string(limits.string); });
        const std::size_t bytes = sizeof(Chars) + 32 + capacity;
        charge(bytes, where);
        auto chars = std::make_shared<Chars>();
        chars->account = &account;
        chars->bytes = bytes;
        chars->capacity = capacity;
        return chars;
    }

    // ---- Shapes ----

    OPENEM4_NOINLINE std::string spell_value(const Value& v) {
        constexpr const char* names[]{"void", "bool", "char", "short", "unsigned short", "int", "float", "double", "const char*"};
        if (v.index() <= 8) return names[v.index()];
        if (const auto* x = std::get_if<CharArray>(&v)) return "char[" + std::to_string(x->chars->capacity) + "]";
        if (const auto* x = std::get_if<Object>(&v)) return host.type_name(x->type) + "*";
        if (const auto* x = std::get_if<Record>(&v)) return x->store->layout->name;
        if (const auto* x = std::get_if<Array>(&v)) {
            const std::string element = x->store->slots.empty() ? "?" : spell_value(x->store->slots[0]);
            return element + "[" + std::to_string(x->store->slots.size()) + "]";
        }
        return "pointer";
    }

    OPENEM4_NOINLINE std::string spell_operands(const std::vector<Operand>& operands) {
        std::string text = "(";
        for (const Operand& operand : operands) text += (text.size() > 1 ? ", " : "") + spell_value(operand.get());
        return text + ")";
    }

    OPENEM4_NOINLINE std::string spell_parameters(const std::vector<Shape>& parameters, bool variadic) {
        std::string text = "(";
        for (const Shape& parameter : parameters) text += (text.size() > 1 ? ", " : "") + spell(parameter, host);
        if (variadic) text += text.size() > 1 ? ", ..." : "...";
        return text + ")";
    }

    bool derives(TypeId type, TypeId from) const {
        for (; type != 0; type = host.type(type).base) {
            if (type == from) return true;
        }
        return false;
    }

    // What a type name declares, in the module and class running, then in the host.
    OPENEM4_NOINLINE Named named(const Name& name, ModuleData* module, const Layout* owner) {
        if (module) {
            if (name.scope.empty()) {
                if (const auto found = module->classes.find(name.name); found != module->classes.end()) return {Of::record, 0, found->second.get()};
                if (owner && std::ranges::find(owner->enums, name.name) != owner->enums.end()) return {Of::int_, 0, nullptr};
                if (module->enums.contains(name.name)) return {Of::int_, 0, nullptr};
            } else if (const auto found = module->classes.find(name.scope); found != module->classes.end()) {
                if (std::ranges::find(found->second->enums, name.name) != found->second->enums.end()) return {Of::int_, 0, nullptr};
            }
        }
        const TypeId id = host.find_type(name.scope.empty() ? name.name : name.scope + "::" + name.name);
        if (id == 0) return {};
        const HostType& type = host.type(id);
        if (type.form == HostType::Form::class_) return {Of::object, id, nullptr};
        if (type.form == HostType::Form::struct_) return {Of::record, id, type.layout.get()};
        return {Of::int_, id, nullptr};
    }

    OPENEM4_NOINLINE Shape resolve(const Type& type, Location where, ModuleData* module, const Layout* owner) {
        Named found;
        if (type.builtin == Builtin::none) {
            found = named(type.name, module, owner);
            if (found.of == Of::void_) fail(Fault::unregistered, where, [&] { return std::string() + "type '" + to_string(Type{.name = type.name}) + "' is not declared or registered"; });
        }
        return shape_of(type, found);
    }

    OPENEM4_NOINLINE Shape resolve(const Type& type, Location where) {
        ModuleData* module = frames.empty() ? nullptr : frame().module;
        return resolve(type, where, module, frames.empty() ? nullptr : frame().owner);
    }

    OPENEM4_NOINLINE Shape shape_of_slot(const Value& v) {
        Shape shape{.of = of_value(v)};
        if (const auto* x = std::get_if<Object>(&v)) shape.type = x->type;
        if (const auto* x = std::get_if<Record>(&v)) shape.layout = x->store->layout;
        return shape;
    }

    // ---- Making values ----

    OPENEM4_NOINLINE Value create(const Shape& shape, std::span<const std::uint32_t> dimensions, Location where, std::uint32_t depth = 0) {
        if (!dimensions.empty()) {
            if (shape.of == Of::char_ && dimensions.size() == 1) return CharArray{new_chars(dimensions[0], where)};
            auto store = new_store(dimensions[0], where);
            for (Value& element : store->slots) element = create(shape, dimensions.subspan(1), where, depth);
            return Array{std::move(store)};
        }
        switch (shape.of) {
        case Of::void_: fail(Fault::script, where, "a variable cannot be void");
        case Of::string: return String{};
        case Of::object: return Object{shape.type, {}};
        case Of::pointer: return Pointer{};
        case Of::record: return create_record(*shape.layout, where, depth + 1);
        default: return numeric(std::int32_t{0}, shape.of);
        }
    }

    OPENEM4_NOINLINE Value create_record(const Layout& layout, Location where, std::uint32_t depth = 0) {
        if (depth > max_record_depth) fail(Fault::limit, where, [&] { return std::string() + "structs nest more than " + std::to_string(max_record_depth) + " deep"; });
        if (layout.script && layout.script->kind != ClassKind::struct_) {
            fail(Fault::unsupported, where, [&] { return std::string() + "an instance of '" + layout.name + "' other than the one its file makes is not supported"; });
        }
        return make_record(layout, where, depth);
    }

    // Fields in order, with their initializers. A script class's fields resolve in its module.
    OPENEM4_NOINLINE Value make_record(const Layout& layout, Location where, std::uint32_t depth) {
        auto store = new_store(layout.fields.size(), where);
        store->layout = &layout;
        if (!layout.script) {
            for (std::size_t i = 0; i < layout.fields.size(); ++i) {
                const Variable& field = *layout.fields[i];
                std::vector<std::uint32_t> dimensions;
                for (const auto& size : field.dimensions) dimensions.push_back(static_cast<std::uint32_t>(std::get<IntegerLiteral>(size->node).value));
                store->slots[i] = create(resolve(field.type, where, nullptr, nullptr), dimensions, where, depth);
            }
            return Record{std::move(store)};
        }
        Enter enter(*this, layout.module, &layout, store, "(fields)", false, where);
        for (std::size_t i = 0; i < layout.fields.size(); ++i) {
            const Variable& field = *layout.fields[i];
            frame().where = field.where;
            store->slots[i] = initial_value(field, resolve(field.type, field.where), depth);
        }
        return Record{std::move(store)};
    }

    // A deep copy, as C++ copies a struct or passes one by value.
    OPENEM4_NOINLINE Value clone(const Value& v, Location where) {
        if (const auto* x = std::get_if<Record>(&v)) {
            auto store = new_store(x->store->slots.size(), where);
            store->layout = x->store->layout;
            for (std::size_t i = 0; i < store->slots.size(); ++i) store->slots[i] = clone(x->store->slots[i], where);
            return Record{std::move(store)};
        }
        if (const auto* x = std::get_if<Array>(&v)) {
            auto store = new_store(x->store->slots.size(), where);
            for (std::size_t i = 0; i < store->slots.size(); ++i) store->slots[i] = clone(x->store->slots[i], where);
            return Array{std::move(store)};
        }
        if (const auto* x = std::get_if<CharArray>(&v)) {
            auto chars = new_chars(x->chars->capacity, where);
            chars->text = x->chars->text;
            return CharArray{std::move(chars)};
        }
        return v;
    }

    OPENEM4_NOINLINE void copy_into(Value& target, const Value& source) {
        if (auto* x = std::get_if<Record>(&target)) {
            const Store& from = *std::get<Record>(source).store;
            for (std::size_t i = 0; i < from.slots.size(); ++i) copy_into(x->store->slots[i], from.slots[i]);
        } else if (auto* y = std::get_if<Array>(&target)) {
            const Store& from = *std::get<Array>(source).store;
            for (std::size_t i = 0; i < from.slots.size(); ++i) copy_into(y->store->slots[i], from.slots[i]);
        } else if (auto* z = std::get_if<CharArray>(&target)) {
            z->chars->text = std::get<CharArray>(source).chars->text;
        } else {
            target = source;
        }
    }

    OPENEM4_NOINLINE void make_constant(Value& v) {
        if (auto* x = std::get_if<CharArray>(&v)) x->chars->constant = true;
        Store* store = nullptr;
        if (auto* x = std::get_if<Array>(&v)) store = x->store.get();
        if (auto* x = std::get_if<Record>(&v)) store = x->store.get();
        if (!store) return;
        store->constant = true;
        for (Value& slot : store->slots) make_constant(slot);
    }

    // A literal's characters are made once per file and not counted toward Limits::memory: the
    // file's size bounds them.
    OPENEM4_NOINLINE std::shared_ptr<Chars> literal(const StringLiteral& text) {
        auto& cached = frame().module->literals[&text];
        if (!cached) {
            cached = std::make_shared<Chars>();
            cached->text = text.bytes.substr(0, text.bytes.find('\0'));
            cached->capacity = cached->text.size() + 1;
            cached->constant = true;
        }
        return cached;
    }

    // ---- Conversions ----

    OPENEM4_NOINLINE bool truth(const Value& v, Location where) {
        if (is_arithmetic(v)) return std::holds_alternative<float>(v) || std::holds_alternative<double>(v) ? as_double(v) != 0 : as_int(v) != 0;
        if (const auto* x = std::get_if<String>(&v)) return x->chars != nullptr;
        if (std::holds_alternative<CharArray>(v)) return true;
        if (const auto* x = std::get_if<Object>(&v)) return x->handle.type != 0;
        if (const auto* x = std::get_if<Pointer>(&v)) return !x->null;
        fail(Fault::script, where, [&] { return std::string() + "a " + spell_value(v) + " is not a condition"; });
    }

    // Converts as an initialization does, or as a C-style cast does when cast is set. Records and
    // arrays are not copied.
    OPENEM4_NOINLINE Value convert(const Value& v, const Shape& to, Location where, bool cast = false) {
        const auto refuse = [&]() -> Value { fail(Fault::script, where, [&] { return std::string() + "cannot convert " + spell_value(v) + " to " + spell(to, host); }); };
        switch (to.of) {
        case Of::void_: return std::monostate{};
        case Of::bool_:
            if (is_arithmetic(v) || std::holds_alternative<String>(v) || std::holds_alternative<Object>(v) || std::holds_alternative<Pointer>(v)) return truth(v, where);
            return refuse();
        case Of::char_:
        case Of::short_:
        case Of::unsigned_short:
        case Of::int_:
        case Of::float_:
        case Of::double_: return is_arithmetic(v) ? numeric(v, to.of) : refuse();
        case Of::string:
            if (const auto* x = std::get_if<String>(&v)) return *x;
            if (const auto* x = std::get_if<CharArray>(&v)) return String{x->chars};
            // A char* that reinterpret_cast made from a pointer to one char (see cast) holds it.
            if (const auto* x = std::get_if<Pointer>(&v); x && points_to_char(*x, where)) return v;
            return is_zero_integer(v) ? Value(String{}) : refuse();
        case Of::object:
            // An array of engine objects passes as a pointer to its first element, as mission 6
            // passes a row of Path mTerroristPathLists[2][6] to a Path* parameter.
            if (const auto* x = std::get_if<Array>(&v); x && objects_of(*x, to.type)) return Pointer{x->store, 0, false};
            if (const auto* x = std::get_if<Object>(&v)) {
                if (x->handle.type == 0) return Object{to.type, {}};
                if (derives(x->type, to.type)) return Object{to.type, x->handle};
                // An unchecked downcast in C++ (inventory section 7). Here the object must be one.
                if (cast && derives(x->handle.type, to.type)) return Object{to.type, x->handle};
                if (cast) fail(Fault::script, where, [&] { return std::string() + "a " + host.type_name(x->handle.type) + " is not a " + host.type_name(to.type); });
                return refuse();
            }
            return is_zero_integer(v) ? Value(Object{to.type, {}}) : refuse();
        case Of::record:
            if (const auto* x = std::get_if<Record>(&v); x && x->store->layout == to.layout) return v;
            return refuse();
        case Of::pointer:
            if (std::holds_alternative<Pointer>(v)) return v;
            if (const auto* x = std::get_if<Array>(&v)) return Pointer{x->store, 0, false};
            return is_zero_integer(v) ? Value(Pointer{}) : refuse();
        }
        return refuse();
    }

    bool constant_target(const Place& place) { return place.store->constant; }

    OPENEM4_NOINLINE void assign(const Place& place, const Value& v, Location where) {
        if (constant_target(place)) fail(Fault::script, where, "cannot assign to a constant");
        Value& slot = place.get();
        if (std::holds_alternative<Array>(slot) || std::holds_alternative<CharArray>(slot)) fail(Fault::script, where, "an array cannot be assigned");
        if (std::holds_alternative<Record>(slot)) {
            const auto* x = std::get_if<Record>(&v);
            if (!x || x->store->layout != std::get<Record>(slot).store->layout) fail(Fault::script, where, [&] { return std::string() + "cannot assign " + spell_value(v) + " to " + spell_value(slot); });
            if (x->store != std::get<Record>(slot).store) copy_into(slot, v);
            return;
        }
        // A wrapper assigned an object of another class takes it through the host's constructor,
        // as C++ converts through a constructor and as Person p = obj does: mission 14 assigns a
        // GameObject* to a Person field.
        if (const auto* to = std::get_if<Object>(&slot)) {
            if (const auto* x = std::get_if<Object>(&v); x && x->handle.type != 0 && !derives(x->type, to->type)) {
                std::vector<Operand> operands{Operand{v, {}}};
                Value made = construct(Shape{.of = Of::object, .type = to->type}, operands, where);
                place.get() = std::move(made);
                return;
            }
        }
        slot = convert(v, shape_of_slot(slot), where);
    }

    OPENEM4_NOINLINE Place deref(const Pointer& pointer, Location where) {
        if (pointer.null) fail(Fault::script, where, "a null pointer is dereferenced");
        std::shared_ptr<Store> store = pointer.store.lock();
        if (!store) fail(Fault::script, where, "a pointer outlived the variable it pointed at");
        if (pointer.index >= store->slots.size()) fail(Fault::script, where, "a pointer is outside its array");
        return {std::move(store), pointer.index};
    }

    // Whether an argument fits a parameter. exact: without converting between kinds.
    OPENEM4_NOINLINE bool accepts(const Operand& operand, const Shape& shape, bool exact) {
        const Value& v = operand.get();
        if (shape.reference) {
            if (!operand.place || operand.place->store->constant) return shape.constant && accepts(Operand{v, {}}, Shape{shape.of, shape.pointee, shape.type, shape.layout}, exact);
            const Shape slot = shape_of_slot(v);
            if (slot.of != shape.of) return false;
            if (shape.of == Of::object) return slot.type == shape.type || (!exact && derives(slot.type, shape.type));
            if (shape.of == Of::record) return slot.layout == shape.layout;
            return true;
        }
        switch (shape.of) {
        case Of::void_: return false;
        case Of::bool_: return exact ? std::holds_alternative<bool>(v) : is_arithmetic(v) || std::holds_alternative<String>(v) || std::holds_alternative<Object>(v) || std::holds_alternative<Pointer>(v);
        case Of::char_:
        case Of::short_:
        case Of::unsigned_short:
        case Of::int_:
            return exact ? is_integral(v) && !std::holds_alternative<bool>(v) : is_arithmetic(v);
        case Of::float_:
        case Of::double_: return exact ? std::holds_alternative<float>(v) || std::holds_alternative<double>(v) : is_arithmetic(v);
        case Of::string: return chars_of(v) || std::holds_alternative<String>(v) || (!exact && is_zero_integer(v));
        case Of::object:
            if (const auto* x = std::get_if<Object>(&v)) return x->handle.type == 0 || x->type == shape.type || (!exact && derives(x->type, shape.type));
            if (const auto* x = std::get_if<Array>(&v)) return !exact && objects_of(*x, shape.type);
            return !exact && is_zero_integer(v);
        case Of::record: {
            const auto* x = std::get_if<Record>(&v);
            return x && x->store->layout == shape.layout;
        }
        case Of::pointer: {
            if (!exact && is_zero_integer(v)) return true;
            const Value* target = nullptr;
            if (const auto* x = std::get_if<Array>(&v)) target = x->store->slots.empty() ? nullptr : &x->store->slots[0];
            if (const auto* x = std::get_if<Pointer>(&v)) {
                if (x->null) return true;
                std::shared_ptr<Store> store = x->store.lock();
                if (!store || x->index >= store->slots.size()) return false;
                return shape.pointee == Of::void_ || points_at(store->slots[x->index], shape);
            }
            return target && (shape.pointee == Of::void_ || points_at(*target, shape));
        }
        }
        return false;
    }

    // Whether an array holds engine objects of a class or one derived from it.
    bool objects_of(const Array& array, TypeId type) {
        if (array.store->slots.empty()) return false;
        const auto* first = std::get_if<Object>(&array.store->slots[0]);
        return first && derives(first->type, type);
    }

    bool points_to_char(const Pointer& pointer, Location where) {
        return !pointer.null && std::holds_alternative<std::int8_t>(deref(pointer, where).get());
    }

    OPENEM4_NOINLINE bool points_at(const Value& target, const Shape& shape) {
        if (of_value(target) != shape.pointee) return false;
        return shape.pointee != Of::record || std::get<Record>(target).store->layout == shape.layout;
    }

    // ---- Names ----

    std::optional<Place> local(std::string_view name) {
        auto& locals = frame().locals;
        for (auto local = locals.rbegin(); local != locals.rend(); ++local) {
            if (local->name == name) return local->place;
        }
        return std::nullopt;
    }

    void bind(std::string_view name, Place place) {
        // Locals have function scope: one declared in a block stays visible after it, and a name
        // declared again, in the same block or an inner one, is the same name given a new
        // variable (inventory section 2; probe 5 in section 8 would settle what the original does).
        auto& locals = frame().locals;
        for (Local& local : locals) {
            if (local.name == name) {
                local.place = std::move(place);
                return;
            }
        }
        locals.push_back({name, std::move(place)});
    }

    OPENEM4_NOINLINE Operand lookup(const Name& name, Location where) {
        Frame& current = frame();
        ModuleData& module = *current.module;
        if (name.scope.empty()) {
            if (std::optional<Place> place = local(name.name)) return {{}, std::move(place)};
            if (const Layout* owner = current.owner) {
                if (const auto field = owner->field_index.find(name.name); field != owner->field_index.end()) {
                    if (!current.self) fail(Fault::script, where, [&] { return std::string() + "'" + name.name + "' is a field of '" + owner->name + "', and '" + label(current) + "' runs without an instance"; });
                    return {{}, Place{current.self, field->second}};
                }
                if (const auto found = owner->enumerators.find(name.name); found != owner->enumerators.end()) return {found->second, {}};
            }
            if (const auto found = module.globals.find(name.name); found != module.globals.end()) return {{}, found->second};
            if (const auto found = module.enumerators.find(name.name); found != module.enumerators.end()) return {found->second, {}};
            if (const auto found = module.failed.find(name.name); found != module.failed.end()) {
                fail(Fault::script, where, [&] { return std::string() + "global '" + name.name + "' did not initialize: " + found->second; });
            }
            if (const Value* constant = host.constant("", name.name)) return {*constant, {}};
            fail(Fault::unregistered, where, [&] { return std::string() + "'" + name.name + "' is not declared or registered"; });
        }
        if (const auto found = module.classes.find(name.scope); found != module.classes.end()) {
            ready(*found->second, where);
            if (const auto value = found->second->enumerators.find(name.name); value != found->second->enumerators.end()) return {value->second, {}};
        }
        if (module.enums.contains(name.scope)) {
            if (const auto found = module.enumerators.find(name.name); found != module.enumerators.end()) return {found->second, {}};
        }
        if (const Value* constant = host.constant(name.scope, name.name)) return {*constant, {}};
        fail(Fault::unregistered, where, [&] { return std::string() + "'" + name.scope + "::" + name.name + "' is not declared or registered"; });
    }

    // ---- Statements ----

    Flow exec(const Statement& statement) {
        const Nest nest(*this, statement.where);
        step(statement.where);
        frame().where = statement.where;
        const auto& node = statement.node;
        if (const auto* x = std::get_if<ExpressionStatement>(&node)) {
            eval(x->expression);
            return Flow::next;
        }
        if (const auto* x = std::get_if<Declaration>(&node)) {
            declare(*x);
            return Flow::next;
        }
        if (const auto* x = std::get_if<If>(&node)) return exec_if(*x);
        if (const auto* x = std::get_if<Block>(&node)) return exec_block(x->statements);
        if (const auto* x = std::get_if<Return>(&node)) {
            frame().result = x->value ? eval(*x->value) : Value{};
            return Flow::return_;
        }
        if (const auto* x = std::get_if<For>(&node)) return exec_for(*x);
        if (const auto* x = std::get_if<While>(&node)) return exec_while(*x);
        if (const auto* x = std::get_if<Switch>(&node)) return exec_switch(*x);
        if (std::holds_alternative<Break>(node)) return Flow::break_;
        if (std::holds_alternative<Continue>(node)) return Flow::continue_;
        return Flow::next;  // Empty.
    }

    Flow exec_block(const std::vector<Statement>& statements) {
        for (const Statement& statement : statements) {
            if (const Flow flow = exec(statement); flow != Flow::next) return flow;
        }
        return Flow::next;
    }

    OPENEM4_NOINLINE Flow exec_if(const If& statement) {
        for (const Branch& branch : statement.branches) {
            if (truth(eval(branch.condition), branch.condition.where)) return exec(*branch.body);
        }
        return statement.otherwise ? exec(*statement.otherwise) : Flow::next;
    }

    OPENEM4_NOINLINE Flow exec_while(const While& loop) {
        while (truth(eval(loop.condition), loop.condition.where)) {
            const Flow flow = exec(*loop.body);
            if (flow == Flow::break_) break;
            if (flow == Flow::return_) return flow;
        }
        return Flow::next;
    }

    OPENEM4_NOINLINE Flow exec_for(const For& loop) {
        if (loop.init) exec(*loop.init);
        for (;;) {
            if (loop.condition && !truth(eval(*loop.condition), loop.condition->where)) break;
            const Flow flow = exec(*loop.body);
            if (flow == Flow::break_) break;
            if (flow == Flow::return_) return flow;
            if (loop.step) eval(*loop.step);
        }
        return Flow::next;
    }

    OPENEM4_NOINLINE Flow exec_switch(const Switch& choice) {
        const Value subject = eval(choice.subject);
        std::size_t start = choice.body.size() + 1;
        for (const Case& label : choice.cases) {
            if (label.value && equal(subject, eval(*label.value), label.where)) {
                start = label.first;
                break;
            }
        }
        if (start > choice.body.size()) {
            const auto fallback = std::ranges::find_if(choice.cases, [](const Case& label) { return !label.value; });
            if (fallback == choice.cases.end()) return Flow::next;
            start = fallback->first;
        }
        for (std::size_t i = start; i < choice.body.size(); ++i) {
            const Flow flow = exec(choice.body[i]);
            if (flow == Flow::break_) return Flow::next;
            if (flow != Flow::next) return flow;
        }
        return Flow::next;
    }

    OPENEM4_NOINLINE std::vector<std::uint32_t> dimensions(const Variable& variable, std::uint32_t inferred) {
        if (variable.dimensions.size() > max_dimensions) fail(Fault::limit, variable.where, [&] { return std::string() + "an array has more than " + std::to_string(max_dimensions) + " dimensions"; });
        std::vector<std::uint32_t> sizes;
        for (const auto& size : variable.dimensions) {
            if (!size) {
                if (&size != &variable.dimensions.front() || inferred == 0) fail(Fault::script, variable.where, [&] { return std::string() + "the size of '" + variable.name + "' is not given"; });
                sizes.push_back(inferred);
                continue;
            }
            // MT sizes arrays by a variable (inventory section 2), so a size is any integer.
            const Value value = eval(*size);
            if (!is_integral(value)) fail(Fault::script, size->where, [&] { return std::string() + "an array size must be an integer, not " + spell_value(value); });
            const std::int32_t count = as_int(value);
            if (count <= 0) fail(Fault::script, size->where, [&] { return std::string() + "array '" + variable.name + "' has size " + std::to_string(count); });
            sizes.push_back(static_cast<std::uint32_t>(count));
        }
        return sizes;
    }

    // The value a declaration gives a variable or field.
    OPENEM4_NOINLINE Value initial_value(const Variable& variable, const Shape& shape, std::uint32_t depth = 0) {
        const Location where = variable.where;
        if (!variable.dimensions.empty()) {
            std::uint32_t inferred = 0;
            if (const auto* list = std::get_if<BraceList>(&variable.initializer)) {
                // Items per element of the first dimension. A string fills a whole char array.
                std::uint64_t per = 1;
                const std::size_t last = variable.dimensions.size() - (shape.of == Of::char_ ? 1 : 0);
                for (std::size_t i = 1; i < last; ++i) {
                    if (const auto& size = variable.dimensions[i]) per = std::min<std::uint64_t>(per * static_cast<std::uint64_t>(std::max(1, as_int(eval(*size)))), 1ull << 32);
                }
                inferred = static_cast<std::uint32_t>(std::min<std::uint64_t>((list->items.size() + per - 1) / per, std::numeric_limits<std::uint32_t>::max()));
            } else if (const auto* value = std::get_if<Expression>(&variable.initializer)) {
                if (const auto* text = std::get_if<StringLiteral>(&value->node)) inferred = static_cast<std::uint32_t>(text->bytes.size() + 1);
            }
            const std::vector<std::uint32_t> sizes = dimensions(variable, inferred);
            Value result = create(shape, sizes, where, depth);
            if (const auto* list = std::get_if<BraceList>(&variable.initializer)) {
                fill_all(result, list->items, where);
            } else if (const auto* value = std::get_if<Expression>(&variable.initializer)) {
                auto* array = std::get_if<CharArray>(&result);
                const Value text = eval(*value);
                const Chars* chars = chars_of(text);
                if (!array || !chars) fail(Fault::script, where, [&] { return std::string() + "array '" + variable.name + "' cannot be initialized from " + spell_value(text); });
                set_text(*array->chars, chars->text, where);
            } else if (std::holds_alternative<Arguments>(variable.initializer)) {
                fail(Fault::script, where, [&] { return std::string() + "array '" + variable.name + "' cannot take constructor arguments"; });
            }
            return result;
        }
        if (const auto* value = std::get_if<Expression>(&variable.initializer)) {
            // Mission d01 declares `const char NAME_TRIGGER_HALFWAY = "halfway";`, a char and not
            // a char array, and the original loads that file (inventory section 2). There, a char
            // initialized from a string literal holds the string's first (section 8, third probe run).
            if (shape.of == Of::char_ && std::holds_alternative<StringLiteral>(value->node)) {
                const std::shared_ptr<Chars> held = literal(std::get<StringLiteral>(value->node));
                return convert(std::int32_t{held->text.empty() ? '\0' : held->text[0]}, shape, value->where);
            }
            Operand operand = evaluate(*value);
            // Vehicle v = Caller constructs a wrapper as Vehicle v(Caller) does (inventory section 2).
            if ((shape.of == Of::object && !variable.type.pointer) || shape.of == Of::record) {
                std::vector<Operand> operands;
                operands.push_back(std::move(operand));
                return construct(shape, operands, value->where, depth);
            }
            return convert(operand.get(), shape, value->where);
        }
        if (const auto* arguments = std::get_if<Arguments>(&variable.initializer)) {
            std::vector<Operand> operands = evaluate_all(arguments->items);
            return construct(shape, operands, where, depth);
        }
        Value result = create(shape, {}, where, depth);
        if (const auto* list = std::get_if<BraceList>(&variable.initializer)) fill_all(result, list->items, where);
        return result;
    }

    OPENEM4_NOINLINE void set_text(Chars& chars, std::string_view text, Location where) {
        if (text.size() >= chars.capacity) fail(Fault::script, where, [&] { return std::string() + "a string of " + std::to_string(text.size()) + " bytes does not fit a char[" + std::to_string(chars.capacity) + "]"; });
        chars.text = text;
    }

    OPENEM4_NOINLINE void fill_all(Value& target, const std::vector<Expression>& items, Location where) {
        std::size_t next = 0;
        fill(target, items, next, where);
        if (next < items.size()) fail(Fault::script, items[next].where, "too many initializers");
    }

    // Braces fill an array or struct in order, the nested ones too, as C does without inner braces.
    OPENEM4_NOINLINE void fill(Value& target, const std::vector<Expression>& items, std::size_t& next, Location where) {
        Store* store = nullptr;
        if (auto* x = std::get_if<Array>(&target)) store = x->store.get();
        if (auto* x = std::get_if<Record>(&target)) store = x->store.get();
        if (store) {
            for (Value& slot : store->slots) {
                if (next == items.size()) return;
                fill(slot, items, next, where);
            }
            return;
        }
        const Expression& item = items[next++];
        if (auto* x = std::get_if<CharArray>(&target)) {
            const Value text = eval(item);
            const Chars* chars = chars_of(text);
            if (!chars) fail(Fault::script, item.where, [&] { return std::string() + "a char array cannot be initialized from " + spell_value(text); });
            set_text(*x->chars, chars->text, item.where);
            return;
        }
        target = convert(eval(item), shape_of_slot(target), item.where);
    }

    OPENEM4_NOINLINE void declare(const Declaration& declaration) {
        for (const Variable& variable : declaration.variables) {
            step(variable.where);
            if (declaration.is_static) {
                auto& statics = frame().module->statics;
                if (const auto found = statics.find(&variable); found != statics.end()) {
                    bind(variable.name, found->second);
                    continue;
                }
                Place place = make_variable(variable);
                statics.emplace(&variable, place);
                bind(variable.name, std::move(place));
                continue;
            }
            const Shape shape = resolve(variable.type, variable.where);
            if (shape.reference) {
                const auto* value = std::get_if<Expression>(&variable.initializer);
                if (!value) fail(Fault::script, variable.where, [&] { return std::string() + "reference '" + variable.name + "' is not initialized"; });
                Operand operand = evaluate(*value);
                if (!operand.place || !accepts(operand, shape, false)) fail(Fault::script, value->where, [&] { return std::string() + "reference '" + variable.name + "' cannot refer to " + spell_value(operand.get()); });
                bind(variable.name, *operand.place);
                continue;
            }
            bind(variable.name, make_variable(variable));
        }
    }

    OPENEM4_NOINLINE Place make_variable(const Variable& variable) {
        const Shape shape = resolve(variable.type, variable.where);
        Value value = initial_value(variable, shape);
        auto store = new_store(1, variable.where);
        store->slots[0] = std::move(value);
        if (variable.type.is_const && !variable.type.pointer) {
            make_constant(store->slots[0]);
            store->constant = true;
        }
        return {std::move(store), 0};
    }

    // ---- Expressions ----

    OPENEM4_NOINLINE std::vector<Operand> evaluate_all(const std::vector<Expression>& expressions) {
        std::vector<Operand> operands;
        operands.reserve(expressions.size());
        for (const Expression& expression : expressions) operands.push_back(evaluate(expression));
        return operands;
    }

    // Names, fields, elements and pointees may be variables. Other expressions only have values.
    static bool may_be_variable(const Expression& expression) {
        const auto& node = expression.node;
        if (const auto* x = std::get_if<Unary>(&node)) return x->op == UnaryOp::dereference;
        return std::holds_alternative<Name>(node) || std::holds_alternative<Member>(node) || std::holds_alternative<Subscript>(node);
    }

    // An expression's value, and its place if it is a variable.
    Operand evaluate(const Expression& expression) {
        if (!may_be_variable(expression)) return {compute(expression), {}};
        return reference(expression);
    }

    OPENEM4_NOINLINE Operand reference(const Expression& expression) {
        const Nest nest(*this, expression.where);
        step(expression.where);
        const auto& node = expression.node;
        if (const auto* x = std::get_if<Name>(&node)) return lookup(*x, expression.where);
        if (const auto* x = std::get_if<Member>(&node)) return member(*x, expression.where);
        if (const auto* x = std::get_if<Subscript>(&node)) return subscript(*x, expression.where);
        Value pointer = eval(*std::get<Unary>(node).operand);
        if (std::holds_alternative<Object>(pointer)) return {std::move(pointer), {}};  // *obj is the wrapper of obj.
        if (const auto* p = std::get_if<Pointer>(&pointer)) return {{}, deref(*p, expression.where)};
        fail(Fault::script, expression.where, [&] { return std::string() + "a " + spell_value(pointer) + " cannot be dereferenced"; });
    }

    Value eval(const Expression& expression) {
        if (!may_be_variable(expression)) return compute(expression);
        return value_of(expression);
    }

    OPENEM4_NOINLINE Value value_of(const Expression& expression) {
        Operand operand = reference(expression);
        if (operand.place) return operand.place->get();
        return std::move(operand.value);
    }

    Place place_of(const Expression& expression) {
        Operand operand = evaluate(expression);
        if (operand.place) return std::move(*operand.place);
        if (std::holds_alternative<Subscript>(expression.node)) fail(Fault::unsupported, expression.where, "writing one character of a string is not supported");
        fail(Fault::script, expression.where, "this expression is not a variable");
    }

    OPENEM4_NOINLINE Value compute(const Expression& expression) {
        const Nest nest(*this, expression.where);
        step(expression.where);
        const Location where = expression.where;
        const auto& node = expression.node;
        if (const auto* x = std::get_if<IntegerLiteral>(&node)) return wrap(x->value);
        if (const auto* x = std::get_if<FloatLiteral>(&node)) return x->single ? Value(static_cast<float>(x->value)) : Value(x->value);
        if (const auto* x = std::get_if<StringLiteral>(&node)) return String{literal(*x)};
        if (const auto* x = std::get_if<BoolLiteral>(&node)) return x->value;
        if (const auto* x = std::get_if<Binary>(&node)) return binary(*x, where);
        if (const auto* x = std::get_if<Unary>(&node)) return unary(*x, where);
        if (const auto* x = std::get_if<Assign>(&node)) return assignment(*x, where);
        if (const auto* x = std::get_if<Call>(&node)) return call_expression(*x, where);
        if (const auto* x = std::get_if<Conditional>(&node)) return truth(eval(*x->condition), x->condition->where) ? eval(*x->then) : eval(*x->otherwise);
        if (const auto* x = std::get_if<Cast>(&node)) return cast(*x, where);
        fail(Fault::unsupported, where, "delete is not supported");  // Only the editor's sprayer deletes (inventory section 7).
    }

    OPENEM4_NOINLINE Operand member(const Member& access, Location where) {
        Operand object = evaluate(*access.object);
        Value receiver = object.get();
        // '->' on a wrapper and '.' on a pointer mean the same (inventory section 2).
        if (const auto* p = std::get_if<Pointer>(&receiver)) receiver = deref(*p, where).get();
        if (const auto* x = std::get_if<Record>(&receiver)) {
            const Layout& layout = *x->store->layout;
            if (const auto field = layout.field_index.find(access.name); field != layout.field_index.end()) return {{}, Place{x->store, field->second}};
            fail(Fault::script, where, [&] { return std::string() + "'" + layout.name + "' has no field '" + access.name + "'"; });
        }
        fail(Fault::script, where, [&] { return std::string() + "a " + spell_value(receiver) + " has no field '" + access.name + "'"; });
    }

    OPENEM4_NOINLINE Operand subscript(const Subscript& access, Location where) {
        Operand array = evaluate(*access.array);
        const Value index_value = eval(*access.index);
        if (!is_integral(index_value)) fail(Fault::script, access.index->where, [&] { return std::string() + "an index must be an integer, not " + spell_value(index_value); });
        const std::int64_t index = as_int(index_value);
        const Value& base = array.get();
        if (const Chars* chars = chars_of(base)) {
            if (index < 0 || static_cast<std::size_t>(index) >= chars->capacity) fail(Fault::script, where, [&] { return std::string() + "index " + std::to_string(index) + " is outside a char[" + std::to_string(chars->capacity) + "]"; });
            const auto at = static_cast<std::size_t>(index);
            return {static_cast<std::int8_t>(at < chars->text.size() ? chars->text[at] : 0), {}};
        }
        if (std::holds_alternative<String>(base)) fail(Fault::script, where, "a null string is indexed");
        std::shared_ptr<Store> store;
        std::int64_t at = index;
        if (const auto* x = std::get_if<Array>(&base)) store = x->store;
        if (const auto* x = std::get_if<Pointer>(&base)) {
            store = deref(*x, where).store;
            at += x->index;
        }
        if (!store) fail(Fault::script, where, [&] { return std::string() + "a " + spell_value(base) + " cannot be indexed"; });
        if (at < 0 || static_cast<std::size_t>(at) >= store->slots.size()) {
            fail(Fault::script, where, [&] { return std::string() + "index " + std::to_string(index) + " is outside an array of " + std::to_string(store->slots.size()); });
        }
        return {{}, Place{std::move(store), static_cast<std::uint32_t>(at)}};
    }

    OPENEM4_NOINLINE Value cast(const Cast& conversion, Location where) {
        const Shape shape = resolve(conversion.type, where);
        const Value v = eval(*conversion.operand);
        if (conversion.reinterpret) {
            // Missions write through ActionCallback parameters this way (inventory section 7).
            // Only a pointer to what the cast names passes.
            const auto* pointer = std::get_if<Pointer>(&v);
            // char* is a string here, but mission 9 writes one char through a parameter cast to
            // char*. A pointer to a char stays that pointer.
            if (pointer && shape.of == Of::string && points_to_char(*pointer, where)) return v;
            if (!pointer || shape.of != Of::pointer) fail(Fault::unsupported, where, [&] { return std::string() + "reinterpret_cast<" + spell(shape, host) + "> of a " + spell_value(v) + " is not supported"; });
            if (!pointer->null && shape.pointee != Of::void_ && !points_at(deref(*pointer, where).get(), shape)) {
                fail(Fault::unsupported, where, [&] { return std::string() + "reinterpret_cast<" + spell(shape, host) + "> of a pointer to " + spell_value(deref(*pointer, where).get()) + " is not supported"; });
            }
            return v;
        }
        return convert(v, shape, where, true);
    }

    OPENEM4_NOINLINE Value unary(const Unary& operation, Location where) {
        switch (operation.op) {
        case UnaryOp::logical_not: return !truth(eval(*operation.operand), where);
        case UnaryOp::negate: {
            const Value v = eval(*operation.operand);
            if (is_host_record(v)) return host_negate(v, where);
            if (!is_arithmetic(v)) fail(Fault::script, where, [&] { return std::string() + "a " + spell_value(v) + " cannot be negated"; });
            if (const auto* x = std::get_if<double>(&v)) return -*x;
            if (const auto* x = std::get_if<float>(&v)) return -*x;
            return wrap(-static_cast<std::int64_t>(as_int(v)));
        }
        case UnaryOp::address_of: {
            const Place place = place_of(*operation.operand);
            const Value& slot = place.get();
            // &wrapper is the pointer it wraps; &array is its first character for a char array.
            if (std::holds_alternative<Object>(slot)) return slot;
            if (const auto* x = std::get_if<CharArray>(&slot)) return String{x->chars};
            return Pointer{place.store, place.index, false};
        }
        case UnaryOp::dereference: return eval(*operation.operand);  // Reached only through evaluate().
        default: break;
        }
        const Place place = place_of(*operation.operand);
        const Value old = place.get();
        if (!is_arithmetic(old) || std::holds_alternative<bool>(old)) fail(Fault::script, where, [&] { return std::string() + "a " + spell_value(old) + " cannot be incremented or decremented"; });
        const bool increment = operation.op == UnaryOp::pre_increment || operation.op == UnaryOp::post_increment;
        assign(place, arithmetic(increment ? BinaryOp::add : BinaryOp::subtract, old, std::int32_t{1}, where), where);
        return operation.op == UnaryOp::pre_increment || operation.op == UnaryOp::pre_decrement ? place.get() : old;
    }

    OPENEM4_NOINLINE Value assignment(const Assign& operation, Location where) {
        const Place place = place_of(*operation.target);
        Value v = eval(*operation.value);
        if (operation.op != AssignOp::assign && is_host_record(place.get())) {
            host_compound(operation.op, place, v, where);
            return place.get();
        }
        if (operation.op != AssignOp::assign) {
            constexpr BinaryOp ops[]{BinaryOp::add, BinaryOp::add, BinaryOp::subtract, BinaryOp::multiply, BinaryOp::divide, BinaryOp::remainder, BinaryOp::bit_and, BinaryOp::bit_or};
            v = arithmetic(ops[static_cast<int>(operation.op)], place.get(), v, where);
        }
        assign(place, v, where);
        return place.get();
    }

    OPENEM4_NOINLINE Value binary(const Binary& operation, Location where) {
        if (operation.op == BinaryOp::logical_and) return truth(eval(*operation.left), where) && truth(eval(*operation.right), where);
        if (operation.op == BinaryOp::logical_or) return truth(eval(*operation.left), where) || truth(eval(*operation.right), where);
        const Value left = eval(*operation.left);
        const Value right = eval(*operation.right);
        if (is_host_record(left) || is_host_record(right)) return host_binary(operation.op, left, right, where);
        if (operation.op == BinaryOp::equal) return equal(left, right, where);
        if (operation.op == BinaryOp::not_equal) return !equal(left, right, where);
        return arithmetic(operation.op, left, right, where);
    }

    // == and != compare strings by their text (inventory section 2: missions compare and switch
    // on action names). A string or handle against 0 or NULL tests for null.
    OPENEM4_NOINLINE bool equal(const Value& left, const Value& right, Location where) {
        if (is_arithmetic(left) && is_arithmetic(right)) return std::get<bool>(arithmetic(BinaryOp::equal, left, right, where));
        const bool left_string = std::holds_alternative<String>(left) || std::holds_alternative<CharArray>(left);
        const bool right_string = std::holds_alternative<String>(right) || std::holds_alternative<CharArray>(right);
        if (left_string && right_string) {
            const Chars* a = chars_of(left);
            const Chars* b = chars_of(right);
            return a && b ? a->text == b->text : a == b;
        }
        if (left_string && is_zero_integer(right)) return chars_of(left) == nullptr;
        if (right_string && is_zero_integer(left)) return chars_of(right) == nullptr;
        const auto* a = std::get_if<Object>(&left);
        const auto* b = std::get_if<Object>(&right);
        if (a && b) return a->handle == b->handle;
        if (a && is_zero_integer(right)) return a->handle.type == 0;
        if (b && is_zero_integer(left)) return b->handle.type == 0;
        const auto* p = std::get_if<Pointer>(&left);
        const auto* q = std::get_if<Pointer>(&right);
        if (p && q) return p->null == q->null && (p->null || (!p->store.owner_before(q->store) && !q->store.owner_before(p->store) && p->index == q->index));
        if (p && is_zero_integer(right)) return p->null;
        if (q && is_zero_integer(left)) return q->null;
        refuse_operator(left, right, where);
        fail(Fault::script, where, [&] { return std::string() + "a " + spell_value(left) + " cannot be compared with a " + spell_value(right); });
    }

    static bool is_host_record(const Value& v) {
        const auto* x = std::get_if<Record>(&v);
        return x && x->store->layout->host != 0;
    }

    // An operator on a host struct, such as Vector's - (inventory section 4), is the host's
    // operator function of that name. The runtime gives a struct no operator of its own.
    // The operands are made here, not in the recursive evaluator's frames.
    OPENEM4_NOINLINE Value host_operator(std::string_view symbol, std::vector<Operand>& operands, Location where) {
        const std::string name = "operator" + std::string(symbol);
        const std::vector<NativeEntry>* entries = host.function("", name);
        if (!entries) fail(Fault::unregistered, where, [&] { return "operator '" + std::string(symbol) + "' on " + spell_operands(operands) + " is not registered"; });
        return invoke_native(*entries, name, {}, operands, where);
    }

    OPENEM4_NOINLINE Value host_binary(BinaryOp op, const Value& left, const Value& right, Location where) {
        constexpr const char* symbols[]{"||", "&&", "|", "&", "==", "!=", "<", ">", "<=", ">=", "+", "-", "*", "/", "%"};
        std::vector<Operand> operands;
        operands.push_back({left, {}});
        operands.push_back({right, {}});
        return host_operator(symbols[static_cast<int>(op)], operands, where);
    }

    OPENEM4_NOINLINE Value host_negate(const Value& v, Location where) {
        std::vector<Operand> operands;
        operands.push_back({v, {}});
        return host_operator("-", operands, where);
    }

    // C++ runs the struct's own operator+= and the like, which changes it through its reference.
    OPENEM4_NOINLINE void host_compound(AssignOp op, const Place& place, const Value& v, Location where) {
        constexpr const char* symbols[]{"=", "+=", "-=", "*=", "/=", "%=", "&=", "|="};
        if (constant_target(place)) fail(Fault::script, where, "cannot assign to a constant");
        std::vector<Operand> operands;
        operands.push_back({{}, place});
        operands.push_back({v, {}});
        host_operator(symbols[static_cast<int>(op)], operands, where);
    }

    // A script struct has no operators: the dialect declares none (inventory section 2). A host
    // struct's are dispatched before this is reached, except in a switch, which takes none.
    OPENEM4_NOINLINE void refuse_operator(const Value& left, const Value& right, Location where) {
        const Value& record = std::holds_alternative<Record>(left) ? left : right;
        if (!std::holds_alternative<Record>(record)) return;
        fail(Fault::unsupported, where, [&] { return "operators on '" + std::get<Record>(record).store->layout->name + "' are not supported"; });
    }

    OPENEM4_NOINLINE Value arithmetic(BinaryOp op, const Value& left, const Value& right, Location where) {
        if (!is_arithmetic(left) || !is_arithmetic(right)) {
            refuse_operator(left, right, where);
            fail(Fault::script, where, [&] { return std::string() + "no arithmetic on a " + spell_value(left) + " and a " + spell_value(right); });
        }
        const bool is_double = std::holds_alternative<double>(left) || std::holds_alternative<double>(right);
        const bool is_float = !is_double && (std::holds_alternative<float>(left) || std::holds_alternative<float>(right));
        if (is_double || is_float) {
            if (op == BinaryOp::remainder || op == BinaryOp::bit_and || op == BinaryOp::bit_or) fail(Fault::script, where, "no '%', '&' or '|' on floating point numbers");
            if (is_float) {
                const float a = as_float(left), b = as_float(right);
                switch (op) {
                case BinaryOp::add: return a + b;
                case BinaryOp::subtract: return a - b;
                case BinaryOp::multiply: return a * b;
                case BinaryOp::divide: return a / b;
                case BinaryOp::equal: return a == b;
                case BinaryOp::less: return a < b;
                case BinaryOp::greater: return a > b;
                case BinaryOp::less_equal: return a <= b;
                default: return a >= b;
                }
            }
            const double a = as_double(left), b = as_double(right);
            switch (op) {
            case BinaryOp::add: return a + b;
            case BinaryOp::subtract: return a - b;
            case BinaryOp::multiply: return a * b;
            case BinaryOp::divide: return a / b;
            case BinaryOp::equal: return a == b;
            case BinaryOp::less: return a < b;
            case BinaryOp::greater: return a > b;
            case BinaryOp::less_equal: return a <= b;
            default: return a >= b;
            }
        }
        const std::int64_t a = as_int(left), b = as_int(right);
        switch (op) {
        case BinaryOp::add: return wrap(a + b);
        case BinaryOp::subtract: return wrap(a - b);
        case BinaryOp::multiply: return wrap(a * b);
        case BinaryOp::divide:
        case BinaryOp::remainder:
            // x86 faults on both, as the original would; C++ leaves them undefined.
            if (b == 0) fail(Fault::script, where, "integer division by zero");
            if (a == std::numeric_limits<std::int32_t>::min() && b == -1) fail(Fault::script, where, "integer division overflows");
            return static_cast<std::int32_t>(op == BinaryOp::divide ? a / b : a % b);
        case BinaryOp::bit_and: return static_cast<std::int32_t>(a & b);
        case BinaryOp::bit_or: return static_cast<std::int32_t>(a | b);
        case BinaryOp::equal: return a == b;
        case BinaryOp::less: return a < b;
        case BinaryOp::greater: return a > b;
        case BinaryOp::less_equal: return a <= b;
        default: return a >= b;
        }
    }

    // ---- Calls ----

    OPENEM4_NOINLINE Value call_expression(const Call& call, Location where) {
        std::vector<Operand> operands = evaluate_all(call.arguments);
        frame().where = where;
        if (const auto* name = std::get_if<Name>(&call.callee->node)) {
            return name->scope.empty() ? call_unqualified(name->name, operands, where) : call_qualified(*name, operands, where);
        }
        if (const auto* access = std::get_if<Member>(&call.callee->node)) {
            Operand object = evaluate(*access->object);
            frame().where = where;
            return call_method(object.get(), access->name, operands, where, access->arrow);
        }
        fail(Fault::script, where, "this expression cannot be called");
    }

    OPENEM4_NOINLINE const std::vector<NativeEntry>* host_method(TypeId type, std::string_view name) {
        for (; type != 0; type = host.type(type).base) {
            const auto& methods = host.type(type).methods;
            if (const auto found = methods.find(name); found != methods.end()) return &found->second;
        }
        return nullptr;
    }

    OPENEM4_NOINLINE const std::vector<const Function*>* script_method(const Layout& layout, std::string_view name) {
        const auto found = layout.methods.find(name);
        return found == layout.methods.end() ? nullptr : &found->second;
    }

    OPENEM4_NOINLINE Value base_call(const Layout& layout, const std::shared_ptr<Store>& self, const std::vector<NativeEntry>& entries, std::string_view name,
                    std::vector<Operand>& operands, Location where) {
        if (!self) fail(Fault::script, where, [&] { return std::string() + "'" + std::string(name) + "' needs an instance of '" + layout.name + "', and there is none"; });
        return invoke_native(entries, host.type_name(layout.base) + "::" + std::string(name), self->base, operands, where);
    }

    OPENEM4_NOINLINE Value call_unqualified(const std::string& name, std::vector<Operand>& operands, Location where) {
        const Frame& current = frame();
        if (const Layout* owner = current.owner) {
            if (const auto* methods = script_method(*owner, name)) return invoke_script(*methods, owner, current.self, operands, where);
            if (owner->base != 0) {
                if (const auto* entries = host_method(owner->base, name)) return base_call(*owner, current.self, *entries, name, operands, where);
            }
        }
        ModuleData& module = *current.module;
        if (const auto found = module.functions.find(name); found != module.functions.end()) return invoke_script(found->second, nullptr, nullptr, operands, where);
        if (const auto* entries = host.function("", name)) return invoke_native(*entries, name, {}, operands, where);
        if (const std::optional<Shape> type = type_named(name, module, current.owner)) return construct(*type, operands, where);
        if (local(name) || module.globals.contains(name) || module.enumerators.contains(name) || host.constant("", name)) {
            fail(Fault::script, where, [&] { return std::string() + "'" + name + "' is not a function"; });
        }
        fail(Fault::unregistered, where, [&] {
            std::string message = "function '" + name + spell_operands(operands) + "' is not declared or registered";
            if (current.owner && current.owner->base == 0 && current.owner->script && !current.owner->script->base.empty()) {
                message += ", and base class '" + current.owner->script->base + "' is not registered";
            }
            return message;
        });
    }

    // The type a name such as Vector in Vector(1, 2, 3) declares, if it names one.
    OPENEM4_NOINLINE std::optional<Shape> type_named(const std::string& name, ModuleData& module, const Layout* owner) {
        const Named type = named(Name{.scope = {}, .name = name}, &module, owner);
        if (type.of == Of::void_) return std::nullopt;
        return shape_of(Type{.name = {.scope = {}, .name = name}}, type);
    }

    OPENEM4_NOINLINE Value call_qualified(const Name& name, std::vector<Operand>& operands, Location where) {
        const Frame& current = frame();
        ModuleData& module = *current.module;
        if (const auto found = module.classes.find(name.scope); found != module.classes.end()) {
            const Layout& layout = *found->second;
            // MT calls methods of helper classes as Class::f() (inventory section 2). The class's
            // instance receives the call if the file makes one; otherwise there is no instance.
            std::shared_ptr<Store> self = &layout == current.owner ? current.self : instance_of(module, layout);
            if (const auto* methods = script_method(layout, name.name)) return invoke_script(*methods, &layout, self, operands, where);
            if (layout.base != 0) {
                if (const auto* entries = host_method(layout.base, name.name)) return base_call(layout, self, *entries, name.name, operands, where);
            }
        }
        if (const TypeId type = host.find_type(name.scope); type != 0) {
            const auto& statics = host.type(type).statics;
            if (const auto found = statics.find(name.name); found != statics.end()) return invoke_native(found->second, name.scope + "::" + name.name, {}, operands, where);
            if (const auto* entries = host_method(type, name.name)) {
                const Layout* owner = current.owner;
                if (owner && owner->base != 0 && derives(owner->base, type)) return base_call(*owner, current.self, *entries, name.name, operands, where);
                fail(Fault::script, where, [&] { return std::string() + "'" + name.scope + "::" + name.name + "' is a method and needs an object"; });
            }
        }
        if (const auto* entries = host.function(name.scope, name.name)) return invoke_native(*entries, name.scope + "::" + name.name, {}, operands, where);
        fail(Fault::unregistered, where, [&] { return std::string() + "function '" + name.scope + "::" + name.name + spell_operands(operands) + "' is not declared or registered"; });
    }

    OPENEM4_NOINLINE Value call_method(const Value& object, const std::string& name, std::vector<Operand>& operands, Location where, bool arrow) {
        Value receiver = object;
        if (const auto* p = std::get_if<Pointer>(&receiver)) receiver = deref(*p, where).get();
        if (const auto* x = std::get_if<Object>(&receiver)) {
            if (const auto* entries = host_method(x->type, name)) return invoke_native(*entries, host.type_name(x->type) + "::" + name, receiver, operands, where, !arrow);
            fail(Fault::unregistered, where, [&] { return std::string() + "method '" + host.type_name(x->type) + "::" + name + spell_operands(operands) + "' is not registered"; });
        }
        if (const auto* x = std::get_if<Record>(&receiver)) {
            const Layout& layout = *x->store->layout;
            if (layout.script) {
                if (const auto* methods = script_method(layout, name)) return invoke_script(*methods, &layout, x->store, operands, where);
                if (layout.base != 0) {
                    if (const auto* entries = host_method(layout.base, name)) return base_call(layout, x->store, *entries, name, operands, where);
                }
            } else if (const auto* entries = host_method(layout.host, name)) {
                return invoke_native(*entries, layout.name + "::" + name, receiver, operands, where);
            }
            fail(Fault::unregistered, where, [&] { return std::string() + "method '" + layout.name + "::" + name + spell_operands(operands) + "' is not declared or registered"; });
        }
        fail(Fault::script, where, [&] { return std::string() + "'" + name + "' is called on a " + spell_value(receiver); });
    }

    OPENEM4_NOINLINE std::shared_ptr<Store> instance_of(ModuleData& module, const Layout& layout) {
        for (std::size_t i = 0; i < module.instance_layouts.size(); ++i) {
            if (module.instance_layouts[i] == &layout) return module.instance_stores[i];
        }
        return nullptr;
    }

    // Overloads are tried in order, first taking the arguments as they are, then converting them.
    OPENEM4_NOINLINE bool fits(const std::vector<Shape>& shapes, bool variadic, const std::vector<Operand>& operands, bool exact) {
        if (operands.size() < shapes.size() || (!variadic && operands.size() != shapes.size())) return false;
        for (std::size_t i = 0; i < shapes.size(); ++i) {
            if (!accepts(operands[i], shapes[i], exact)) return false;
        }
        return true;
    }

    OPENEM4_NOINLINE Value bind_value(const Operand& operand, const Shape& shape, Location where) {
        Value v = convert(operand.get(), shape, where);
        return shape.of == Of::record ? clone(v, where) : v;
    }

    OPENEM4_NOINLINE std::vector<Shape> script_parameters(const Function& function, const Layout* owner) {
        std::vector<Shape> shapes;
        for (const Variable& parameter : function.parameters) {
            Shape shape = resolve(parameter.type, parameter.where, function_module(owner), owner);
            if (!parameter.dimensions.empty()) {
                // An array parameter is a pointer to the first element, as in C.
                shape = shape.of == Of::char_ ? Shape{.of = Of::string} : Shape{.of = Of::pointer, .pointee = shape.of, .type = shape.type, .layout = shape.layout};
            }
            shapes.push_back(shape);
        }
        return shapes;
    }

    ModuleData* function_module(const Layout* owner) { return owner ? owner->module : frame().module; }

    OPENEM4_NOINLINE Value invoke_script(const std::vector<const Function*>& candidates, const Layout* owner, const std::shared_ptr<Store>& self,
                        std::vector<Operand>& operands, Location where) {
        for (const bool exact : {true, false}) {
            for (const Function* candidate : candidates) {
                // A body that did not parse has unchecked parameters; the call fails on entry.
                if (candidate->error) {
                    if (candidate->parameters.size() == operands.size()) return call_function(*candidate, owner, self, {}, operands, where);
                    continue;
                }
                const std::vector<Shape> shapes = script_parameters(*candidate, owner);
                if (fits(shapes, false, operands, exact)) return call_function(*candidate, owner, self, shapes, operands, where);
            }
        }
        fail(Fault::arguments, where, [&] {
            std::string takes;
            for (const Function* candidate : candidates) {
                takes += (takes.empty() ? "" : " or ") + (candidate->error ? std::string("(...)") : spell_parameters(script_parameters(*candidate, owner), false));
            }
            const std::string name = owner ? owner->name + "::" + candidates[0]->name : candidates[0]->name;
            return "'" + name + "' takes " + takes + ", not " + spell_operands(operands);
        });
    }

    // Recursion passes through here once per script call, so the work is in helpers.
    OPENEM4_NOINLINE Value call_function(const Function& function, const Layout* owner, const std::shared_ptr<Store>& self, const std::vector<Shape>& shapes,
                        std::vector<Operand>& operands, Location where) {
        const Nest nest(*this, where);
        Enter enter(*this, function_module(owner), owner, self, function.name, true, where);
        if (function.error) {
            // A body that did not parse fails when called, not when its file loads (inventory section 2).
            fail(Fault::unparsed, function.error->where, [&] { return std::string() + "'" + label(frame()) + "' does not parse: " + function.error->message; });
        }
        bind_parameters(function, shapes, operands);
        const Flow flow = exec_block(function.body);
        return finish(function, owner, flow);
    }

    OPENEM4_NOINLINE void bind_parameters(const Function& function, const std::vector<Shape>& shapes, std::vector<Operand>& operands) {
        for (std::size_t i = 0; i < function.parameters.size(); ++i) {
            const Variable& parameter = function.parameters[i];
            const Shape& shape = shapes[i];
            if (shape.reference && operands[i].place && !operands[i].place->store->constant) {
                if (!parameter.name.empty()) bind(parameter.name, *operands[i].place);
                continue;
            }
            Value v = bind_value(operands[i], Shape{shape.of, shape.pointee, shape.type, shape.layout}, parameter.where);
            auto store = new_store(1, parameter.where);
            store->slots[0] = std::move(v);
            if (!parameter.name.empty()) bind(parameter.name, Place{std::move(store), 0});
        }
    }

    OPENEM4_NOINLINE Value finish(const Function& function, const Layout* owner, Flow flow) {
        const bool returns = function.result && !(function.result->builtin == Builtin::void_ && !function.result->pointer);
        if (flow != Flow::return_) {
            // The original returns 0 from an int function and false from a bool one that end
            // without return, and logs no error (first probe run, section 8). Only those two were
            // observed; any other type gives the value a declaration without an initializer has.
            if (!returns) return {};
            const Shape shape = resolve(*function.result, function.where, function_module(owner), owner);
            return create(Shape{shape.of, shape.pointee, shape.type, shape.layout}, {}, function.end);
        }
        Value result = std::move(frame().result);
        if (!function.result) return result;  // A method written without a return type returns what it returns.
        if (!returns) {
            if (!std::holds_alternative<std::monostate>(result)) fail(Fault::script, frame().where, [&] { return std::string() + "'" + label(frame()) + "' is void and returns a value"; });
            return {};
        }
        if (std::holds_alternative<std::monostate>(result)) fail(Fault::script, frame().where, [&] { return std::string() + "'" + label(frame()) + "' returns no value"; });
        const Shape shape = resolve(*function.result, function.where, function_module(owner), owner);
        Value converted = convert(result, Shape{shape.of, shape.pointee, shape.type, shape.layout}, frame().where);
        return converted;
    }

    OPENEM4_NOINLINE Value invoke_native(const std::vector<NativeEntry>& entries, const std::string& name, const Value& self, std::vector<Operand>& operands, Location where,
                    bool by_value = false) {
        const NativeEntry* chosen = nullptr;
        for (const bool exact : {true, false}) {
            for (const NativeEntry& entry : entries) {
                if (!chosen && fits(entry.parameters, entry.variadic, operands, exact)) chosen = &entry;
            }
        }
        if (!chosen) {
            fail(Fault::arguments, where, [&] {
                std::string takes;
                for (const NativeEntry& entry : entries) takes += (takes.empty() ? "" : " or ") + spell_parameters(entry.parameters, entry.variadic);
                return "'" + name + "' takes " + takes + ", not " + spell_operands(operands);
            });
        }
        HostCall call(runtime, name);
        call.self = self;
        // The original's IsValid is false on the wrapper of a removed object and logs no error
        // (first probe run, section 8). No other call on one was observed, so the rest fail.
        if (const auto* x = std::get_if<Object>(&self); x && x->handle.type != 0 && name.ends_with("::IsValid") && !(host.alive && host.alive(x->handle))) {
            return accept_result(Value{false}, chosen->result, name, where);
        }
        // The game's tutorial.script takes commands off a Vehicle that is set only once the vehicle
        // has arrived (line 1261), and goes on. So an object held by value that names nothing takes
        // an order and does nothing. Through a pointer, or where the script needs an answer, it fails.
        if (const auto* x = std::get_if<Object>(&self); x && x->handle.type == 0 && by_value && chosen->result.of == Of::void_) return {};
        check_alive(self, where);
        build_arguments(call, *chosen, operands, where);
        Value result;
        try {
            result = chosen->function(call);
        } catch (const LengthError& error) {
            fail(Fault::limit, where, [&] { return std::string(error.what()) + " in '" + name + "'"; });
        } catch (const HostError& error) {
            fail(Fault::host, where, [&] { return std::string(error.what()) + " in '" + name + "'"; });
        }
        return accept_result(result, chosen->result, name, where);
    }

    OPENEM4_NOINLINE void build_arguments(HostCall& call, const NativeEntry& chosen, const std::vector<Operand>& operands, Location where) {
        for (std::size_t i = 0; i < operands.size(); ++i) {
            const Operand& operand = operands[i];
            if (i >= chosen.parameters.size()) {
                // Arguments to "...", promoted as C promotes them.
                Value v = operand.get();
                if (is_integral(v)) v = as_int(v);
                if (const auto* x = std::get_if<float>(&v)) v = static_cast<double>(*x);
                if (const auto* x = std::get_if<CharArray>(&v)) v = String{x->chars};
                check_alive(v, where);
                call.arguments.push_back(std::move(v));
                continue;
            }
            const Shape& shape = chosen.parameters[i];
            Value v;
            if (shape.reference && operand.place && !operand.place->store->constant) v = Pointer{operand.place->store, operand.place->index, false};
            else if (shape.reference && shape.of == Of::record) v = operand.get();
            else v = bind_value(operand, Shape{shape.of, shape.pointee, shape.type, shape.layout}, where);
            check_alive(v, where);
            call.arguments.push_back(std::move(v));
        }
    }

    OPENEM4_NOINLINE void check_alive(const Value& v, Location where) {
        const auto* x = std::get_if<Object>(&v);
        if (!x || x->handle.type == 0) return;
        // What the original does with a handle to a deleted object, beyond IsValid, is probe 7 in
        // section 8. Here the call fails before the host sees the handle.
        if (!host.alive || !host.alive(x->handle)) {
            fail(Fault::stale_handle, where, [&] {
                return "a " + host.type_name(x->handle.type) + " handle (slot " + std::to_string(x->handle.index) + ", generation " + std::to_string(x->handle.generation) +
                       ") no longer names an object";
            });
        }
    }

    OPENEM4_NOINLINE Value accept_result(const Value& result, const Shape& shape, const std::string& name, Location where) {
        const auto wrong = [&]() -> Value { fail(Fault::host, where, [&] { return std::string() + "'" + name + "' returned a " + spell_value(result) + ", not a " + spell(shape, host); }); };
        switch (shape.of) {
        case Of::void_: return {};
        case Of::string: {
            if (!std::holds_alternative<String>(result)) return wrong();
            const Chars* chars = chars_of(result);
            if (!chars) return String{};
            // Text from the host is copied, so that what scripts keep of it counts toward Limits::memory.
            auto copy = new_chars(chars->text.size() + 1, where);
            copy->text = chars->text;
            copy->constant = true;
            return String{std::move(copy)};
        }
        case Of::object: {
            const auto* x = std::get_if<Object>(&result);
            if (!x || (x->handle.type != 0 && !derives(x->handle.type, shape.type))) return wrong();
            return Object{shape.type, x->handle};
        }
        case Of::record: {
            const auto* x = std::get_if<Record>(&result);
            if (!x || x->store->layout != shape.layout) return wrong();
            return result;
        }
        case Of::pointer: return std::holds_alternative<Pointer>(result) ? result : wrong();
        default: return is_arithmetic(result) ? numeric(result, shape.of) : wrong();
        }
    }

    // T(args): a temporary, or the value of a declaration with arguments.
    OPENEM4_NOINLINE Value construct(const Shape& shape, std::vector<Operand>& operands, Location where, std::uint32_t depth = 0) {
        const auto takes = [&](std::string_view what) -> Value { fail(Fault::arguments, where, [&] { return std::string() + "'" + spell(shape, host) + "' takes " + std::string(what) + ", not " + spell_operands(operands); }); };
        if (shape.of == Of::object) {
            // A wrapper of the same class or a base copies the handle. Anything else, such as
            // Vehicle v(Caller) from a GameObject*, is a constructor the host registers, so the
            // host decides what a wrapper of the wrong kind of object is (probe 7, section 8).
            if (operands.empty()) return Object{shape.type, {}};
            if (operands.size() == 1 && std::holds_alternative<Object>(operands[0].get()) && accepts(operands[0], shape, false)) return convert(operands[0].get(), shape, where);
            const std::vector<NativeEntry>& constructors = host.type(shape.type).constructors;
            const bool registered = std::ranges::any_of(constructors, [&](const NativeEntry& entry) { return fits(entry.parameters, entry.variadic, operands, false); });
            if (!registered && operands.size() == 1 && is_zero_integer(operands[0].get())) return Object{shape.type, {}};
            if (constructors.empty()) {
                fail(Fault::unregistered, where, [&] { return std::string() + "constructor '" + host.type_name(shape.type) + spell_operands(operands) + "' is not registered"; });
            }
            return invoke_native(constructors, host.type_name(shape.type), {}, operands, where);
        }
        if (shape.of == Of::record) {
            const Layout& layout = *shape.layout;
            if (operands.empty()) return create_record(layout, where, depth + 1);
            if (operands.size() == 1) {
                if (const auto* x = std::get_if<Record>(&operands[0].get()); x && x->store->layout == &layout) return clone(operands[0].get(), where);
            }
            if (layout.host != 0) {
                const std::vector<NativeEntry>& constructors = host.type(layout.host).constructors;
                if (constructors.empty()) fail(Fault::unregistered, where, [&] { return std::string() + "constructor '" + layout.name + spell_operands(operands) + "' is not registered"; });
                return invoke_native(constructors, layout.name, {}, operands, where);
            }
            return takes("no arguments or a " + layout.name);
        }
        if (operands.empty()) return create(shape, {}, where, depth);
        if (operands.size() != 1) return takes("one value");
        return convert(operands[0].get(), shape, where);
    }

    // ---- Loading ----

    OPENEM4_NOINLINE void ready(Layout& layout, Location where) {
        if (layout.ready) return;
        layout.ready = true;
        Enter enter(*this, layout.module, &layout, nullptr, "(enums)", false, where);
        for (const Enum& declaration : layout.script->enums) {
            if (!declaration.name.empty()) layout.enums.push_back(declaration.name);
            std::int32_t next = 0;
            for (const Enumerator& enumerator : declaration.enumerators) {
                if (enumerator.value) next = enumerator_value(*enumerator.value);
                layout.enumerators[enumerator.name] = next;
                next = wrap(static_cast<std::int64_t>(next) + 1);
            }
        }
    }

    OPENEM4_NOINLINE std::int32_t enumerator_value(const Expression& expression) {
        const Value v = eval(expression);
        if (!is_integral(v)) fail(Fault::script, expression.where, [&] { return std::string() + "an enumerator must be an integer, not " + spell_value(v); });
        return as_int(v);
    }

    OPENEM4_NOINLINE void load_enum(ModuleData& module, const Enum& declaration) {
        if (!declaration.name.empty()) module.enums.insert(declaration.name);
        std::int32_t next = 0;
        for (const Enumerator& enumerator : declaration.enumerators) {
            if (enumerator.value) next = enumerator_value(*enumerator.value);
            module.enumerators[enumerator.name] = next;
            next = wrap(static_cast<std::int64_t>(next) + 1);
        }
    }

    // The engine's rewrite makes one global instance of each object, named after it, and passes
    // its base constructor the class's and the object's names (inventory section 3).
    OPENEM4_NOINLINE void load_instance(ModuleData& module, Layout& layout) {
        ready(layout, layout.script->where);
        std::size_t slot = module.instances.size();
        module.instances.push_back({layout.name, layout.script->base, {}, nullptr});
        module.instance_layouts.push_back(&layout);
        module.instance_stores.push_back(nullptr);
        const Value record = make_record(layout, layout.script->where, 0);
        std::shared_ptr<Store> store = std::get<Record>(record).store;
        module.instance_stores[slot] = store;
        auto global = new_store(1, layout.script->where);
        global->slots[0] = record;
        module.globals[layout.script->name] = Place{std::move(global), 0};
        if (layout.base != 0) {
            std::vector<Operand> names;
            names.push_back({text("CLASS_" + layout.name), {}});
            names.push_back({text(layout.name), {}});
            const std::vector<NativeEntry>& constructors = host.type(layout.base).constructors;
            if (constructors.empty()) {
                fail(Fault::unregistered, layout.script->where, [&] { return std::string() + "constructor '" + host.type_name(layout.base) + "(const char*, const char*)' of the base of '" + layout.name + "' is not registered"; });
            }
            const Value part = invoke_native(constructors, host.type_name(layout.base), {}, names, layout.script->where);
            store->base = std::get<Object>(part);
            module.instances[slot].part = store->base;
        }
        if (layout.constructor) {
            std::vector<Operand> none;
            call_function(*layout.constructor, &layout, store, {}, none, layout.constructor->where);
        }
    }

    std::unique_ptr<Module> load(content::Roots roots, std::string_view logical, std::int32_t process_id) {
        const std::filesystem::path path = content::find_logical(roots, logical);
        auto data = std::make_unique<ModuleData>();
        data->file = std::string(logical);
        data->script = parse_script(data->file, content::reading(logical, [&] { return content::read_file(path); }));
        ModuleData& module = *data;
        index(module);

        // The rewrite's first line: const int PROCESS_ID=<n>; (inventory section 3).
        auto process = std::make_shared<Store>();
        process->slots.push_back(process_id);
        process->constant = true;
        module.globals["PROCESS_ID"] = Place{std::move(process), 0};

        for (const Item& item : module.script.items) {
            const auto step_of = [&](Location where, auto&& run, auto&& failed) {
                try {
                    bounded([&] {
                        Enter enter(*this, &module, nullptr, nullptr, "(load)", false, where);
                        run();
                    });
                } catch (const RuntimeError& error) {
                    failed(error);
                    module.errors.push_back(error);
                }
            };
            if (const auto* declaration = std::get_if<Enum>(&item)) {
                step_of(declaration->where, [&] { load_enum(module, *declaration); }, [](const RuntimeError&) {});
            } else if (const auto* owner = std::get_if<Class>(&item)) {
                Layout& layout = *module.classes.at(owner->name);
                if (layout.script != owner) {
                    step_of(owner->where, [&] { fail(Fault::script, owner->where, [&] { return "class '" + owner->name + "' is declared again"; }); }, [](const RuntimeError&) {});
                    continue;
                }
                if (owner->kind == ClassKind::object) {
                    step_of(owner->where, [&] { load_instance(module, layout); }, [&](const RuntimeError& error) {
                        const auto found = std::ranges::find(module.instance_layouts, &layout);
                        if (found != module.instance_layouts.end()) module.instances[static_cast<std::size_t>(found - module.instance_layouts.begin())].error = std::make_shared<RuntimeError>(error);
                        module.globals.erase(owner->name);
                        module.failed[owner->name] = located(error);
                    });
                } else {
                    step_of(owner->where, [&] { ready(layout, owner->where); }, [](const RuntimeError&) {});
                }
            } else if (const auto* statement = std::get_if<Statement>(&item)) {
                if (const auto* declaration = std::get_if<Declaration>(&statement->node)) {
                    for (const Variable& variable : declaration->variables) {
                        step_of(variable.where, [&] {
                            Place place = make_variable(variable);
                            module.globals[variable.name] = std::move(place);
                            module.failed.erase(variable.name);
                        }, [&](const RuntimeError& error) { module.failed[variable.name] = located(error); });
                    }
                } else {
                    // Statements at file scope run in order with the globals (inventory section 2).
                    step_of(statement->where, [&] { exec(*statement); }, [](const RuntimeError&) {});
                }
            }
        }
        return std::make_unique<Module>(std::move(data));
    }

    void index(ModuleData& module) {
        for (const Item& item : module.script.items) {
            if (const auto* function = std::get_if<Function>(&item)) module.functions[function->name].push_back(function);
            const auto* owner = std::get_if<Class>(&item);
            if (!owner) continue;
            auto layout = std::make_unique<Layout>();
            layout->name = owner->name;
            layout->script = owner;
            layout->module = &module;
            for (const Declaration& declaration : owner->fields) {
                for (const Variable& field : declaration.variables) {
                    layout->field_index[field.name] = static_cast<std::uint32_t>(layout->fields.size());
                    layout->fields.push_back(&field);
                }
            }
            for (const Function& method : owner->methods) {
                if (method.kind == FunctionKind::constructor) layout->constructor = &method;
                // A destructor named after another class is still the destructor (inventory section 2).
                else if (method.kind == FunctionKind::destructor) layout->destructor = &method;
                else layout->methods[method.name].push_back(&method);
            }
            if (!owner->base.empty()) {
                const TypeId base = host.find_type(owner->base);
                if (base != 0 && host.type(base).form == HostType::Form::class_) layout->base = base;
            }
            module.classes.try_emplace(owner->name, std::move(layout));  // The first of two classes with one name is kept.
        }
    }

    std::vector<RuntimeError> unload(ModuleData& module) {
        if (module.running > 0) throw Error(module.file, {}, "cannot unload a file while it runs");
        std::vector<RuntimeError> errors;
        for (std::size_t i = module.instances.size(); i-- > 0;) {
            const Layout& layout = *module.instance_layouts[i];
            const std::shared_ptr<Store>& store = module.instance_stores[i];
            if (!store) continue;
            const auto run = [&](auto&& f) {
                try {
                    bounded([&] {
                        Enter enter(*this, &module, nullptr, nullptr, "(unload)", false, layout.script->where);
                        f();
                    });
                } catch (const RuntimeError& error) {
                    errors.push_back(error);
                }
            };
            // The script's destructor runs only for an instance that constructed; the host's part
            // is released whenever the host made one, as C++ destroys a base after a derived
            // constructor throws.
            if (layout.destructor && !module.instances[i].error) {
                run([&] {
                    std::vector<Operand> none;
                    call_function(*layout.destructor, &layout, store, {}, none, layout.destructor->where);
                });
            }
            if (layout.base != 0 && store->base.handle.type != 0) {
                const auto& methods = host.type(layout.base).methods;
                if (const auto found = methods.find("~"); found != methods.end()) {
                    run([&] {
                        std::vector<Operand> none;
                        invoke_native(found->second, "~" + host.type_name(layout.base), store->base, none, layout.script->where);
                    });
                }
            }
        }
        module.globals.clear();
        module.statics.clear();
        module.instance_stores.clear();
        return errors;
    }

    Value call(ModuleData& module, std::string_view object, std::string_view method, std::span<const Value> arguments) {
        const auto found = std::ranges::find(module.instances, object, &Module::Instance::name);
        if (found == module.instances.end()) throw RuntimeError(Fault::unregistered, module.file, {}, "'" + std::string(object) + "' is not an object of the file", {});
        const auto slot = static_cast<std::size_t>(found - module.instances.begin());
        if (found->error) {
            throw RuntimeError(found->error->fault, module.file, found->error->where, "'" + found->name + "' did not construct: " + found->error->message, found->error->stack);
        }
        const Layout& layout = *module.instance_layouts[slot];
        const auto methods = layout.methods.find(method);
        if (methods == layout.methods.end()) throw RuntimeError(Fault::unregistered, module.file, layout.script->where, "'" + layout.name + "' has no method '" + std::string(method) + "'", {});
        std::shared_ptr<Store> store = module.instance_stores[slot];
        return bounded([&] {
            std::vector<Operand> operands;
            for (const Value& argument : arguments) operands.push_back({argument, {}});
            return invoke_entry(module, methods->second, &layout, store, operands);
        });
    }

    Value call(ModuleData& module, std::string_view function, std::span<const Value> arguments) {
        const auto found = module.functions.find(function);
        if (found == module.functions.end()) throw RuntimeError(Fault::unregistered, module.file, {}, "the file has no function '" + std::string(function) + "'", {});
        return bounded([&] {
            std::vector<Operand> operands;
            for (const Value& argument : arguments) operands.push_back({argument, {}});
            return invoke_entry(module, found->second, nullptr, nullptr, operands);
        });
    }

    // A call from the host runs in a frame of the file, so that errors before the function's own
    // frame, such as wrong arguments, have a file to name.
    Value invoke_entry(ModuleData& module, const std::vector<const Function*>& functions, const Layout* owner, const std::shared_ptr<Store>& self,
                       std::vector<Operand>& operands) {
        const Location where = functions[0]->where;
        Enter enter(*this, &module, nullptr, nullptr, "(host)", false, where);
        return invoke_script(functions, owner, self, operands, where);
    }
};

Module::Module(std::unique_ptr<ModuleData> data) : data_(std::move(data)) {}
Module::~Module() {
    if (data_ && data_->running > 0) std::terminate();  // Destroyed by a host function while it runs.
}
const std::string& Module::file() const { return data_->file; }
const std::vector<Module::Instance>& Module::instances() const { return data_->instances; }
const std::vector<RuntimeError>& Module::errors() const { return data_->errors; }
bool Module::defines(std::string_view object, std::string_view method) const {
    for (std::size_t i = 0; i < data_->instances.size(); ++i) {
        if (data_->instances[i].name == object) return data_->instance_layouts[i]->methods.contains(method);
    }
    return false;
}
bool Module::defines(std::string_view function) const { return data_->functions.contains(function); }
std::vector<std::pair<std::string, Value>> Module::variables() const {
    const ModuleData& module = *data_;
    std::vector<std::pair<std::string, Value>> result;
    std::unordered_set<std::string_view> listed;
    const auto add = [&](std::string_view name) {
        const auto found = module.globals.find(name);
        if (found != module.globals.end() && listed.insert(name).second) result.emplace_back(std::string(name), found->second.get());
    };
    add("PROCESS_ID");
    for (const Item& item : module.script.items) {
        if (const auto* owner = std::get_if<Class>(&item); owner && owner->kind == ClassKind::object) add(owner->name);
        const auto* statement = std::get_if<Statement>(&item);
        if (const auto* declaration = statement ? std::get_if<Declaration>(&statement->node) : nullptr) {
            for (const Variable& variable : declaration->variables) add(variable.name);
        }
    }
    std::vector<std::pair<const Variable*, const Place*>> statics;
    for (const auto& [variable, place] : module.statics) statics.emplace_back(variable, &place);
    std::ranges::sort(statics, {}, [](const auto& entry) { return std::pair(entry.first->where.line, entry.first->where.column); });
    for (const auto& [variable, place] : statics) {
        result.emplace_back("static " + variable->name + " " + std::to_string(variable->where.line) + ":" + std::to_string(variable->where.column), place->get());
    }
    return result;
}

// The host's own memory: a Lent's store counts toward no callback's limit.
Lent::Lent(Value value) : store_(std::make_shared<Store>()) { store_->slots.push_back(std::move(value)); }
Value Lent::pointer() const { return Pointer{store_, 0, false}; }
Value& Lent::value() { return store_->slots[0]; }
const Value& Lent::value() const { return store_->slots[0]; }

Runtime::Runtime(const Host& host, Limits limits) : state_(std::make_unique<State>(*this, host, limits)) {}
Runtime::~Runtime() = default;

std::unique_ptr<Module> Runtime::load(content::Roots roots, std::string_view logical, std::int32_t process_id) {
    return state_->load(roots, logical, process_id);
}
std::vector<RuntimeError> Runtime::unload(Module& module) { return state_->unload(*module.data_); }
Value Runtime::call(Module& module, std::string_view object, std::string_view method, std::span<const Value> arguments) {
    return state_->call(*module.data_, object, method, arguments);
}
Value Runtime::call(Module& module, std::string_view function, std::span<const Value> arguments) { return state_->call(*module.data_, function, arguments); }
namespace {
// The static locals a statement declares, at any depth.
void find_statics(const Statement& statement, std::vector<const Variable*>& found) {
    std::visit(
        [&](const auto& node) {
            using Node = std::decay_t<decltype(node)>;
            const auto inner = [&](const std::unique_ptr<Statement>& body) {
                if (body) find_statics(*body, found);
            };
            if constexpr (std::is_same_v<Node, Declaration>) {
                if (node.is_static) {
                    for (const Variable& variable : node.variables) found.push_back(&variable);
                }
            } else if constexpr (std::is_same_v<Node, Block>) {
                for (const Statement& each : node.statements) find_statics(each, found);
            } else if constexpr (std::is_same_v<Node, If>) {
                for (const Branch& branch : node.branches) inner(branch.body);
                inner(node.otherwise);
            } else if constexpr (std::is_same_v<Node, While>) {
                inner(node.body);
            } else if constexpr (std::is_same_v<Node, For>) {
                inner(node.init);
                inner(node.body);
            } else if constexpr (std::is_same_v<Node, Switch>) {
                for (const Statement& each : node.body) find_statics(each, found);
            }
        },
        statement.node);
}

bool before(Location a, Location b) { return std::pair(a.line, a.column) < std::pair(b.line, b.column); }
}

Image Runtime::image(std::span<const Module* const> modules) const {
    Image image;
    std::unordered_map<const ModuleData*, std::uint32_t> module_index;
    for (std::size_t i = 0; i < modules.size(); ++i) module_index.emplace(modules[i]->data_.get(), static_cast<std::uint32_t>(i));
    std::vector<const Store*> stores;  // In the image's order.
    std::unordered_map<const Store*, std::uint32_t> store_index;
    std::unordered_map<const Chars*, std::uint32_t> chars_index;
    const auto store_of = [&](const Store* store) {
        const auto [found, added] = store_index.try_emplace(store, static_cast<std::uint32_t>(stores.size()));
        if (added) stores.push_back(store);
        return found->second;
    };
    const auto chars_of = [&](const Chars& chars) {
        const auto [found, added] = chars_index.try_emplace(&chars, static_cast<std::uint32_t>(image.chars.size()));
        if (added) image.chars.push_back({chars.text, chars.capacity, chars.constant, chars.account != nullptr});
        return found->second;
    };
    const auto place = [&](const Place& place) { return Image::Place{store_of(place.store.get()), place.index}; };

    for (const Module* module : modules) {
        const ModuleData& data = *module->data_;
        Image::Module& out = image.modules.emplace_back();
        for (const auto& [name, at] : data.globals) out.globals.emplace_back(std::string(name), place(at));
        std::ranges::sort(out.globals, {}, &std::pair<std::string, Image::Place>::first);
        for (const auto& [name, why] : data.failed) out.failed.emplace_back(std::string(name), why);
        std::ranges::sort(out.failed);
        for (const std::shared_ptr<Store>& store : data.instance_stores) {
            out.instances.push_back(store ? std::optional(store_of(store.get())) : std::nullopt);
        }
        for (const auto& [variable, at] : data.statics) out.statics.emplace_back(variable->where, place(at));
        std::ranges::sort(out.statics, before, &std::pair<Location, Image::Place>::first);
    }

    // What the variables hold, store by store; a pointer's store once every store held is known.
    std::vector<std::tuple<std::uint32_t, std::uint32_t, const Store*>> pointers;
    for (std::uint32_t i = 0; i < stores.size(); ++i) {
        const Store& store = *stores[i];
        Image::Store out{.base = store.base, .constant = store.constant, .counted = store.account != nullptr};
        if (const Layout* layout = store.layout) {
            if (layout->host != 0) {
                out.host = layout->host;
            } else {
                const auto found = module_index.find(layout->module);
                if (found == module_index.end()) throw content::Error("a script variable holds a '" + layout->name + "' of a file not loaded");
                out.module = found->second;
                out.layout = layout->name;
            }
        }
        for (std::uint32_t slot = 0; slot < store.slots.size(); ++slot) {
            const Value& value = store.slots[slot];
            out.slots.push_back(std::visit(
                [&](const auto& x) -> Image::Value {
                    using X = std::decay_t<decltype(x)>;
                    if constexpr (std::is_same_v<X, String>) return Image::Text{x.chars ? std::optional(chars_of(*x.chars)) : std::nullopt};
                    else if constexpr (std::is_same_v<X, CharArray>) return Image::Characters{chars_of(*x.chars)};
                    else if constexpr (std::is_same_v<X, Record>) return Image::Fields{store_of(x.store.get())};
                    else if constexpr (std::is_same_v<X, Array>) return Image::Elements{store_of(x.store.get())};
                    else if constexpr (std::is_same_v<X, Pointer>) {
                        const std::shared_ptr<Store> target = x.store.lock();
                        if (!x.null && target) pointers.emplace_back(i, slot, target.get());
                        return Image::Target{std::nullopt, x.index, x.null};
                    } else {
                        return x;
                    }
                },
                value));
        }
        image.stores.push_back(std::move(out));
    }
    for (const auto& [store, slot, target] : pointers) {
        const auto found = store_index.find(target);
        if (found == store_index.end()) throw content::Error("a script variable points at a value that no script variable holds");
        std::get<Image::Target>(image.stores[store].slots[slot]).store = found->second;
    }
    return image;
}

void Runtime::restore(std::span<Module* const> modules, const Image& image) {
    State& state = *state_;
    const auto fail = [](const std::string& what) { throw content::Error(what); };
    if (image.modules.size() != modules.size()) fail("it holds the variables of " + std::to_string(image.modules.size()) + " files, not " + std::to_string(modules.size()));
    const auto known = [&](const Object& object) {
        for (const TypeId type : {object.type, object.handle.type}) {
            if (type != 0 && state.host.type_name(type) == "?") fail("a script variable holds an object of type " + std::to_string(type) + ", which the host does not have");
        }
    };

    std::vector<std::shared_ptr<Chars>> chars;
    for (const Image::Chars& saved : image.chars) {
        if (saved.text.size() >= saved.capacity || saved.text.find('\0') != std::string::npos) fail("a script string does not fit its " + std::to_string(saved.capacity) + " bytes");
        std::shared_ptr<Chars> made;
        if (saved.counted) {
            made = state.new_chars(saved.capacity, {});
        } else {
            made = std::make_shared<Chars>();
            made->capacity = saved.capacity;
        }
        made->text = saved.text;
        made->constant = saved.constant;
        chars.push_back(std::move(made));
    }
    std::vector<std::shared_ptr<Store>> stores;
    for (const Image::Store& saved : image.stores) {
        std::shared_ptr<Store> made;
        if (saved.counted) {
            made = state.new_store(saved.slots.size(), {});
        } else {
            made = std::make_shared<Store>();
            made->slots.resize(saved.slots.size());
        }
        if (saved.host != 0) {
            if (state.host.type_name(saved.host) == "?" || !state.host.type(saved.host).layout) fail("a script variable holds a struct of type " + std::to_string(saved.host) + ", which the host does not have");
            made->layout = state.host.type(saved.host).layout.get();
        } else if (saved.module) {
            if (*saved.module >= modules.size()) fail("a script variable holds a '" + saved.layout + "' of file " + std::to_string(*saved.module) + " of " + std::to_string(modules.size()));
            const ModuleData& data = *modules[*saved.module]->data_;
            const auto found = data.classes.find(saved.layout);
            if (found == data.classes.end()) fail(data.file + " has no class '" + saved.layout + "'");
            made->layout = found->second.get();
        } else if (!saved.layout.empty()) {
            fail("a script variable holds a '" + saved.layout + "' of no file");
        }
        if (made->layout && made->layout->fields.size() != saved.slots.size()) fail("a script variable holds a '" + made->layout->name + "' of " + std::to_string(saved.slots.size()) + " fields");
        known(saved.base);
        made->base = saved.base;
        made->constant = saved.constant;
        stores.push_back(std::move(made));
    }
    const auto chars_at = [&](std::uint32_t index) {
        if (index >= chars.size()) fail("a script variable names string " + std::to_string(index) + " of " + std::to_string(chars.size()));
        return chars[index];
    };
    const auto store_at = [&](std::uint32_t index) {
        if (index >= stores.size()) fail("a script variable names store " + std::to_string(index) + " of " + std::to_string(stores.size()));
        return stores[index];
    };
    const auto place_at = [&](const Image::Place& place) {
        std::shared_ptr<Store> store = store_at(place.store);
        if (place.slot >= store->slots.size()) fail("a script variable is slot " + std::to_string(place.slot) + " of " + std::to_string(store->slots.size()));
        return Place{std::move(store), place.slot};
    };
    for (std::size_t i = 0; i < stores.size(); ++i) {
        const std::vector<Image::Value>& saved = image.stores[i].slots;
        for (std::size_t slot = 0; slot < saved.size(); ++slot) {
            stores[i]->slots[slot] = std::visit(
                [&](const auto& x) -> Value {
                    using X = std::decay_t<decltype(x)>;
                    if constexpr (std::is_same_v<X, Image::Text>) return String{x.chars ? chars_at(*x.chars) : nullptr};
                    else if constexpr (std::is_same_v<X, Image::Characters>) return CharArray{chars_at(x.chars)};
                    else if constexpr (std::is_same_v<X, Image::Fields>) return Record{store_at(x.store)};
                    else if constexpr (std::is_same_v<X, Image::Elements>) return Array{store_at(x.store)};
                    else if constexpr (std::is_same_v<X, Image::Target>) {
                        if (!x.store) return Pointer{{}, x.index, x.null};
                        return Pointer{store_at(*x.store), x.index, false};
                    } else if constexpr (std::is_same_v<X, Object>) {
                        known(x);
                        return x;
                    } else {
                        return x;
                    }
                },
                saved[slot]);
        }
    }

    for (std::size_t i = 0; i < modules.size(); ++i) {
        ModuleData& data = *modules[i]->data_;
        const Image::Module& saved = image.modules[i];
        const auto differs = [&](const std::string& what) { fail(data.file + " loads with other " + what + " than it had when saved"); };
        if (saved.globals.size() != data.globals.size()) differs("globals");
        for (const auto& [name, at] : saved.globals) {
            const auto found = data.globals.find(name);
            if (found == data.globals.end()) differs("globals");
            found->second = place_at(at);
        }
        if (saved.failed.size() != data.failed.size()) differs("failed globals");
        for (const auto& [name, why] : saved.failed) {
            const auto found = data.failed.find(name);
            if (found == data.failed.end()) differs("failed globals");
            found->second = why;
        }
        if (saved.instances.size() != data.instance_stores.size()) differs("objects");
        for (std::size_t object = 0; object < saved.instances.size(); ++object) {
            if (saved.instances[object].has_value() != (data.instance_stores[object] != nullptr)) differs("objects constructed");
            if (!saved.instances[object]) continue;
            data.instance_stores[object] = store_at(*saved.instances[object]);
            data.instances[object].part = data.instance_stores[object]->base;
        }
        std::vector<const Variable*> declared;
        for (const Item& item : data.script.items) {
            const auto body = [&](const Function& function) {
                for (const Statement& statement : function.body) find_statics(statement, declared);
            };
            if (const auto* function = std::get_if<Function>(&item)) body(*function);
            if (const auto* owner = std::get_if<Class>(&item)) std::ranges::for_each(owner->methods, body);
        }
        data.statics.clear();
        for (const auto& [where, at] : saved.statics) {
            const auto found = std::ranges::find(declared, where, &Variable::where);
            if (found == declared.end()) fail(data.file + " declares no static local at " + std::to_string(where.line) + ":" + std::to_string(where.column));
            data.statics.emplace(*found, place_at(at));
        }
    }
}

Value Runtime::record(TypeId type) {
    const HostType& registered = state_->host.type(type);
    if (registered.form != HostType::Form::struct_) throw content::Error("'" + registered.name + "' is not a struct");
    return state_->make_record(*registered.layout, {}, 0);
}
const Host& Runtime::host() const { return state_->host; }
const Limits& Runtime::limits() const { return state_->limits; }
std::size_t Runtime::live_bytes() const { return state_->account.live; }

namespace {
const Value& argument(const HostCall& call, std::size_t i) {
    if (i >= call.arguments.size()) throw HostError("'" + std::string(call.name()) + "' has no argument " + std::to_string(i));
    return call.arguments[i];
}
}

std::int32_t HostCall::integer(std::size_t i) const {
    const Value& v = argument(*this, i);
    if (!is_arithmetic(v)) throw HostError("argument " + std::to_string(i) + " is not a number");
    return as_int(v);
}
double HostCall::real(std::size_t i) const {
    const Value& v = argument(*this, i);
    if (!is_arithmetic(v)) throw HostError("argument " + std::to_string(i) + " is not a number");
    return as_double(v);
}
bool HostCall::boolean(std::size_t i) const {
    const Value& v = argument(*this, i);
    if (!is_arithmetic(v)) throw HostError("argument " + std::to_string(i) + " is not a bool");
    return std::holds_alternative<float>(v) || std::holds_alternative<double>(v) ? as_double(v) != 0 : as_int(v) != 0;
}
std::string_view HostCall::text(std::size_t i) const {
    const Chars* chars = chars_of(argument(*this, i));
    if (!chars) throw HostError("argument " + std::to_string(i) + " is not a string");
    return chars->text;
}
Handle HostCall::handle(std::size_t i) const {
    const auto* x = std::get_if<Object>(&argument(*this, i));
    if (!x) throw HostError("argument " + std::to_string(i) + " is not an object");
    return x->handle;
}
void HostCall::store(std::size_t i, const Value& value, std::size_t element) {
    const auto* pointer = std::get_if<Pointer>(&argument(*this, i));
    if (!pointer || pointer->null) throw HostError("argument " + std::to_string(i) + " is not a reference or pointer");
    std::shared_ptr<Store> store = pointer->store.lock();
    if (!store) throw HostError("argument " + std::to_string(i) + " points at a variable that no longer exists");
    if (element >= store->slots.size() - pointer->index) throw HostError("argument " + std::to_string(i) + " has no element " + std::to_string(element));
    Runtime::State& state = *runtime_.state_;
    const Location where = state.frames.empty() ? Location{} : state.frame().where;
    // Text is copied, as a host function's result is, so that it counts toward the limits.
    const auto* string = std::get_if<String>(&value);
    const Value stored = string && string->chars ? state.accept_result(value, Shape{.of = Of::string}, std::string(name_), where) : value;
    state.assign(Place{std::move(store), static_cast<std::uint32_t>(pointer->index + element)}, stored, where);
}
void HostCall::write(std::size_t i, std::string_view text) {
    const auto* string = std::get_if<String>(&argument(*this, i));
    if (!string || !string->chars) throw HostError("argument " + std::to_string(i) + " is not a char array");
    if (string->chars->constant) throw HostError("argument " + std::to_string(i) + " is a constant string");
    text = text.substr(0, text.find('\0'));
    string->chars->text = text.substr(0, string->chars->capacity - 1);
}
std::string HostCall::format(std::size_t i) const {
    const std::string_view pattern = text(i);
    return script::format(pattern, std::span(arguments).subspan(i + 1), runtime_.limits().string);
}
Value HostCall::record(TypeId type) const { return runtime_.record(type); }
}
