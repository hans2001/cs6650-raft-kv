#include "StateMachine.h"

#include <sstream>

std::string StateMachine::Apply(const std::string &cmd) {
    std::istringstream in(cmd);
    std::string op, key, value;
    in >> op >> key;
    if (key.empty()) return "ERR";
    if (op == "PUT" && (in >> value)) {
        kv[key] = value;
        return "OK";
    }
    if (op == "GET") {
        auto it = kv.find(key);
        return it == kv.end() ? "" : it->second;
    }
    return "ERR";
}
