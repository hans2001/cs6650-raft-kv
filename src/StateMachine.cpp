#include "StateMachine.h"

std::string StateMachine::Apply(const std::string &cmd) {
    std::istringstream in(cmd);
    std::string op;
    in >> op;
    if (op == "PUT" || op == "GET") {
        std::string key, value;
        in >> key;
        if (key.empty()) return "ERR";
        if (op == "PUT") {
            if (!(in >> value)) return "ERR";
            kv[key] = value;
            return "OK";
        }
        auto it = kv.find(key);
        return it == kv.end() ? "" : it->second;
    }
    if (op == "SUBMIT" || op == "LEASE" || op == "HEARTBEAT" || op == "COMPLETE" ||
        op == "EXPIRE" || op == "STATS") {
        return ApplyJob(op, in);
    }
    return "ERR";
}

// TODO(Hans): the job commands, exactly as specified in StateMachine.h.
// `in` is positioned right after the op, e.g. for "LEASE w3 1700" read: in >> worker >> now_ms.
// Malformed input -> "ERR". Tests: `cd src && make test` (cases J1..J8).
std::string StateMachine::ApplyJob(const std::string &op, std::istringstream &in) {
    (void)op;
    (void)in;
    return "ERR";
}
