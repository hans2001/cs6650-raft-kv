// Unit tests for step-2 edge cases (run: cd src && make test).
// Calls RaftNode handlers directly with crafted inputs (no network, no timer
// thread). Test-only access hack below.
#include <atomic>
#include <chrono>
#include <cstdio>
#include <fstream>
#include <map>
#include <memory>
#include <mutex>
#include <random>
#include <sstream>
#include <string>
#include <thread>
#include <unistd.h>
#include <vector>
#define private public
#include "RaftNode.h"
#undef private

static int fails = 0, passes = 0;
#define CHECK(cond, msg) do { if (cond) { passes++; } else { fails++; std::printf("  FAIL: %s  (%s)\n", msg, #cond); } } while (0)

static EventLog *ev() {
    static EventLog e;
    static bool opened = false;
    if (!opened) { e.Open(99, "/tmp"); opened = true; }
    return &e;
}

// Node with `npeers` fake peers (never contacted), log terms given (index 0 = dummy).
static std::unique_ptr<RaftNode> MakeNode(int npeers, std::vector<int> terms, int cur_term) {
    std::vector<PeerInfo> ps;
    for (int i = 0; i < npeers; i++) ps.push_back(PeerInfo{i + 1, "127.0.0.1", 1});
    auto n = std::make_unique<RaftNode>(0, ps, ev());
    n->log.clear();
    for (size_t i = 0; i < terms.size(); i++) n->log.push_back(LogEntry{terms[i], "c" + std::to_string(i) + "t" + std::to_string(terms[i])});
    n->current_term = cur_term;
    return n;
}

static AppendEntriesArgs AE(int term, int prev, int prev_term, std::vector<int> entry_terms, int leader_commit) {
    AppendEntriesArgs a;
    a.term = term; a.leader_id = 9; a.prev_log_index = prev; a.prev_log_term = prev_term; a.leader_commit = leader_commit;
    for (size_t j = 0; j < entry_terms.size(); j++)
        a.entries.push_back(LogEntry{entry_terms[j], "new" + std::to_string(prev + 1 + j) + "t" + std::to_string(entry_terms[j])});
    return a;
}

static std::vector<int> Terms(RaftNode &n) {
    std::vector<int> t;
    for (auto &e : n.log) t.push_back(e.term);
    return t;
}

