#include "RaftNode.h"

#include <thread>

const char *RoleName(int role) {
    switch (role) {
        case FOLLOWER:  return "follower";
        case CANDIDATE: return "candidate";
        case LEADER:    return "leader";
    }
    return "?";
}

RaftNode::RaftNode(int id_, const std::vector<PeerInfo> &peer_infos, EventLog *events_)
    : id(id_), events(events_), rng(std::random_device{}() ^ static_cast<unsigned>(id_)) {
    for (const PeerInfo &p : peer_infos) {
        peers.emplace_back(new PeerClient(p.id, p.ip, p.port));
    }
    log.push_back(LogEntry{});   // dummy entry at index 0
    std::lock_guard<std::mutex> lock(mu);
    ResetElectionTimer();
}

void RaftNode::Start() {
    events->Log("start", "\"peers\":" + std::to_string(peers.size()));
    std::thread(&RaftNode::TimerLoop, this).detach();
}

// =============================================================================
// Helpers (done)
// =============================================================================

void RaftNode::ResetElectionTimer() {
    std::uniform_int_distribution<int> dist(ELECTION_TIMEOUT_MIN_MS, ELECTION_TIMEOUT_MAX_MS);
    election_deadline = Clock::now() + std::chrono::milliseconds(dist(rng));
}

int RaftNode::LastLogIndex() const { return static_cast<int>(log.size()) - 1; }
int RaftNode::LastLogTerm() const { return log.back().term; }

// Ticks every 10 ms. Decides WHAT to do under the lock, does it WITHOUT the lock.
void RaftNode::TimerLoop() {
    while (true) {
        std::this_thread::sleep_for(std::chrono::milliseconds(10));
        bool do_election = false, do_heartbeat = false;
        {
            std::lock_guard<std::mutex> lock(mu);
            Clock::time_point now = Clock::now();
            if (role == LEADER) {
                if (now >= next_heartbeat) {
                    next_heartbeat = now + std::chrono::milliseconds(HEARTBEAT_MS);
                    do_heartbeat = true;
                }
            } else if (now >= election_deadline) {
                do_election = true;
            }
        }
        if (do_election) StartElection();
        if (do_heartbeat) SendHeartbeats();
    }
}

bool RaftNode::CallRequestVote(PeerClient &peer, const RequestVoteArgs &args, RequestVoteReply &reply) {
    int type;
    std::string buf;
    if (!peer.Call(MSG_REQUEST_VOTE, args.Marshal(), type, buf)) return false;
    if (type != MSG_REQUEST_VOTE_REPLY) return false;
    reply.Unmarshal(buf);
    return true;
}

bool RaftNode::CallAppendEntries(PeerClient &peer, const AppendEntriesArgs &args, AppendEntriesReply &reply) {
    int type;
    std::string buf;
    if (!peer.Call(MSG_APPEND_ENTRIES, args.Marshal(), type, buf)) return false;
    if (type != MSG_APPEND_ENTRIES_REPLY) return false;
    reply.Unmarshal(buf);
    return true;
}

StatusReply RaftNode::GetStatus() {
    std::lock_guard<std::mutex> lock(mu);
    StatusReply s;
    s.node_id = id;
    s.role = role;
    s.term = current_term;
    s.leader_id = (role == LEADER) ? id : leader_id;
    s.last_log_index = LastLogIndex();
    s.commit_index = commit_index;
    return s;
}

// =============================================================================
// Raft rules: TODO(Hans)
// Spec = Raft paper Figure 2 ("Rules for Servers", "RequestVote RPC",
// "AppendEntries RPC") + §5.2 (election) + §5.4.1 (up-to-date check).
// Log an event at every role/term change, e.g.
//   events->Log("became_leader", "\"term\":" + std::to_string(current_term));
// E1 checks "at most one leader per term" from those lines.
// =============================================================================

RequestVoteReply RaftNode::HandleRequestVote(const RequestVoteArgs &args) {
    std::lock_guard<std::mutex> lock(mu);
    RequestVoteReply reply;
    // TODO(Hans):
    //  1. args.term > current_term  -> BecomeFollower(args.term) (step down, clear vote)
    //  2. args.term < current_term  -> reply false
    //  3. grant iff (voted_for == -1 || voted_for == args.candidate_id)
    //     AND candidate's log is at least as up-to-date as ours
    //     (compare last log TERM first, then last log INDEX — §5.4.1)
    //  4. if granted: voted_for = candidate, ResetElectionTimer()
    //     (reset ONLY when granting, not on every RequestVote)
    reply.term = current_term;
    reply.vote_granted = false;
    return reply;
}

AppendEntriesReply RaftNode::HandleAppendEntries(const AppendEntriesArgs &args) {
    std::lock_guard<std::mutex> lock(mu);
    AppendEntriesReply reply;
    // TODO(Hans) — election part only for E1 (log matching comes with E2):
    //  1. args.term < current_term -> reply false (stale leader)
    //  2. otherwise this is the legitimate leader for args.term:
    //     if args.term > current_term, or we are a CANDIDATE -> BecomeFollower(args.term)
    //     leader_id = args.leader_id; ResetElectionTimer()
    //  3. reply success (for now; prevLogIndex/prevLogTerm check in E2)
    reply.term = current_term;
    reply.success = false;
    return reply;
}

void RaftNode::BecomeFollower(int term) {
    // TODO(Hans): role = FOLLOWER; if term > current_term then
    //   current_term = term, voted_for = -1. Log "became_follower".
    (void)term;
}

void RaftNode::BecomeLeader() {
    // TODO(Hans): role = LEADER; leader_id = id;
    //   next_index = all LastLogIndex()+1, match_index = all 0;
    //   next_heartbeat = Clock::now() (send a heartbeat right away). Log "became_leader".
}

void RaftNode::StartElection() {
    // TODO(Hans):
    //  Under the lock:
    //    role = CANDIDATE; current_term++; voted_for = id; ResetElectionTimer();
    //    build RequestVoteArgs (term, id, LastLogIndex(), LastLogTerm());
    //    remember `int election_term = current_term;` Log "start_election".
    //  Without the lock:
    //    one std::thread per peer -> CallRequestVote(...)
    //    (sequential calls would make one dead peer delay the whole election)
    //  When each reply comes back (re-lock!):
    //    reply.term > current_term        -> BecomeFollower(reply.term)
    //    role != CANDIDATE || current_term != election_term -> ignore (stale reply)
    //    vote_granted -> votes++; if votes >= Majority() -> BecomeLeader()
    //  Hint: keep the vote counter in a std::shared_ptr<int> captured by the
    //  threads, guarded by mu, so it outlives this function.
}

void RaftNode::SendHeartbeats() {
    // TODO(Hans):
    //  Under the lock: if role != LEADER return; build AppendEntriesArgs with
    //    term = current_term, leader_id = id, empty entries,
    //    prev_log_index = LastLogIndex(), prev_log_term = LastLogTerm(),
    //    leader_commit = commit_index.
    //  Without the lock: one std::thread per peer -> CallAppendEntries(...)
    //  On reply (re-lock): reply.term > current_term -> BecomeFollower(reply.term)
}
