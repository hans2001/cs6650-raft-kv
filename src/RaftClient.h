#ifndef RAFT_CLIENT_H
#define RAFT_CLIENT_H

#include <random>
#include <string>
#include <vector>

#include "RaftNode.h"   // PeerInfo
#include "Socket.h"

// cluster.conf: one node per line, "<id> <ip> <port>"; '#' starts a comment.
// Returns false if the file cannot be read or has no nodes.
bool LoadClusterConf(const std::string &path, std::vector<PeerInfo> &nodes);

// Client library shared by ctl / client / (step 5) workers.
// Do() sends one command and keeps trying until it is applied or time runs out:
//   NOT_LEADER + hint -> go to the hinted node;  NOT_LEADER, no hint -> next node
//   connection error  -> next node;               RETRY -> try again (same node)
// Not thread-safe: use one RaftClient per thread.
//
// Retrying a PUT can apply it twice (first try committed, reply lost). That is
// fine for this project: each PUT writes a fixed value, so it is idempotent
// (SPEC step 3: no client sessions / dedup).
class RaftClient {
public:
    explicit RaftClient(const std::vector<PeerInfo> &nodes, unsigned seed = 0);

    // True = applied; `result` is the state machine's answer.
    bool Do(const std::string &cmd, std::string &result, int total_timeout_ms = 10000);

    // Stats about the LAST Do() call (for E2 checks / history).
    int last_attempts = 0;    // frames sent
    int last_redirects = 0;   // NOT_LEADER replies followed

private:
    std::vector<PeerInfo> nodes;
    int target = 0;           // index into nodes we talk to next
    Socket sock;              // open connection to nodes[target], if valid
    std::mt19937 rng;

    int IndexOfId(int node_id) const;   // -1 if unknown
    void MoveTo(int index);             // close socket, switch target
};

#endif
