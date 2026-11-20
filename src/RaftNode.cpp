#include "RaftNode.h"

#include <algorithm>
#include <functional>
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
    std::thread(&RaftNode::ApplierLoop, this).detach();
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

void RaftNode::SetBlocked(const std::vector<int> &peer_ids) {
    std::string ids;
    {
        std::lock_guard<std::mutex> lock(block_mu);
        blocked = std::set<int>(peer_ids.begin(), peer_ids.end());
        for (int p : blocked) ids += (ids.empty() ? "" : ",") + std::to_string(p);
    }
    events->Log("blocked", "\"peers\":[" + ids + "]");
}

bool RaftNode::IsBlocked(int peer_id) {
    std::lock_guard<std::mutex> lock(block_mu);
    return blocked.count(peer_id) > 0;
}

bool RaftNode::CallRequestVote(PeerClient &peer, const RequestVoteArgs &args, RequestVoteReply &reply) {
    int type;
    std::string buf;
    if (IsBlocked(peer.Id())) return false;   // simulated partition: "cannot reach"
    if (!peer.Call(MSG_REQUEST_VOTE, args.Marshal(), type, buf)) return false;
    if (type != MSG_REQUEST_VOTE_REPLY) return false;
    reply.Unmarshal(buf);
    return true;
}

