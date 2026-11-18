#include "RaftNode.h"

#include <thread>
using namespace std;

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
    if (args.term > current_term) { 
        BecomeFollower(args.term);
    }
    
    reply.term = current_term;
    if (args.term < current_term) {
        return reply;
    }
    
    const bool log_ok = args.last_log_term > LastLogTerm() || ((args.last_log_term == LastLogTerm()) && (args.last_log_index >= LastLogIndex()));
    if ((voted_for == -1 || voted_for == args.candidate_id) && log_ok) {
        reply.vote_granted = true;
        voted_for  = args.candidate_id;
        events->Log("granted_vote", "\"term\":" + std::to_string(current_term) + ",\"candidate\":" + std::to_string(args.candidate_id));
        ResetElectionTimer();
    }
    return reply;
}

AppendEntriesReply RaftNode::HandleAppendEntries(const AppendEntriesArgs &args) {
    std::lock_guard<std::mutex> lock(mu);
    AppendEntriesReply reply;
    // TODO(Hans) — election part only for E1 (log matching comes with E2):
    if (args.term < current_term) { 
        reply.term = current_term;
        return reply;
    } 
    //  2. otherwise this is the legitimate leader for args.term:
    if (args.term > current_term || role == CANDIDATE) {
        BecomeFollower(args.term);
    }
    reply.success = true;
    reply.term = current_term;
    leader_id = args.leader_id;
    ResetElectionTimer();
    return reply;
}

void RaftNode::BecomeFollower(int term) {
    role = FOLLOWER;
    if (term > current_term) {
        current_term = term;
        voted_for = -1;
    }
    events->Log("became_follower", "\"term\":" + std::to_string(current_term));
}

void RaftNode::BecomeLeader() {
    leader_id = id;
    role = LEADER;
    next_index.assign(peers.size(), LastLogIndex() + 1);
    match_index.assign(peers.size(), 0);
    next_heartbeat = Clock::now();   // TimerLoop sends the first heartbeat within 10 ms
    events->Log("became_leader", "\"term\":" + std::to_string(current_term));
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
    AppendEntriesArgs args;
    {
        std::lock_guard<std::mutex> lock(mu);
        if (role != LEADER) {
            return;
        }
        args.term = current_term;
        args.leader_id = id;
        args.prev_log_index = LastLogIndex();
        args.prev_log_term = LastLogTerm();
        args.leader_commit = commit_index;
    }

    for (size_t i = 0; i < peers.size(); i++) {
        std::thread([this, i, args]() {
            AppendEntriesReply reply;
            if (!CallAppendEntries(*peers[i], args, reply)) return;   // peer down

            std::lock_guard<std::mutex> lock(mu);
            if (reply.term > current_term) {
                BecomeFollower(reply.term);
            }
        }).detach();
    }
}
