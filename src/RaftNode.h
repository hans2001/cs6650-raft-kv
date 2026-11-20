#ifndef RAFT_NODE_H
#define RAFT_NODE_H

#include <atomic>
#include <chrono>
#include <memory>
#include <mutex>
#include <random>
#include <vector>
#include <condition_variable>
#include <map>
#include <set>

#include "EventLog.h"
#include "PeerClient.h"
#include "RaftMessages.h"
#include "StateMachine.h"

enum Role { FOLLOWER = 0, CANDIDATE = 1, LEADER = 2 };
const char *RoleName(int role);

struct PeerInfo {
    int id;
    std::string ip;
    int port;
};

// Timing (plan report §4; tune during evaluation).
const int HEARTBEAT_MS = 50;
const int ELECTION_TIMEOUT_MIN_MS = 150;
const int ELECTION_TIMEOUT_MAX_MS = 300;
const int CLIENT_WAIT_MS = 2000;       // HandleClientRequest: max wait for commit+apply
const int MAX_ENTRIES_PER_AE = 500;    // cap one AppendEntries (bounded frames when a peer is far behind)
const int RESULTS_KEPT = 10000;        // unclaimed apply results kept (followers / timed-out clients)

// Raft node. All fields below are protected by `mu`.
// RULE: never hold `mu` while doing network I/O (PeerClient::Call). Copy what
// you need under the lock, unlock, send, then re-lock and RE-CHECK that the
// term / role did not change while you were waiting for replies.
class RaftNode {
public:
    RaftNode(int id, const std::vector<PeerInfo> &peers, EventLog *events);

    void Start();   // spawns the timer thread; returns immediately

    // Called by ServerMain's connection threads when a peer's RPC arrives.
    RequestVoteReply HandleRequestVote(const RequestVoteArgs &args);
    AppendEntriesReply HandleAppendEntries(const AppendEntriesArgs &args);
    StatusReply GetStatus();
    DumpLogReply DumpLog();

    // Called by connection threads when a client sends a command.
    bool Propose(const std::string &cmd, int &index, int &term);
    bool WaitApplied(int index, int term, int timeout_ms, std::string &result);

    // Step 3. Called by connection threads on MSG_CLIENT_REQUEST.
    // Not leader -> NOT_LEADER + leader_hint; else Propose, WaitApplied(.., 2000, ..)
    // -> OK + result, otherwise RETRY.
    ClientReply HandleClientRequest(const std::string &cmd);

    // Call once before Start(). ApplierLoop hands committed commands to `s`.
    void SetStateMachine(StateMachine *s) { sm = s; }

    // Step 4: simulated network partition (no root needed). A blocked peer is
    // unreachable in BOTH directions: our RPCs to it fail at once (CallXxx), and
    // ServerMain drops its RequestVote/AppendEntries by closing the connection.
    // Own lock (block_mu), never `mu`, so ServerMain can check it cheaply.
    void SetBlocked(const std::vector<int> &peer_ids);   // replaces the set; empty = heal
    bool IsBlocked(int peer_id);

private:
    std::mutex block_mu;
    std::set<int> blocked;           // protected by block_mu (not mu)

    StateMachine *sm = nullptr;      // not owned; set before Start(), only ApplierLoop uses it
    std::map<int, std::string> results;   // log index -> Apply() result, taken by WaitApplied
    std::vector<bool> in_flight;     // per peer: an AppendEntries is still waiting for its reply

    using Clock = std::chrono::steady_clock;

    // ---- identity / peers -------------------------------------------------
    const int id;
    std::vector<std::unique_ptr<PeerClient>> peers;   // excludes self
    EventLog *events;

    std::mutex mu;

    // ---- persistent state (Fig. 2; on disk later, S1/E10) -----------------
    int current_term = 0;
    int voted_for = -1;              // -1 = none in current_term
    std::vector<LogEntry> log;       // log[0] is a dummy (term 0); real entries start at 1

    // ---- volatile state ----------------------------------------------------
    int commit_index = 0;
    int last_applied = 0;
    Role role = FOLLOWER;
    int leader_id = -1;              // who we think the leader is (-1 = unknown)

    // ---- leader-only state (reinitialized in BecomeLeader) -----------------
    std::vector<int> next_index;     // indexed like `peers`
    std::vector<int> match_index;
    std::condition_variable apply_cv;

    // ---- timers --------------------------------------------------------------
    Clock::time_point election_deadline;
    Clock::time_point next_heartbeat;
    std::mt19937 rng;

    // ---- helpers (implemented) -------------------------------------------
    void TimerLoop();
    void ResetElectionTimer();       // caller holds mu
    int LastLogIndex() const;        // caller holds mu
    int LastLogTerm() const;         // caller holds mu
    int ClusterSize() const { return static_cast<int>(peers.size()) + 1; }
    int Majority() const { return ClusterSize() / 2 + 1; }

    // Synchronous RPC wrappers: marshal, PeerClient::Call, unmarshal.
    // Return false if the peer is unreachable. Call WITHOUT holding mu.
    bool CallRequestVote(PeerClient &peer, const RequestVoteArgs &args, RequestVoteReply &reply);
    bool CallAppendEntries(PeerClient &peer, const AppendEntriesArgs &args, AppendEntriesReply &reply);

    // ---- Raft rules: TODO(Hans) ---------------------------------------------
    void StartElection();            // timer fired while follower/candidate
    void SendHeartbeats();           // timer fired while leader
    void BecomeFollower(int term);   // caller holds mu
    void BecomeLeader();             // caller holds mu

    void AdvanceCommitIndex();       // caller holds mu
    void ApplierLoop();
};

#endif