bool RaftNode::CallAppendEntries(PeerClient &peer, const AppendEntriesArgs &args, AppendEntriesReply &reply) {
    int type;
    std::string buf;
    if (IsBlocked(peer.Id())) return false;   // simulated partition: "cannot reach"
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
// Raft rules: paper Figure 2 + §5.2 (election) + §5.4.1 (up-to-date check).
// =============================================================================

RequestVoteReply RaftNode::HandleRequestVote(const RequestVoteArgs &args) {
    std::lock_guard<std::mutex> lock(mu);
    RequestVoteReply reply;
    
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
    
    if (args.term < current_term) { 
        reply.term = current_term;
        return reply;
    } 
    
    if (args.term > current_term || role == CANDIDATE) {
        BecomeFollower(args.term);
    }
 
    reply.term = current_term;
    leader_id = args.leader_id;
    ResetElectionTimer();

    const int last_log_index = LastLogIndex(); 
    if (args.prev_log_index > last_log_index || log[args.prev_log_index].term != args.prev_log_term) { 
        reply.success = false;
        reply.match_index = last_log_index;   // hint: "my log ends here", so the leader can jump back instead of -1 per heartbeat
        return reply;
    }

    int prev = args.prev_log_index;      
    
    size_t j = 0;
    for (; j < args.entries.size(); j++) {           
        int idx = prev + 1 + j;
        if (idx > last_log_index) break;             
        if (log[idx].term != args.entries[j].term) break;  
    }                                              

    if (j < args.entries.size()) {
        log.resize(prev + 1 + j);
        log.insert(log.end(), args.entries.begin() + j, args.entries.end());
    }

    const int last_new = prev + args.entries.size();
    reply.match_index = last_new;
    
    if (args.leader_commit > commit_index) { 
        commit_index = min(args.leader_commit, last_new);
        apply_cv.notify_all();
    }
    reply.success = true;
    return reply;
}

void RaftNode::BecomeFollower(int term) {
    role = FOLLOWER;
    if (term > current_term) {
        current_term = term;
        voted_for = -1;
    }
    events->Log("became_follower", "\"term\":" + std::to_string(current_term));
    ResetElectionTimer();
}

void RaftNode::BecomeLeader() {
    leader_id = id;
    role = LEADER;
    next_index.assign(peers.size(), LastLogIndex() + 1);
    match_index.assign(peers.size(), 0);
    in_flight.assign(peers.size(), false);
    next_heartbeat = Clock::now();   // TimerLoop sends the first heartbeat within 10 ms
    events->Log("became_leader", "\"term\":" + std::to_string(current_term));
}

void RaftNode::StartElection() {
    RequestVoteArgs args;
    int election_term;
    auto votes = std::make_shared<int>(1);
    { 
        std::lock_guard<std::mutex> lock(mu);
        role = CANDIDATE;
        current_term++;
        election_term = current_term;
        voted_for = id;
        ResetElectionTimer();
        args.term = election_term;
        args.candidate_id = id;
        args.last_log_index = LastLogIndex();
        args.last_log_term = LastLogTerm();
        events->Log("start_election", "\"term\":" + std::to_string(election_term));
    }
 
    for (size_t i = 0; i < peers.size(); i++) {
        std::thread([this, i, args, election_term, votes]() {
            RequestVoteReply reply;
            if (!CallRequestVote(*peers[i], args, reply)) return;   

            std::lock_guard<std::mutex> lock(mu);
            if (reply.term > current_term) {
                BecomeFollower(reply.term);
                return;
            }
            if (role != CANDIDATE || current_term != election_term) { 
                return;
            }
            if (reply.vote_granted) {
                ++*votes;
                if (*votes >= Majority()) {
                    BecomeLeader();
                }
            }
        }).detach();
    }
}

void RaftNode::AdvanceCommitIndex() {
    for (int N = LastLogIndex(); N > commit_index; N--) {
        if (log[N].term != current_term) continue;
        
        int count = 1;
        for (size_t i = 0; i < match_index.size(); i++) {
            if (match_index[i] >= N) count++;
        }
        if (count >= Majority()) {
            commit_index = N;
            apply_cv.notify_all();
            events->Log("commit", "\"index\":" + std::to_string(N));
            break;
        }
    }
}

void RaftNode::SendHeartbeats() {
    std::vector<AppendEntriesArgs> all(peers.size());
    std::vector<bool> send(peers.size(), false);

    {
        std::lock_guard<std::mutex> lock(mu);
        if (role != LEADER) {
            return;
        }
        for (size_t i = 0; i < peers.size(); i++) {
            // At most one AppendEntries per peer in flight. Without this, a slow or hung
            // peer gets a new thread every 50 ms, all queued on its PeerClient lock, and
            // the same entries are sent again and again.
            if (in_flight[i]) continue;
            in_flight[i] = true;
            send[i] = true;

            int prev = next_index[i] - 1;
            int end = std::min(LastLogIndex() + 1, next_index[i] + MAX_ENTRIES_PER_AE);

            all[i].term = current_term;
            all[i].leader_id = id;
            all[i].leader_commit = commit_index;
            all[i].prev_log_index = prev;
            all[i].prev_log_term  = log[prev].term;
            all[i].entries = std::vector<LogEntry>(log.begin() + next_index[i], log.begin() + end);
        }
    }

    for (size_t i = 0; i < peers.size(); i++) {
        if (!send[i]) continue;
        std::thread([this, i, args = all[i]]() {
            AppendEntriesReply reply;
            bool got = CallAppendEntries(*peers[i], args, reply);

            std::lock_guard<std::mutex> lock(mu);
            if (args.term == current_term && i < in_flight.size()) in_flight[i] = false;
            if (!got) return;
            if (reply.term > current_term) {
                BecomeFollower(reply.term);
            }

            if (role != LEADER || current_term != args.term) return;

            if (reply.success) {   
                if (reply.match_index > match_index[i]) {
                    match_index[i] = reply.match_index;
                    next_index[i]  = match_index[i] + 1;
                    AdvanceCommitIndex();
                }
            } else  {
                // Follower's log ends at reply.match_index: jump there at once (empty log after a
                // restart -> 1 round trip). Conflicting tail -> still back off by 1. Never below 1.
                next_index[i] = std::max(1, std::min(next_index[i] - 1, reply.match_index + 1));
            }
            // Entries were proposed while this RPC was in flight (or we backed off):
            // send the next batch now instead of waiting for the next 50 ms beat.
            if (next_index[i] <= LastLogIndex()) next_heartbeat = Clock::now();
        }).detach();
    }
}

bool RaftNode::Propose(const std::string &cmd, int &index, int &term) {
    {
        std::lock_guard<std::mutex> lock(mu);
        if (role != LEADER) {
            return false;
        }

        log.push_back(LogEntry{current_term, cmd});
        index = LastLogIndex();
        term = current_term;
        next_heartbeat = Clock::now();   // replicate now (TimerLoop, <= 10 ms), not at the next 50 ms beat
        events->Log("propose", "\"index\":" + std::to_string(index) + ",\"term\":"  + std::to_string(current_term));
    }
    return true;
}

void RaftNode::ApplierLoop() {
    std::unique_lock<std::mutex> lock(mu);
    while (true) {
        apply_cv.wait(lock, [this]{ return last_applied < commit_index; });
        int idx = last_applied + 1;
        std::string cmd = log[idx].command;
        lock.unlock();
        // Outside the lock: only this thread touches `sm`, and a slow Apply must not
        // block heartbeats/votes. log[idx] is committed, so it can never be truncated.
        std::string res = sm ? sm->Apply(cmd) : "";
        lock.lock();
        last_applied = idx;
        results[idx] = res;                                    // picked up by WaitApplied
        if (idx > RESULTS_KEPT) results.erase(idx - RESULTS_KEPT);   // unclaimed results (followers, timeouts)
        events->Log("apply", "\"index\":" + std::to_string(idx));
        apply_cv.notify_all();
    }
}

bool RaftNode::WaitApplied(int index, int term, int timeout_ms, std::string &result) {
    std::unique_lock<std::mutex> lock(mu);
    bool ok = apply_cv.wait_for(lock, std::chrono::milliseconds(timeout_ms), [&]{ return last_applied >= index; });
    if (!ok) return false;
    if (log[index].term != term) return false;
    auto it = results.find(index);
    result = (it == results.end()) ? "" : it->second;
    if (it != results.end()) results.erase(it);
    return true;
}

DumpLogReply RaftNode::DumpLog() {
    std::lock_guard<std::mutex> lock(mu);
    std::string all;
    for (int i = 1; i <= commit_index; i++) {
        all += std::to_string(log[i].term) + ":" + log[i].command + "\n";   // separators: (1,"2x") != (12,"x")
    }
    DumpLogReply r;
    r.commit_index = commit_index;
    r.hash = std::to_string(std::hash<std::string>{}(all));
    return r;
}
// Step 3. Not leader -> tell the client who is. Leader -> append, then block this
// connection thread until the entry is applied (or 2 s pass / it gets overwritten).
// No lock here: Propose, WaitApplied and GetStatus each take `mu` themselves.
ClientReply RaftNode::HandleClientRequest(const std::string &cmd) {
    ClientReply r;
    int index, term;
    if (!Propose(cmd, index, term)) {
        r.status = CLIENT_NOT_LEADER;
        r.leader_hint = GetStatus().leader_id;   // -1 if unknown (election in progress)
        return r;
    }
    r.status = WaitApplied(index, term, CLIENT_WAIT_MS, r.result) ? CLIENT_OK : CLIENT_RETRY;
    return r;
}
