#include "EventLog.h"

#include <chrono>
#include <cstdlib>
#include <iostream>

long long NowMs() {
    using namespace std::chrono;
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

void EventLog::Open(int id, const std::string &dir) {
    node_id = id;
    out.open(dir + "/events_" + std::to_string(id) + ".jsonl", std::ios::app);
    const char *e = std::getenv("RAFT_ECHO");
    echo = (e != nullptr && std::string(e) == "1");
    writer = std::thread(&EventLog::WriterLoop, this);
}

EventLog::~EventLog() {
    {
        std::lock_guard<std::mutex> lock(mu);
        stop = true;
    }
    cv.notify_all();
    if (writer.joinable()) writer.join();
}

void EventLog::Log(const std::string &event, const std::string &fields) {
    std::string line = "{\"ts_ms\":" + std::to_string(NowMs()) +
                       ",\"node\":" + std::to_string(node_id) +
                       ",\"event\":\"" + event + "\"";
    if (!fields.empty()) line += "," + fields;
    line += "}";

    std::lock_guard<std::mutex> lock(mu);
    pending.push_back(std::move(line));
    cv.notify_one();
}

void EventLog::WriterLoop() {
    std::vector<std::string> batch;
    std::unique_lock<std::mutex> lock(mu);
    while (true) {
        cv.wait_for(lock, std::chrono::milliseconds(10), [this] { return stop || !pending.empty(); });
        batch.swap(pending);
        bool done = stop;
        lock.unlock();
        for (const std::string &line : batch) {   // disk I/O without any lock held
            out << line << '\n';
            if (echo) std::cerr << line << '\n';
        }
        if (!batch.empty()) out.flush();
        batch.clear();
        if (done) return;
        lock.lock();
    }
}
