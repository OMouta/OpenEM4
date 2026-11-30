#pragma once
#include "script/runtime.hpp"
#include <optional>
#include <unordered_map>

// Shared by the host registry and the interpreter. Not for hosts.
namespace script {
// format() output over its length limit, which the interpreter reports as Fault::limit.
struct LengthError : HostError {
    using HostError::HostError;
};

struct StringHash {
    using is_transparent = void;
    std::size_t operator()(std::string_view text) const noexcept { return std::hash<std::string_view>{}(text); }
};
template <typename T>
using NameMap = std::unordered_map<std::string, T, StringHash, std::equal_to<>>;

enum class Of : std::uint8_t { void_, bool_, char_, short_, unsigned_short, int_, float_, double_, string, object, record, pointer };

// A declared type, resolved: what a variable, parameter or result holds.
struct Shape {
    Of of = Of::void_;
    Of pointee = Of::void_;          // What a pointer points at; void_ for void*.
    TypeId type = 0;                 // An object's class.
    const Layout* layout = nullptr;  // A record's class, or the class a pointer points at.
    bool reference = false;
    bool constant = false;
};

// What a type name declares.
struct Named {
    Of of = Of::void_;  // object, record, int_ for an enum, void_ if nothing.
    TypeId type = 0;
    const Layout* layout = nullptr;
};

Shape shape_of(const Type& type, const Named& named);
// "int", "const char*", "GameObject*", "Vector": a shape as a declaration spells it.
std::string spell(const Shape& shape, const Host& host);

// The fields and methods of a script class or struct, or the fields of a host struct.
struct Layout {
    std::string name;
    std::vector<const Variable*> fields;
    std::unordered_map<std::string_view, std::uint32_t> field_index;
    TypeId host = 0;  // A host struct's type.
    // A script class's.
    const Class* script = nullptr;
    ModuleData* module = nullptr;
    std::unordered_map<std::string_view, std::vector<const Function*>> methods;
    std::unordered_map<std::string_view, std::int32_t> enumerators;
    std::vector<std::string_view> enums;  // Names of its enum types.
    const Function* constructor = nullptr;
    const Function* destructor = nullptr;
    TypeId base = 0;  // The host class it derives from, if the host registers it.
    bool ready = false;  // Its enums are evaluated.
};

struct NativeEntry {
    std::string signature;  // As registered.
    Shape result;
    std::vector<Shape> parameters;
    bool variadic = false;
    Native function;
};

struct HostType {
    enum class Form : std::uint8_t { class_, struct_, enum_ };
    std::string name;
    Form form = Form::class_;
    TypeId base = 0;
    std::unique_ptr<Script> declaration;  // A struct's.
    std::unique_ptr<Layout> layout;       // A struct's.
    NameMap<std::vector<NativeEntry>> methods;  // The destructor's name is "~".
    NameMap<std::vector<NativeEntry>> statics;
    std::vector<NativeEntry> constructors;
};

struct HostData {
    std::vector<std::unique_ptr<HostType>> types;
    NameMap<TypeId> type_ids;
    NameMap<NameMap<std::vector<NativeEntry>>> functions;  // By scope, "" for none, then name.
    NameMap<NameMap<Value>> constants;
};
}
