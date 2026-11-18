#include "EventLog.h"

#include <chrono>
#include <iostream>

long long NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

void EventLog::Open(int id, const std::string &dir) {
    node_id = id;
    out.open(dir + "/events_" + std::to_string(id) + ".jsonl", std::ios::app);
}

void EventLog::Log(const std::string &event, const std::string &fields) {
    std::string line = "{\"ts_ms\":" + std::to_string(NowMs()) +
                       ",\"node\":" + std::to_string(node_id) +
                       ",\"event\":\"" + event + "\"";
    if (!fields.empty()) line += "," + fields;
    line += "}";

    std::lock_guard<std::mutex> lock(mu);
    out << line << '\n';
    out.flush();   // survive kill -9
    if (echo) std::cerr << line << '\n';
}
