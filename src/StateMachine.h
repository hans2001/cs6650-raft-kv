#ifndef STATE_MACHINE_H
#define STATE_MACHINE_H

#include <map>
#include <string>

// The replicated KV store (step 3). Every node owns one; RaftNode's ApplierLoop
// feeds it committed commands in log order, so all nodes end in the same state.
//
// Commands are text, space separated, keys/values contain no spaces:
//   "PUT k v"  -> "OK"
//   "GET k"    -> value, or "" if k was never written (reads go through the log
//                 too: the simplest linearizable read)
//   anything else -> "ERR"
//
// Only ApplierLoop calls Apply (one thread), so no lock is needed here.
// MUST be deterministic: no clocks, no randomness.
class StateMachine {
public:
    std::string Apply(const std::string &cmd);

private:
    std::map<std::string, std::string> kv;
};

#endif
