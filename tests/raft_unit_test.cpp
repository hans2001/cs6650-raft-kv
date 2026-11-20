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
#include <string>
#include <thread>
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

    std::printf("\n%d passed, %d failed\n", passes, fails);
    return fails ? 1 : 0;
}