int main() {
    std::puts("F1 conflict -> truncate + append");
    {
        auto n = MakeNode(2, {0, 1, 1, 2, 2}, 3);
        auto r = n->HandleAppendEntries(AE(3, 2, 1, {3, 3}, 0));
        CHECK(r.success, "success");
        CHECK((Terms(*n) == std::vector<int>{0, 1, 1, 3, 3}), "log terms 0,1,1,3,3");
        CHECK(n->log[3].command == "new3t3", "slot 3 overwritten with leader cmd");
        CHECK(r.match_index == 4, "match 4");
        CHECK(r.term == 3, "reply term 3");
    }
    std::puts("F2 stale shorter RPC must not delete entries");
    {
        auto n = MakeNode(2, {0, 1, 1, 3, 3}, 3);
        auto r = n->HandleAppendEntries(AE(3, 2, 1, {3}, 0));
        CHECK(r.success, "success");
        CHECK(n->LastLogIndex() == 4, "entry 4 kept");
        CHECK(r.match_index == 3, "match 3 (only what this RPC verified)");
    }
    std::puts("F3 prev beyond my log -> fail, timer still reset");
    {
        auto n = MakeNode(2, {0, 1, 1}, 3);
        n->election_deadline = RaftNode::Clock::now() - std::chrono::seconds(10);
        auto before = n->election_deadline;
        auto r = n->HandleAppendEntries(AE(3, 5, 1, {}, 0));
        CHECK(!r.success, "fail");
        CHECK(r.term == 3, "reply term filled");
        CHECK(r.match_index == 2, "hint = my last index (2)");
        CHECK(n->election_deadline > before, "election timer reset on mismatch");
        CHECK(n->leader_id == 9, "leader recognized");
        CHECK(n->LastLogIndex() == 2, "log unchanged");
    }
    std::puts("F4 prev term mismatch -> fail, log unchanged");
    {
        auto n = MakeNode(2, {0, 1, 1, 2}, 3);
        auto r = n->HandleAppendEntries(AE(3, 3, 3, {3}, 0));
        CHECK(!r.success, "fail");
        CHECK((Terms(*n) == std::vector<int>{0, 1, 1, 2}), "log unchanged");
    }
    std::puts("F5 commit never decreases (stale leader_commit)");
    {
        auto n = MakeNode(2, {0, 1, 1, 1, 1, 1, 1}, 1);
        n->commit_index = 5;
        auto r = n->HandleAppendEntries(AE(1, 3, 1, {}, 3));
        CHECK(r.success, "success");
        CHECK(n->commit_index == 5, "commit stays 5");
    }
    std::puts("F6 commit capped by last_new (unverified tail)");
    {
        auto n = MakeNode(2, {0, 1, 1, 1, 2, 2}, 3);   // 4,5 are junk from old term-2 leader
        auto r = n->HandleAppendEntries(AE(3, 2, 1, {1}, 5));
        CHECK(r.success, "success");
        CHECK(n->commit_index == 3, "commit = min(5, 3) = 3");
    }
    std::puts("F7 stale-term AE rejected");
    {
        auto n = MakeNode(2, {0, 1, 1}, 3);
        auto r = n->HandleAppendEntries(AE(2, 2, 1, {2}, 2));
        CHECK(!r.success, "fail");
        CHECK(r.term == 3, "reply term 3");
        CHECK(n->LastLogIndex() == 2 && n->commit_index == 0, "nothing changed");
    }
    std::puts("F8 empty log, prev=0 heartbeat and first entries");
    {
        auto n = MakeNode(2, {0}, 1);
        auto r = n->HandleAppendEntries(AE(1, 0, 0, {}, 0));
        CHECK(r.success && r.match_index == 0, "heartbeat ok, match 0");
        r = n->HandleAppendEntries(AE(1, 0, 0, {1, 1, 1}, 2));
        CHECK(r.success && n->LastLogIndex() == 3 && r.match_index == 3, "3 entries appended");
        CHECK(n->commit_index == 2, "commit 2");
    }
    std::puts("F9 entries partly already present, conflict in the middle");
    {
        auto n = MakeNode(2, {0, 1, 1, 2, 2, 2}, 3);
        auto r = n->HandleAppendEntries(AE(3, 1, 1, {1, 3, 3}, 0));
        CHECK(r.success, "success");
        CHECK((Terms(*n) == std::vector<int>{0, 1, 1, 3, 3}), "log 0,1,1,3,3 (old 5 removed)");
        CHECK(n->log[2].command == "c2t1", "matching slot 2 not rewritten");
    }
    std::puts("F10 higher term AE turns candidate/leader into follower");
    {
        auto n = MakeNode(2, {0, 1}, 2);
        n->role = CANDIDATE; n->voted_for = 0;
        auto r = n->HandleAppendEntries(AE(4, 1, 1, {}, 0));
        CHECK(r.success && n->role == FOLLOWER && n->current_term == 4 && r.term == 4, "follower at term 4");
    }

    std::puts("L1 AdvanceCommitIndex picks largest majority N (5 nodes)");
    {
        auto n = MakeNode(4, {0, 1, 1, 3, 3, 3, 3, 3}, 3);
        n->role = LEADER; n->commit_index = 2;
        n->match_index = {7, 5, 5, 2};
        n->AdvanceCommitIndex();
        CHECK(n->commit_index == 5, "commit 5");
    }
    std::puts("L2 Figure 8: old-term entry on majority is NOT committed by counting");
    {
        auto n = MakeNode(2, {0, 1, 2, 2}, 3);
        n->role = LEADER;
        n->match_index = {3, 3};
        n->AdvanceCommitIndex();
        CHECK(n->commit_index == 0, "commit stays 0");
        n->log.push_back(LogEntry{3, "x"});
        n->match_index = {4, 0};
        n->AdvanceCommitIndex();
        CHECK(n->commit_index == 4, "current-term entry 4 commits, 1..3 come along");
    }
    std::puts("L3 single-node cluster commits alone");
    {
        auto n = MakeNode(0, {0, 3, 3}, 3);
        n->role = LEADER;
        n->AdvanceCommitIndex();
        CHECK(n->commit_index == 2, "commit 2");
    }
    std::puts("L4 commit never moves backwards on leader");
    {
        auto n = MakeNode(2, {0, 3, 3, 3}, 3);
        n->role = LEADER; n->commit_index = 3;
        n->match_index = {1, 0};
        n->AdvanceCommitIndex();
        CHECK(n->commit_index == 3, "commit stays 3");
    }

    std::puts("W1 WaitApplied: already applied, same term -> true");
    {
        auto n = MakeNode(2, {0, 1, 3, 3}, 3);
        n->commit_index = 3; n->last_applied = 3;
        std::string res = "x";
        CHECK(n->WaitApplied(3, 3, 100, res) && res.empty(), "true, result empty");
    }
    std::puts("W2 WaitApplied: slot overwritten by another term -> false");
    {
        auto n = MakeNode(2, {0, 1, 4}, 4);   // Propose had returned (2, 3); slot 2 is now term 4
        n->commit_index = 2; n->last_applied = 2;
        std::string res;
        CHECK(!n->WaitApplied(2, 3, 100, res), "false");
    }
    std::puts("W3 WaitApplied: never applied -> false after timeout");
    {
        auto n = MakeNode(2, {0, 3, 3}, 3);
        std::string res;
        auto t0 = std::chrono::steady_clock::now();
        bool ok = n->WaitApplied(2, 3, 200, res);
        long ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        CHECK(!ok, "false");
        CHECK(ms >= 190 && ms < 1000, "returned after ~200 ms");
    }
    std::puts("W4 WaitApplied: woken by notify when applier catches up");
    {
        auto n = MakeNode(2, {0, 3, 3}, 3);
        std::thread t([&] {
            std::this_thread::sleep_for(std::chrono::milliseconds(100));
            std::lock_guard<std::mutex> lk(n->mu);
            n->commit_index = 2; n->last_applied = 2;
            n->apply_cv.notify_all();
        });
        std::string res;
        auto t0 = std::chrono::steady_clock::now();
        bool ok = n->WaitApplied(2, 3, 2000, res);
        long ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
        t.join();
        CHECK(ok, "true");
        CHECK(ms < 1000, "woke well before the 2000 ms timeout");
    }

    auto RV = [](int term, int cand, int last_idx, int last_term) {
        RequestVoteArgs a;
        a.term = term; a.candidate_id = cand; a.last_log_index = last_idx; a.last_log_term = last_term;
        return a;
    };
    std::puts("V1 stale-term RequestVote rejected");
    {
        auto n = MakeNode(2, {0, 1}, 3);
        auto r = n->HandleRequestVote(RV(2, 1, 5, 2));
        CHECK(!r.vote_granted && r.term == 3 && n->voted_for == -1, "rejected, reply term 3");
    }
    std::puts("V2 higher term: step down, adopt term, grant if log ok");
    {
        auto n = MakeNode(2, {0, 1}, 3);
        n->role = LEADER; n->voted_for = 0;
        auto r = n->HandleRequestVote(RV(5, 2, 1, 1));
        CHECK(n->role == FOLLOWER && n->current_term == 5, "follower at term 5");
        CHECK(r.vote_granted && n->voted_for == 2 && r.term == 5, "vote granted to 2");
    }
    std::puts("V3 one vote per term (same candidate may ask again)");
    {
        auto n = MakeNode(2, {0, 1}, 4);
        CHECK(n->HandleRequestVote(RV(4, 1, 1, 1)).vote_granted, "first vote to 1");
        CHECK(!n->HandleRequestVote(RV(4, 2, 1, 1)).vote_granted, "second candidate in same term refused");
        CHECK(n->HandleRequestVote(RV(4, 1, 1, 1)).vote_granted, "repeat request from 1 granted again");
        CHECK(n->HandleRequestVote(RV(5, 2, 1, 1)).vote_granted, "new term: may vote for 2");
    }
    std::puts("V4 up-to-date check (last TERM first, then INDEX)");
    {
        auto mk = [&] { return MakeNode(2, {0, 1, 2, 2}, 2); };   // my last: index 3, term 2
        CHECK(!mk()->HandleRequestVote(RV(3, 1, 9, 1)).vote_granted, "older last term, longer log -> refuse");
        CHECK(!mk()->HandleRequestVote(RV(3, 1, 2, 2)).vote_granted, "same last term, shorter -> refuse");
        CHECK(mk()->HandleRequestVote(RV(3, 1, 3, 2)).vote_granted, "same last term, same length -> grant");
        CHECK(mk()->HandleRequestVote(RV(3, 1, 1, 3)).vote_granted, "newer last term, shorter log -> grant");
    }
    std::puts("V5 granting resets the election timer; refusing does not");
    {
        auto n = MakeNode(2, {0, 1}, 2);
        auto old = RaftNode::Clock::now() - std::chrono::seconds(10);
        n->election_deadline = old;
        n->HandleRequestVote(RV(2, 1, 0, 0));   // log not up to date -> refused
        CHECK(n->election_deadline == old, "refused: timer untouched");
        n->HandleRequestVote(RV(2, 1, 1, 1));
        CHECK(n->election_deadline > old, "granted: timer reset");
    }

    std::puts("V6 a deposed leader restarts its election timer (bug found by E3)");
    {
        auto n = MakeNode(2, {0, 1}, 2);
        n->role = LEADER;
        auto old = RaftNode::Clock::now() - std::chrono::seconds(10);
        n->election_deadline = old;   // leaders never look at it, so it is long expired
        {
            std::lock_guard<std::mutex> lk(n->mu);
            n->BecomeFollower(3);      // what the AppendEntries reply handler does on a higher term
        }
        CHECK(n->role == FOLLOWER && n->current_term == 3, "follower at term 3");
        CHECK(n->election_deadline > RaftNode::Clock::now(), "deadline in the future, no instant election");
    }

    std::puts("S1 StateMachine: PUT / GET / errors");
    {
        StateMachine sm;
        CHECK(sm.Apply("GET a") == "", "missing key -> empty");
        CHECK(sm.Apply("PUT a 1") == "OK" && sm.Apply("GET a") == "1", "put then get");
        CHECK(sm.Apply("PUT a 2") == "OK" && sm.Apply("GET a") == "2", "overwrite");
        CHECK(sm.Apply("PUT b") == "ERR", "PUT without value -> ERR");
        CHECK(sm.Apply("DEL a") == "ERR" && sm.Apply("") == "ERR" && sm.Apply("GET") == "ERR", "unknown / empty -> ERR");
        CHECK(sm.Apply("GET a") == "2", "errors do not change state");
    }

    // ---- Layer 2: job state machine (spec in StateMachine.h) ----
    auto J = [](StateMachine &sm, int id) { return sm.Jobs().count(id) ? sm.Jobs().at(id) : Job{}; };
    std::puts("J1 SUBMIT: new, duplicate, malformed");
    {
        StateMachine sm;
        CHECK(sm.Apply("SUBMIT 1 500") == "OK", "submit 1");
        CHECK(sm.Apply("SUBMIT 1 900") == "EXISTS" && J(sm, 1).work_ms == 500, "resubmit keeps the original");
        CHECK(sm.Apply("SUBMIT 2") == "ERR" && sm.Apply("SUBMIT x 5") == "ERR", "malformed -> ERR");
        CHECK(sm.Apply("STATS") == "pending=1 leased=0 done=0 dup=0", "stats");
    }
    std::puts("J2 LEASE: lowest-id PENDING job, lease = now + LEASE_MS");
    {
        StateMachine sm;
        sm.Apply("SUBMIT 3 30"); sm.Apply("SUBMIT 1 10"); sm.Apply("SUBMIT 2 20");
        CHECK(sm.Apply("LEASE w1 1000") == "1 10", "w1 gets job 1");
        CHECK(J(sm, 1).state == JOB_LEASED && J(sm, 1).worker == "w1" && J(sm, 1).lease_until == 4000, "job 1 leased to w1 until 4000");
        CHECK(sm.Apply("LEASE w2 1000") == "2 20", "w2 gets job 2");
        CHECK(sm.Apply("STATS") == "pending=1 leased=2 done=0 dup=0", "stats");
    }
    std::puts("J3 LEASE is idempotent per worker (a retried LEASE does not grab a 2nd job)");
    {
        StateMachine sm;
        sm.Apply("SUBMIT 1 10"); sm.Apply("SUBMIT 2 20");
        sm.Apply("LEASE w1 1000");
        CHECK(sm.Apply("LEASE w1 1500") == "1 10", "same job again");
        CHECK(J(sm, 1).lease_until == 4500 && J(sm, 2).state == JOB_PENDING, "renewed, job 2 untouched");
    }
    std::puts("J4 LEASE with nothing pending -> NONE");
    {
        StateMachine sm;
        CHECK(sm.Apply("LEASE w1 1000") == "NONE", "empty table");
        sm.Apply("SUBMIT 1 10"); sm.Apply("LEASE w1 1000");
        CHECK(sm.Apply("LEASE w2 1000") == "NONE", "only job is leased");
    }
    std::puts("J5 HEARTBEAT: only the holder extends the lease");
    {
        StateMachine sm;
        sm.Apply("SUBMIT 1 10"); sm.Apply("LEASE w1 1000");
        CHECK(sm.Apply("HEARTBEAT w1 1 2000") == "OK" && J(sm, 1).lease_until == 5000, "holder extends to 5000");
        CHECK(sm.Apply("HEARTBEAT w2 1 2500") == "LOST" && J(sm, 1).lease_until == 5000, "other worker: LOST, no change");
        CHECK(sm.Apply("HEARTBEAT w1 9 2500") == "LOST", "unknown job: LOST");
    }
    std::puts("J6 EXPIRE: lease_until <= now goes back to PENDING");
    {
        StateMachine sm;
        sm.Apply("SUBMIT 1 10"); sm.Apply("SUBMIT 2 20"); sm.Apply("SUBMIT 3 30");
        sm.Apply("LEASE w1 1000");   // job 1 until 4000
        sm.Apply("LEASE w2 2000");   // job 2 until 5000
        sm.Apply("LEASE w3 1000"); sm.Apply("COMPLETE w3 3 r3");   // job 3 DONE
        CHECK(sm.Apply("EXPIRE 3999") == "0", "nothing expired yet");
        CHECK(sm.Apply("EXPIRE 4000") == "1", "job 1 expires at exactly 4000");
        CHECK(J(sm, 1).state == JOB_PENDING && J(sm, 2).state == JOB_LEASED && J(sm, 3).state == JOB_DONE, "only job 1 back to PENDING");
        CHECK(sm.Apply("HEARTBEAT w1 1 4100") == "LOST", "expired holder can no longer heartbeat");
    }
    std::puts("J7 COMPLETE: holder -> DONE once; again -> DUP, result unchanged");
    {
        StateMachine sm;
        sm.Apply("SUBMIT 1 10"); sm.Apply("LEASE w1 1000");
        CHECK(sm.Apply("COMPLETE w1 1 first") == "OK", "first complete");
        CHECK(J(sm, 1).state == JOB_DONE && J(sm, 1).result == "first" && J(sm, 1).worker == "w1", "DONE with result");
        CHECK(sm.Apply("COMPLETE w1 1 second") == "DUP" && J(sm, 1).result == "first", "retry: DUP, result kept");
        CHECK(sm.Apply("STATS") == "pending=0 leased=0 done=1 dup=1", "stats counts the duplicate");
    }
    std::puts("J8 exactly-once with a late worker (lease expired, job given to another worker)");
    {
        StateMachine sm;
        sm.Apply("SUBMIT 1 10");
        sm.Apply("LEASE w1 1000");          // w1 holds job 1 until 4000, then stalls
        sm.Apply("EXPIRE 4000");            // back to PENDING
        CHECK(sm.Apply("LEASE w2 4100") == "1 10", "w2 gets job 1");
        CHECK(sm.Apply("COMPLETE w1 1 old") == "LOST", "late w1 while w2 holds it: LOST");
        CHECK(sm.Apply("COMPLETE w2 1 new") == "OK", "w2 completes");
        CHECK(sm.Apply("COMPLETE w1 1 old") == "DUP" && J(sm, 1).result == "new", "late w1 after DONE: DUP, result stays new");
        CHECK(sm.Apply("STATS") == "pending=0 leased=0 done=1 dup=1", "1 done, 1 duplicate");
    }
    std::puts("J9 malformed job commands -> ERR, no change");
    {
        StateMachine sm;
        sm.Apply("SUBMIT 1 10");
        CHECK(sm.Apply("LEASE w1") == "ERR" && sm.Apply("EXPIRE") == "ERR" &&
              sm.Apply("HEARTBEAT w1 x 5") == "ERR" && sm.Apply("COMPLETE w1") == "ERR", "missing/bad fields");
        CHECK(sm.Apply("STATS") == "pending=1 leased=0 done=0 dup=0", "state unchanged");
    }

    // ---- S1: persistence ----
    const std::string dir = "/tmp/raftq_unit_" + std::to_string(getpid());
    std::system(("rm -rf " + dir + " && mkdir -p " + dir).c_str());
    auto terms_of = [](const std::vector<LogEntry> &l) { std::vector<int> t; for (auto &e : l) t.push_back(e.term); return t; };
    std::puts("P1 empty dir: term 0, no vote, only the dummy entry");
    {
        Storage s; int term, vote; std::vector<LogEntry> l;
        CHECK(s.Open(dir, 1, term, vote, l), "open");
        CHECK(term == 0 && vote == -1 && l.size() == 1, "fresh state");
    }
    std::puts("P2 meta and log survive a reopen");
    {
        { Storage s; int t, v; std::vector<LogEntry> l; s.Open(dir, 2, t, v, l);
          s.SaveMeta(7, 3);
          l.push_back(LogEntry{1, "PUT a 1"}); l.push_back(LogEntry{2, "GET a b c"}); l.push_back(LogEntry{2, ""});
          s.Append(l, 1); s.Sync(); }
        Storage s; int t, v; std::vector<LogEntry> l; s.Open(dir, 2, t, v, l);
        CHECK(t == 7 && v == 3, "term 7, voted for 3");
        CHECK((terms_of(l) == std::vector<int>{0, 1, 2, 2}), "log terms 0,1,2,2");
        CHECK(l[2].command == "GET a b c" && l[3].command == "", "commands with spaces / empty kept");
    }
    std::puts("P3 truncate then append (conflict repair) survives a reopen");
    {
        { Storage s; int t, v; std::vector<LogEntry> l; s.Open(dir, 2, t, v, l);   // 0,1,2,2
          l.resize(2); s.TruncateAfter(1);
          l.push_back(LogEntry{5, "x"}); s.Append(l, 2); s.Sync(); }
        Storage s; int t, v; std::vector<LogEntry> l; s.Open(dir, 2, t, v, l);
        CHECK((terms_of(l) == std::vector<int>{0, 1, 5}) && l[2].command == "x", "log 0,1,5");
    }
    std::puts("P4 a torn last record (crash mid-write) is dropped");
    {
        { std::ofstream f(dir + "/raft_2.log", std::ios::app); f << "6 100 only-part-of-it"; }
        Storage s; int t, v; std::vector<LogEntry> l; s.Open(dir, 2, t, v, l);
        CHECK((terms_of(l) == std::vector<int>{0, 1, 5}), "torn record ignored");
        l.push_back(LogEntry{6, "y"}); s.Append(l, 3); s.Sync();
        Storage s2; std::vector<LogEntry> l2; s2.Open(dir, 2, t, v, l2);
        CHECK((terms_of(l2) == std::vector<int>{0, 1, 5, 6}) && l2[3].command == "y", "next append lands cleanly");
    }
    std::puts("P5 RaftNode persists votes and AppendEntries; a new node recovers them");
    {
        {
            Storage s;
            auto n = MakeNode(2, {0}, 0);
            n->log.assign(1, LogEntry{});
            CHECK(n->UseStorage(&s, dir), "attach storage (id 0)");
            CHECK(n->HandleRequestVote(RV(4, 2, 0, 0)).vote_granted, "vote for 2 in term 4");
            n->HandleAppendEntries(AE(4, 0, 0, {1, 1, 2}, 0));
            n->HandleAppendEntries(AE(4, 1, 1, {3, 4}, 0));   // conflict at 2 -> 0,1,3,4
        }
        Storage s; auto n2 = MakeNode(2, {0}, 0);
        CHECK(n2->UseStorage(&s, dir), "reopen");
        CHECK(n2->current_term == 4 && n2->voted_for == 2, "term 4, vote for 2 remembered");
        CHECK((terms_of(n2->log) == std::vector<int>{0, 1, 3, 4}), "repaired log remembered");
        CHECK(!n2->HandleRequestVote(RV(4, 1, 9, 9)).vote_granted, "no second vote in term 4 after restart");
    }
    // A power loss keeps only what was fsynced (a kill -9 keeps the page cache, so the
    // cluster tests cannot show this). Model it: cut the log file back to SyncedSize().
    auto power_loss = [&](const std::string &d, int node_id, off_t synced) {
        std::system(("truncate -s " + std::to_string(synced) + " " + d + "/raft_" + std::to_string(node_id) + ".log").c_str());
    };
    std::puts("P6 model: a power loss drops entries written but not fsynced");
    {
        off_t synced;
        { Storage s; int t, v; std::vector<LogEntry> l; s.Open(dir, 5, t, v, l);
          l.push_back(LogEntry{1, "a"}); s.Append(l, 1); s.Sync();
          l.push_back(LogEntry{1, "b"}); s.Append(l, 2);          // written, not fsynced
          CHECK(s.Dirty(), "unsynced data pending");
          synced = s.SyncedSize(); }
        power_loss(dir, 5, synced);
        Storage s; int t, v; std::vector<LogEntry> l; s.Open(dir, 5, t, v, l);
        CHECK(l.size() == 2 && l[1].command == "a", "only the fsynced entry survives");
    }
    std::puts("P7 every AppendEntries reply comes after fsync: a power loss right after it loses nothing");
    {
        const std::string d7 = dir + "_p7";
        std::system(("rm -rf " + d7 + " && mkdir -p " + d7).c_str());
        off_t synced;
        {
            Storage s; auto n = MakeNode(2, {0}, 0);
            n->log.assign(1, LogEntry{});
            CHECK(n->UseStorage(&s, d7), "fresh storage");
            auto r = n->HandleAppendEntries(AE(1, 0, 0, {1, 1, 1}, 0));
            CHECK(r.success && r.match_index == 3, "acknowledged entries 1..3");
            CHECK(!s.Dirty(), "nothing left unsynced when the reply is returned");
            synced = s.SyncedSize();
        }
        power_loss(d7, 0, synced);
        Storage s; auto n2 = MakeNode(2, {0}, 0);
        n2->UseStorage(&s, d7);
        CHECK(n2->LastLogIndex() == 3, "all 3 acknowledged entries survive the power loss");
        std::system(("rm -rf " + d7).c_str());
    }
    std::system(("rm -rf " + dir).c_str());

    std::printf("\n%d passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}
