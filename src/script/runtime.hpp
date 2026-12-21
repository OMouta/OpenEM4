#pragma once
#include "content/files.hpp"
#include "script/syntax.hpp"
#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

// Runs scripts parsed by parse_script against what a host registers. The interpreter walks the
// syntax tree. It offers scripts no function, type or constant of its own: everything a script
// calls beyond its own file is registered by the host.
namespace script {
// An index into the host's types, from 1. 0 is no type.
using TypeId = std::uint32_t;

// An engine object as the host names it. The host gives an object a new generation when it
// deletes it, so a handle kept across the deletion, or to a slot since reused, no longer matches
// and is reported (Fault::stale_handle) before any host function sees it. IsValid on it is false,
// as on the original, and does not reach the host either.
struct Handle {
    TypeId type = 0;  // The object's own class. 0 in a null handle.
    std::uint32_t index = 0;
    std::uint32_t generation = 0;
    bool operator==(const Handle&) const = default;
};

struct Chars;
struct Store;
struct Layout;

// const char* or char*: the characters it points at, or null.
struct String {
    std::shared_ptr<Chars> chars;
};
// char name[n]. As a value it reads as a String pointing at the same characters.
struct CharArray {
    std::shared_ptr<Chars> chars;
};
// A pointer to, or a wrapper of, an engine object. Vehicle v(Caller) refers to the same object as
// Caller (inventory section 2), so the two are one kind of value.
struct Object {
    TypeId type = 0;  // The declared class, which handle.type equals or derives from.
    Handle handle;
};
// An instance of a script class or struct, or of a host struct such as Vector.
struct Record {
    std::shared_ptr<Store> store;
};
struct Array {
    std::shared_ptr<Store> store;
};
// A pointer to a variable, field or element: slot index of store. A pointer does not keep what
// it points at alive, so one kept past its variable's function is detected, not followed.
struct Pointer {
    std::weak_ptr<Store> store;
    std::uint32_t index = 0;
    bool null = true;
};

using Value = std::variant<std::monostate, bool, std::int8_t, std::int16_t, std::uint16_t, std::int32_t, float, double, String,
                           CharArray, Object, Record, Array, Pointer>;

// Bytes of script values alive, for Limits::memory.
struct Account {
    std::size_t live = 0;
};

// The characters of a string: a char array, a literal or text from the host.
struct Chars {
    std::string text;            // Up to the first NUL.
    std::size_t capacity = 0;    // Bytes with the NUL, so text is shorter.
    bool constant = false;       // A literal or a const array.
    Account* account = nullptr;  // Null for text the host made.
    std::size_t bytes = 0;
    Chars() = default;
    Chars(const Chars&) = delete;
    Chars& operator=(const Chars&) = delete;
    ~Chars();
};

// Variables, fields and elements: a local or global holds one slot, a record one per field and
// an array one per element.
struct Store {
    std::vector<Value> slots;
    const Layout* layout = nullptr;  // A record's class.
    Object base;                     // A script object's host part, as its base constructor returned it.
    bool constant = false;
    Account* account = nullptr;
    std::size_t bytes = 0;
    Store() = default;
    Store(const Store&) = delete;
    Store& operator=(const Store&) = delete;
    ~Store();
};

// A constant string for the host to pass to a script, such as a timer's name.
Value text(std::string_view text);

// A value the host lends scripts by pointer for as long as it keeps the Lent: a struct a callback
// receives, such as the ActionCallback* of a mission's OnPreAction or the Mission::MissionScoring*
// of its GetSuccessComment, or a float that a field of one points at (inventory section 3,
// callbacks). Scripts read and write the value through the pointer, and the host reads it back
// after the call. A pointer a script keeps after the Lent is gone fails when it is used, as one
// to a returned function's local does, and is never followed. Chosen without evidence of what
// the original does with such a pointer: probe B in inventory section 3.
class Lent {
public:
    explicit Lent(Value value);
    Value pointer() const;  // A Pointer to the value, to pass as an argument or store in a field.
    Value& value();
    const Value& value() const;

private:
    std::shared_ptr<Store> store_;
};

// What went wrong when a script ran.
enum class Fault : std::uint8_t {
    script,        // An invalid operation: a division by zero, an index out of bounds, a conversion C++ forbids.
    unregistered,  // A name neither the script nor the host declares.
    arguments,     // Arguments the function, method or constructor does not take.
    stale_handle,  // A handle to an object the host deleted, or to a slot it reused.
    limit,         // A limit of Limits.
    unsupported,   // A construct the runtime does not implement.
    unparsed,      // A call of a function whose body did not parse.
    host,          // Raised by a host function.
};

struct StackEntry {
    std::string file;
    std::string function;  // Class::method or function, or what loading was doing.
    Location where;        // What the frame was running.
    bool operator==(const StackEntry&) const = default;
};

// A script failed. file, where and message locate the failure; stack lists the frames running,
// innermost first. what() reads "file:line:column: message" and then one line per frame.
struct RuntimeError : Error {
    RuntimeError(Fault fault, std::string file, Location where, std::string message, std::vector<StackEntry> stack);
    const char* what() const noexcept override;
    Fault fault;
    std::vector<StackEntry> stack;

private:
    std::string text_;
};

// Raised by a host function to fail the script call that reached it.
struct HostError : std::runtime_error {
    using std::runtime_error::runtime_error;
};

// Limits on one callback, and on each step of loading a file. Exceeding one fails that callback
// with Fault::limit. A callback that the host starts from inside another counts toward the outer
// one. In the installed scripts the longest chain of script calls is 7 functions and none
// recurses, the largest array is the editor's 513 x 513 height map, 8.4 MB as script values, and
// the largest char array holds 255 bytes. 10 million steps take about 0.2 s.
struct Limits {
    std::uint64_t steps = 10'000'000;  // Statements and expressions evaluated.
    std::uint32_t calls = 64;          // Script calls nested in one another.
    std::size_t memory = 16 << 20;     // Bytes of script values made and still alive.
    std::size_t string = 4096;         // Bytes in one string or char array.
};

class Runtime;

// What a host function receives. Arguments are converted to the declared parameter types; a
// reference, array or pointer parameter receives a Pointer, and a char* parameter a String.
class HostCall {
public:
    HostCall(Runtime& runtime, std::string_view name) : runtime_(runtime), name_(name) {}
    Value self;  // The receiver of a method: an Object or a Record.
    std::vector<Value> arguments;

