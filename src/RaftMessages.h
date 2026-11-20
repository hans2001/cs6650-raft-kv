#ifndef RAFT_MESSAGES_H
#define RAFT_MESSAGES_H

#include <string>
#include <vector>

// Frame types (first int of every frame, see Wire.h).
enum MsgType {
    MSG_REQUEST_VOTE         = 1,
    MSG_REQUEST_VOTE_REPLY   = 2,
    MSG_APPEND_ENTRIES       = 3,
    MSG_APPEND_ENTRIES_REPLY = 4,
    MSG_STATUS               = 10,   // control: ask a node for role/term/leader
    MSG_STATUS_REPLY         = 11,
    MSG_PROPOSE              = 12,         
    MSG_PROPOSE_REPLY        = 13,
    MSG_DUMP_LOG             = 14,
    MSG_DUMP_LOG_REPLY       = 15,
    MSG_BLOCK                = 16,   // control (step 4): BlockArgs, simulate a partition
    MSG_UNBLOCK              = 17,   // control: empty payload, heal
    MSG_CONTROL_ACK          = 18,   // reply to BLOCK / UNBLOCK
    MSG_CLIENT_REQUEST       = 20,   // payload = command text, e.g. "PUT k v" / "GET k"
    MSG_CLIENT_REPLY         = 21,   // ClientReply
};

// Outcome of one client request (step 3).
enum ClientStatus {
    CLIENT_OK         = 0,   // committed + applied; `result` is the state machine's answer
    CLIENT_NOT_LEADER = 1,   // ask `leader_hint` instead (-1 = unknown, try another node)
    CLIENT_RETRY      = 2,   // timed out or the entry was overwritten by a new leader
};

// One log entry (Raft paper Fig. 2: "each entry contains command for state
// machine, and term when entry was received by leader").
struct LogEntry {
    int term = 0;
    std::string command;    // opaque bytes for now (KV / job commands later)
};

// ---- RequestVote (Fig. 2) -------------------------------------------------
struct RequestVoteArgs {
    int term = 0;
    int candidate_id = -1;
    int last_log_index = 0;
    int last_log_term = 0;

    std::string Marshal() const;
    void Unmarshal(const std::string &buf);
};

struct RequestVoteReply {
    int term = 0;
    bool vote_granted = false;

    std::string Marshal() const;
    void Unmarshal(const std::string &buf);
};

// ---- AppendEntries (Fig. 2); empty `entries` = heartbeat -------------------
struct AppendEntriesArgs {
    int term = 0;
    int leader_id = -1;
    int prev_log_index = 0;
    int prev_log_term = 0;
    int leader_commit = 0;
    std::vector<LogEntry> entries;

    std::string Marshal() const;
    void Unmarshal(const std::string &buf);
};

struct AppendEntriesReply {
    int term = 0;
    bool success = false;
    int match_index = 0;    // not in Fig. 2; lets the leader update matchIndex directly

    std::string Marshal() const;
    void Unmarshal(const std::string &buf);
};

// ---- Status (control, for watch.sh / E1 checks) ---------------------------
struct StatusReply {
    int node_id = -1;
    int role = 0;           // see Role in RaftNode.h
    int term = 0;
    int leader_id = -1;     // -1 = unknown
    int last_log_index = 0;
    int commit_index = 0;

    std::string Marshal() const;
    void Unmarshal(const std::string &buf);
};

struct ProposeReply {
    bool ok = false;
    int index = 0;
    int term = 0;
    int leader_id = -1;

    std::string Marshal() const;
    void Unmarshal(const std::string &buf);
};

struct DumpLogReply {
    int commit_index = 0;
    std::string hash;

    std::string Marshal() const;
    void Unmarshal(const std::string &buf);
};

// ---- Block (step 4): the node stops talking to these peer ids ----------------
struct BlockArgs {
    std::vector<int> peer_ids;   // replaces the node's whole blocked set

    std::string Marshal() const;
    void Unmarshal(const std::string &buf);
};

// ---- Client request/reply (step 3) -----------------------------------------
struct ClientReply {
    int status = CLIENT_RETRY;   // ClientStatus
    int leader_hint = -1;
    std::string result;

    std::string Marshal() const;
    void Unmarshal(const std::string &buf);
};

#endif
