#ifndef RAFT_NODE_H
#define RAFT_NODE_H

#include <chrono>
#include <condition_variable>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <set>
#include <vector>

#include "EventLog.h"
#include "PeerClient.h"
#include "RaftMessages.h"
#include "StateMachine.h"
#include "Storage.h"

enum Role { FOLLOWER = 0, CANDIDATE = 1, LEADER = 2 };
const char *RoleName(int role);

struct PeerInfo {
    int id;
    std::string ip;
    int port;
};

const int HEARTBEAT_MS = 50;
const int ELECTION_TIMEOUT_MIN_MS = 150;
const int ELECTION_TIMEOUT_MAX_MS = 300;
const int CLIENT_WAIT_MS = 2000;
const int MAX_ENTRIES_PER_AE = 500;
const int RESULTS_KEPT = 10000;
const int EXPIRE_EVERY_MS = 500;

/// One Raft server (paper Fig. 2). Raft state is guarded by `mu`; never hold `mu`
/// during network I/O: copy under the lock, send unlocked, re-lock and re-check term/role.
class RaftNode {
public:
    RaftNode(int id, const std::vector<PeerInfo> &peers, EventLog *events);

    /// Starts the timer, applier and lease-checker threads.
    void Start();

    /// Peer RPC handlers (called by ServerMain connection threads).
    RequestVoteReply HandleRequestVote(const RequestVoteArgs &args);
    AppendEntriesReply HandleAppendEntries(const AppendEntriesArgs &args);

    /// Control: role/term/leader, and a hash of the committed prefix log[1..min(upto, commit)]
    /// (upto <= 0: whole committed prefix), so nodes can be compared at the same index.
    StatusReply GetStatus();
    DumpLogReply DumpLog(int upto = 0);

    /// Leader only: append `cmd`; returns its (index, term). False if not leader.
    bool Propose(const std::string &cmd, int &index, int &term);
    /// Block until entry `index` is applied. False on timeout or if the entry was
    /// overwritten (log[index].term != term).
    bool WaitApplied(int index, int term, int timeout_ms, std::string &result);
    /// Client request: NOT_LEADER + hint, or Propose + WaitApplied -> OK / RETRY.
    /// LEASE / HEARTBEAT get the leader's time appended (Layer 2).
    ClientReply HandleClientRequest(const std::string &cmd);

    /// Set before Start(); ApplierLoop feeds it committed commands.
    void SetStateMachine(StateMachine *s) { sm = s; }
    /// Before Start(): load term, vote and log from `dir`, then keep them on disk.
    /// Without it the node keeps everything in memory (unit tests).
    bool UseStorage(Storage *s, const std::string &dir);

    /// Simulated partition: a blocked peer's RPCs fail in both directions.
    /// Replaces the blocked set (empty = heal). Uses block_mu, not mu.
    void SetBlocked(const std::vector<int> &peer_ids);
    bool IsBlocked(int peer_id);

private:
    using Clock = std::chrono::steady_clock;

    const int id;
    std::vector<std::unique_ptr<PeerClient>> peers;   // excludes self
    EventLog *events;
    StateMachine *sm = nullptr;
    Storage *store = nullptr;

    std::mutex block_mu;
    std::set<int> blocked;

    std::mutex mu;

    // Persistent in the paper (not persisted here, see DEV_NOTES).
    int current_term = 0;
    int voted_for = -1;
    std::vector<LogEntry> log;       // log[0] is a dummy (term 0)

    int commit_index = 0;
    int last_applied = 0;
    Role role = FOLLOWER;
    int leader_id = -1;
    std::condition_variable apply_cv;
    std::map<int, std::string> results;   // index -> Apply() result, for WaitApplied

    // Leader only, reset in BecomeLeader. Indexed like `peers`.
    std::vector<int> next_index;
    std::vector<int> match_index;
    std::vector<bool> in_flight;     // at most one AppendEntries per peer outstanding

    Clock::time_point election_deadline;
    Clock::time_point next_heartbeat;
    std::mt19937 rng;

    void TimerLoop();
    void ApplierLoop();
    /// Leader proposes "EXPIRE <now>" every EXPIRE_EVERY_MS so stale leases go back to PENDING.
    void LeaseCheckerLoop();

    // Caller holds mu.
    void PersistMeta();
    void ResetElectionTimer();
    int LastLogIndex() const;
    int LastLogTerm() const;
    int ClusterSize() const { return static_cast<int>(peers.size()) + 1; }
    int Majority() const { return ClusterSize() / 2 + 1; }
    void BecomeFollower(int term);
    void BecomeLeader();
    void AdvanceCommitIndex();

    // Called from the timer thread, without mu.
    void StartElection();
    void SendHeartbeats();

    /// Marshal + PeerClient::Call + unmarshal. False if unreachable. Call without mu.
    bool CallRequestVote(PeerClient &peer, const RequestVoteArgs &args, RequestVoteReply &reply);
    bool CallAppendEntries(PeerClient &peer, const AppendEntriesArgs &args, AppendEntriesReply &reply);
};

#endif
