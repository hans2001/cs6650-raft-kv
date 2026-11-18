#ifndef EVENT_LOG_H
#define EVENT_LOG_H

#include <fstream>
#include <mutex>
#include <string>

// One JSON object per line, e.g.
//   {"ts_ms":1731800000123,"node":2,"event":"became_leader","term":5}
// Written to events_<node>.jsonl; every plot and correctness check (E1: at most
// one leader per term) is computed from these files by a script later.
class EventLog {
    int node_id = -1;
    std::ofstream out;
    std::mutex mu;
    bool echo = true;   // also print to stderr while developing

public:
    void Open(int node_id, const std::string &dir);
    // `fields` is extra JSON without braces, e.g. "\"term\":5,\"votes\":3"
    void Log(const std::string &event, const std::string &fields = "");
};

long long NowMs();   // wall-clock milliseconds (comparable across machines only roughly)

#endif
