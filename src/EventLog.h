#ifndef EVENT_LOG_H
#define EVENT_LOG_H

#include <condition_variable>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

/// Appends one JSON line per event to events_<node>.jsonl. Log() only queues the
/// line; a background thread writes it, so no disk I/O happens under RaftNode::mu.
/// RAFT_ECHO=1 also prints events to stderr.
class EventLog {
    int node_id = -1;
    std::ofstream out;
    bool echo = false;

    std::mutex mu;
    std::condition_variable cv;
    std::vector<std::string> pending;
    bool stop = false;
    std::thread writer;

    void WriterLoop();

public:
    ~EventLog();
    void Open(int node_id, const std::string &dir);
    /// `fields`: extra JSON without braces, e.g. "\"term\":5".
    void Log(const std::string &event, const std::string &fields = "");
};

long long NowMs();

#endif
