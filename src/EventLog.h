#ifndef EVENT_LOG_H
#define EVENT_LOG_H

#include <condition_variable>
#include <fstream>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

// One JSON object per line, e.g.
//   {"ts_ms":1731800000123,"node":2,"event":"became_leader","term":5}
// Written to events_<node>.jsonl; every plot and correctness check (E1: at most
// one leader per term) is computed from these files by a script later.
//
// Log() only appends the line to an in-memory queue (fast, safe to call while
// holding RaftNode::mu). A background thread writes + flushes every ~10 ms, so
// a slow disk (WSL /mnt/c, NFS home on Khoury) can never stall Raft's lock.
// Order is kept: lines are written in the order Log() was called.
// Trade-off: kill -9 loses at most the last ~10 ms of events.
// Set RAFT_ECHO=1 to also print every event to stderr (debugging).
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
    // `fields` is extra JSON without braces, e.g. "\"term\":5,\"votes\":3"
    void Log(const std::string &event, const std::string &fields = "");
};

long long NowMs();   // wall-clock milliseconds (comparable across machines only roughly)

#endif