    std::int32_t integer(std::size_t i) const;
    double real(std::size_t i) const;
    bool boolean(std::size_t i) const;
    std::string_view text(std::size_t i) const;  // Throws HostError for a null string.
    Handle handle(std::size_t i) const;
    // Writes through a reference or pointer argument, converting as an assignment would.
    void store(std::size_t i, const Value& value, std::size_t element = 0);
    // Writes text into a char* argument, cut to fit its array.
    void write(std::size_t i, std::string_view text);
    // Formats as printf does, with argument i as the format and the arguments after it.
    std::string format(std::size_t i) const;
    // A default instance of a host struct.
    Value record(TypeId type) const;
    std::string_view name() const { return name_; }

private:
    Runtime& runtime_;
    std::string_view name_;
};

using Native = std::function<Value(HostCall&)>;

struct HostType;
struct HostData;
struct NativeEntry;

// The types, functions and constants a host gives scripts. Register everything before creating
// a Runtime. Registration throws Error for a malformed or conflicting declaration.
class Host {
public:
    Host();
    ~Host();
    Host(const Host&) = delete;
    Host& operator=(const Host&) = delete;

    // A class of engine objects that scripts reach through handles, such as Person : GameObject.
    TypeId add_class(std::string_view name, std::string_view base = {});
    // A value type that scripts own, declared as a script declares a struct, such as
    // "struct Vector { float x; float y; float z; };", or with one scope, as in
    // "struct Mission::MissionScoring { float Efficiency; };". Array sizes must be numbers.
    TypeId add_struct(std::string_view declaration);
    // A type name whose values are integers, such as ActionCallbackResult.
    void add_enum(std::string_view name);
    // A named value such as "ACTION_NEWLIST" or "Math::RANDMAX".
    void add_constant(std::string_view name, Value value);
    // A function, method, constructor or destructor, declared as a script would declare it:
    //   "void Game::GetTime(int& h, int& m, int& s)"  a function of a scope that is not a type
    //   "bool GameObject::HasCommand(const char*)"    a method of a registered class or struct
    //   "static int Vehicle::Count()"                 a function of a registered type
    //   "Vehicle(GameObject*)"  "~CommandScript()"    a constructor and a destructor
    //   "int snprintf(char*, int, const char*, ...)"  a function, here taking more arguments
    //   "Vector operator-(Vector, Vector)"            an operator on a registered struct
    // Several functions may share a name if their parameters differ. An operator takes one or two
    // parameters, one of them a registered struct: + - * / % == != < > <= >= & | with two, - with
    // one, and += -= *= /= %= &= |= with the struct it changes first, by reference. An operator
    // a script applies to a host struct runs the host's operator of that name; there is no other.
    void add(std::string_view signature, Native native);
    // Whether a handle still names a live object. Without it every non-null handle is stale.
    std::function<bool(const Handle&)> alive;

    TypeId find_type(std::string_view name) const;  // 0 if not registered.
    const HostType& type(TypeId id) const;
    const std::vector<NativeEntry>* function(std::string_view scope, std::string_view name) const;
    const Value* constant(std::string_view scope, std::string_view name) const;
    std::string type_name(TypeId id) const;

private:
    std::unique_ptr<HostData> data_;
};

struct ModuleData;

// A loaded file: its globals and one instance of each object it declares, as the engine's rewrite
// of a script makes them (inventory section 3).
class Module {
public:
    explicit Module(std::unique_ptr<ModuleData> data);
    ~Module();
    Module(const Module&) = delete;
    Module& operator=(const Module&) = delete;

