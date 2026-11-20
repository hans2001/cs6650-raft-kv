#include "RaftMessages.h"

#include "Wire.h"

// Field order in Marshal must match Unmarshal exactly.

std::string RequestVoteArgs::Marshal() const {
    std::string b;
    PutInt(b, term);
    PutInt(b, candidate_id);
    PutInt(b, last_log_index);
    PutInt(b, last_log_term);
    return b;
}

void RequestVoteArgs::Unmarshal(const std::string &b) {
    size_t o = 0;
    term = GetInt(b, o);
    candidate_id = GetInt(b, o);
    last_log_index = GetInt(b, o);
    last_log_term = GetInt(b, o);
}

std::string RequestVoteReply::Marshal() const {
    std::string b;
    PutInt(b, term);
    PutInt(b, vote_granted ? 1 : 0);
    return b;
}

void RequestVoteReply::Unmarshal(const std::string &b) {
    size_t o = 0;
    term = GetInt(b, o);
    vote_granted = GetInt(b, o) != 0;
}

std::string AppendEntriesArgs::Marshal() const {
    std::string b;
    PutInt(b, term);
    PutInt(b, leader_id);
    PutInt(b, prev_log_index);
    PutInt(b, prev_log_term);
    PutInt(b, leader_commit);
    PutInt(b, static_cast<int>(entries.size()));
    for (const LogEntry &e : entries) {
        PutInt(b, e.term);
        PutString(b, e.command);
    }
    return b;
}

void AppendEntriesArgs::Unmarshal(const std::string &b) {
    size_t o = 0;
    term = GetInt(b, o);
    leader_id = GetInt(b, o);
    prev_log_index = GetInt(b, o);
    prev_log_term = GetInt(b, o);
    leader_commit = GetInt(b, o);
    int n = GetInt(b, o);
    entries.clear();
    for (int i = 0; i < n && o < b.size(); i++) {
        LogEntry e;
        e.term = GetInt(b, o);
        e.command = GetString(b, o);
        entries.push_back(e);
    }
}

std::string AppendEntriesReply::Marshal() const {
    std::string b;
    PutInt(b, term);
    PutInt(b, success ? 1 : 0);
    PutInt(b, match_index);
    return b;
}

void AppendEntriesReply::Unmarshal(const std::string &b) {
    size_t o = 0;
    term = GetInt(b, o);
    success = GetInt(b, o) != 0;
    match_index = GetInt(b, o);
}

std::string StatusReply::Marshal() const {
    std::string b;
    PutInt(b, node_id);
    PutInt(b, role);
    PutInt(b, term);
    PutInt(b, leader_id);
    PutInt(b, last_log_index);
    PutInt(b, commit_index);
    return b;
}

void StatusReply::Unmarshal(const std::string &b) {
    size_t o = 0;
    node_id = GetInt(b, o);
    role = GetInt(b, o);
    term = GetInt(b, o);
    leader_id = GetInt(b, o);
    last_log_index = GetInt(b, o);
    commit_index = GetInt(b, o);
}

std::string ProposeReply::Marshal() const {
    std::string b;
    PutInt(b, ok ? 1 : 0);
    PutInt(b, index);
    PutInt(b, term);
    PutInt(b, leader_id);
    return b;
}

void ProposeReply::Unmarshal(const std::string &b) {
    size_t o = 0;
    ok = GetInt(b, o) != 0;
    index = GetInt(b, o);
    term = GetInt(b, o);
    leader_id = GetInt(b, o);
}

std::string DumpLogReply::Marshal() const {
    std::string b;
    PutInt(b, commit_index);
    PutInt(b, hashed_upto);
    PutString(b, hash);
    return b;
}

void DumpLogReply::Unmarshal(const std::string &b) {
    size_t o = 0;
    commit_index = GetInt(b, o);
    hashed_upto = GetInt(b, o);
    hash = GetString(b, o);
}
std::string ClientReply::Marshal() const {
    std::string b;
    PutInt(b, status);
    PutInt(b, leader_hint);
    PutString(b, result);
    return b;
}

void ClientReply::Unmarshal(const std::string &b) {
    size_t o = 0;
    status = GetInt(b, o);
    leader_hint = GetInt(b, o);
    result = GetString(b, o);
}

std::string BlockArgs::Marshal() const {
    std::string b;
    PutInt(b, static_cast<int>(peer_ids.size()));
    for (int p : peer_ids) PutInt(b, p);
    return b;
}

void BlockArgs::Unmarshal(const std::string &b) {
    size_t o = 0;
    int n = GetInt(b, o);
    peer_ids.clear();
    for (int i = 0; i < n; i++) peer_ids.push_back(GetInt(b, o));
}
