#ifndef RAFT_CLIENT_H
#define RAFT_CLIENT_H

#include <random>
#include <string>
#include <vector>

#include "RaftNode.h"
#include "Socket.h"

/// Reads "<id> <ip> <port>" lines (# = comment). False if no nodes.
bool LoadClusterConf(const std::string &path, std::vector<PeerInfo> &nodes);

/// Client library (one per thread). Do() retries until applied or timeout:
/// NOT_LEADER -> hinted node; RETRY or connection error -> next node.
/// A retried PUT may apply twice; fine because PUT is idempotent.
class RaftClient {
public:
    explicit RaftClient(const std::vector<PeerInfo> &nodes, unsigned seed = 0);

    /// True = applied; `result` is the state machine's answer.
    bool Do(const std::string &cmd, std::string &result, int total_timeout_ms = 10000);

    /// Stats of the last Do() call.
    int last_attempts = 0;
    int last_redirects = 0;

private:
    std::vector<PeerInfo> nodes;
    int target = 0;
    Socket sock;
    std::mt19937 rng;

    int IndexOfId(int node_id) const;
    void MoveTo(int index);
};

#endif