    struct Instance {
        std::string name;
        std::string base;  // The base class as written.
        Object part;       // What the host's base constructor returned, or null.
        std::shared_ptr<const RuntimeError> error;  // Set if the instance did not construct.
    };
    const std::string& file() const;
    const std::vector<Instance>& instances() const;
    // What failed while the file loaded, in source order. The rest of the file loaded.
    const std::vector<RuntimeError>& errors() const;
    bool defines(std::string_view object, std::string_view method) const;
    bool defines(std::string_view function) const;
    // The file's variables and their values, for a capture of its state: PROCESS_ID, then the
    // globals and object instances that loaded, in source order, then the static locals that have
    // run, in source order, each named "static <name> <line>:<column>".
    std::vector<std::pair<std::string, Value>> variables() const;

private:
    friend class Runtime;
    std::unique_ptr<ModuleData> data_;
};

// The variables of loaded modules as plain data, for a save: the stores and characters that
// their globals, object instances and static locals reach, each once, so that values sharing one
// share it again when restored. A value names a store or characters by index into the image.
struct Image {
    struct Text {
        std::optional<std::uint32_t> chars;  // None for a null string.
    };
    struct Characters {
        std::uint32_t chars = 0;
    };
    struct Fields {
        std::uint32_t store = 0;
    };
    struct Elements {
        std::uint32_t store = 0;
    };
    // A pointer: the store and slot it points at, none once what it pointed at is gone.
    struct Target {
        std::optional<std::uint32_t> store;
        std::uint32_t index = 0;
        bool null = true;
    };
    // Value's alternatives in Value's order.
    using Value = std::variant<std::monostate, bool, std::int8_t, std::int16_t, std::uint16_t, std::int32_t, float, double, Text, Characters, Object, Fields,
                               Elements, Target>;
    struct Store {
        std::vector<Value> slots;
        // Its class: a host struct's type, or a script class by its module and name, or neither.
        TypeId host = 0;
        std::optional<std::uint32_t> module;
        std::string layout;
        Object base;
        bool constant = false;
        bool counted = true;  // Counted toward Limits::memory.
    };
    struct Chars {
        std::string text;
        std::uint64_t capacity = 0;
        bool constant = false;
        bool counted = true;
    };
    struct Place {
        std::uint32_t store = 0, slot = 0;
    };
    struct Module {
        std::vector<std::pair<std::string, Place>> globals;       // By name.
        std::vector<std::pair<std::string, std::string>> failed;  // Globals whose initializer failed, and why, by name.
        std::vector<std::optional<std::uint32_t>> instances;      // Each object's instance, none if it did not construct.
        std::vector<std::pair<Location, Place>> statics;          // The static locals that have run, by where they are declared.
    };
    std::vector<Store> stores;
    std::vector<Chars> chars;
    std::vector<Module> modules;
};

class Runtime {
public:
    Runtime(const Host& host, Limits limits = {});
    ~Runtime();
    Runtime(const Runtime&) = delete;
    Runtime& operator=(const Runtime&) = delete;

    // Loads the file a logical name such as "mod:Scripts/Game/Command/move.script" selects in
    // roots. process_id is the PROCESS_ID constant the engine's rewrite gives each file. Throws
    // content::Error if the file is missing or unreadable and Error if it does not parse. Other
    // failures are kept in the module's errors() and the rest of the file loads. Each load makes
    // a module of its own, with its own globals and instances, also for a file already loaded.
    std::unique_ptr<Module> load(content::Roots roots, std::string_view logical, std::int32_t process_id);
    // Runs the destructors of the module's instances, newest first, then the host's destructor
    // of each base. Returns what failed. Throws Error if the module is running.
    std::vector<RuntimeError> unload(Module& module);

    // Calls a method of an object's instance, or a free function. Throws RuntimeError.
    Value call(Module& module, std::string_view object, std::string_view method, std::span<const Value> arguments);
    Value call(Module& module, std::string_view function, std::span<const Value> arguments);

    // The variables of modules, made by this runtime, while none runs. Throws Error for a pointer
    // to a value that no variable of theirs holds, which only the host can be keeping alive.
    Image image(std::span<const Module* const> modules) const;
    // Gives modules, loaded again from the files image was made of and in the same order, the
    // variables image holds, replacing those loading gave them. Throws Error if image does not fit
    // them.
    void restore(std::span<Module* const> modules, const Image& image);

    // A default instance of a host struct.
    Value record(TypeId type);
    const Host& host() const;
    const Limits& limits() const;
    std::size_t live_bytes() const;

private:
    friend class HostCall;
    struct State;
    std::unique_ptr<State> state_;
};

// Formats as printf does (inventory section 2: System::Log, System::Print, System::Error and
// snprintf take printf formats). Throws HostError for a conversion the arguments do not match,
// one C does not define, or output longer than max_length.
std::string format(std::string_view format, std::span<const Value> arguments, std::size_t max_length);
}
