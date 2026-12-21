#include "content/keys.hpp"
#include "content/error.hpp"
#include "content/xml.hpp"

namespace content {
std::vector<KeyBinding> read_key_bindings(std::span<const std::byte> data) {
    const XmlElement root = read_xml(data);
    if (root.name != "keys") throw Error("a key bindings file whose root is <" + root.name + ">, not <keys>");
    std::vector<KeyBinding> bindings;
    for (const XmlElement& element : root.children) {
        if (element.name != "binding") throw Error("a <" + element.name + "> in the key bindings, not a <binding>");
        const std::string* key = element.attribute("key");
        const std::string* action = element.attribute("action");
        if (!key || !action) throw Error("a key binding without its key and action");
        bindings.push_back({*key, *action});
    }
    return bindings;
}
}
