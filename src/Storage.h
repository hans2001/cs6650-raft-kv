#ifndef STORAGE_H
#define STORAGE_H

#include <string>
#include <sys/types.h>
#include <vector>

#include "RaftMessages.h"

/// Raft's persistent state on disk (paper Fig. 2): currentTerm, votedFor and the log.
///   raft_<id>.meta  "term votedFor"; replaced atomically (temp file + fsync + rename)
///   raft_<id>.log   one record per entry: "<term> <len> <command>\n", append-only;
///                   a conflict truncates it at the first removed entry
/// Callers must persist BEFORE replying or sending (see RaftNode). Not thread-safe:
/// RaftNode calls it under mu.
class Storage {
public:
    ~Storage();
    /// Opens or creates the files in `dir` and loads them. `log` gets the dummy at
    /// index 0 plus every stored entry. A torn last record (crash mid-write) is dropped.
    bool Open(const std::string &dir, int id, int &term, int &voted_for, std::vector<LogEntry> &log);
    void SaveMeta(int term, int voted_for);
    /// The log now ends at `last_kept`; drops later stored entries (no fsync).
    void TruncateAfter(int last_kept);
    /// Appends log[from..] to the file (no fsync).
    void Append(const std::vector<LogEntry> &log, int from);
    /// fsync of the log file, if anything was written since the last Sync.
    void Sync();

    /// For tests: is anything written but not yet fsynced, and how long was the log
    /// file at the last fsync (what would survive a power loss)?
    bool Dirty() const { return dirty; }
    off_t SyncedSize() const { return synced; }

private:
    std::string meta_path, log_path;
    int fd = -1;
    bool dirty = false;
    off_t synced = 0;
    std::vector<off_t> offset;   // offset[i] = file offset where entry i starts (index 0 unused)
    off_t end = 0;
};

#endif
