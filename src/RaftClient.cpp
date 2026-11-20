#include "RaftClient.h"

#include <chrono>
#include <fstream>
#include <sstream>
#include <thread>

#include "RaftMessages.h"
#include "Wire.h"

// A node answers a client request within ~2 s (WaitApplied timeout), so wait a
// bit longer than that before deciding the node is hung.
static const int REQUEST_TIMEOUT_MS = 3000;
// Pause before retrying when there is no known leader (e.g. during an election),
// so we do not spin on the cluster.
static const int BACKOFF_MS = 50;

bool LoadClusterConf(const std::string &path, std::vector<PeerInfo> &nodes) {
    std::ifstream in(path);
    if (!in) return false;
    std::string line;
    while (std::getline(in, line)) {
        size_t hash = line.find('#');
        if (hash != std::string::npos) line = line.substr(0, hash);
        std::istringstream ls(line);
        PeerInfo p;
        if (ls >> p.id >> p.ip >> p.port) nodes.push_back(p);
    }
    return !nodes.empty();
}

RaftClient::RaftClient(const std::vector<PeerInfo> &nodes_, unsigned seed)
    : nodes(nodes_), rng(seed ? seed : std::random_device{}()) {
    // Start at a random node so many clients do not all hit node 0 first.
    target = static_cast<int>(rng() % nodes.size());
}

int RaftClient::IndexOfId(int node_id) const {
    for (size_t i = 0; i < nodes.size(); i++)
        if (nodes[i].id == node_id) return static_cast<int>(i);
    return -1;
}

void RaftClient::MoveTo(int index) {
    sock.Close();
    target = index;
}

bool RaftClient::Do(const std::string &cmd, std::string &result, int total_timeout_ms) {
    using Clock = std::chrono::steady_clock;
    auto deadline = Clock::now() + std::chrono::milliseconds(total_timeout_ms);
    last_attempts = 0;
    last_redirects = 0;

    while (Clock::now() < deadline) {
        int next = (target + 1) % static_cast<int>(nodes.size());

        if (!sock.IsValid()) {
            Socket fresh;
            if (!fresh.Connect(nodes[target].ip, nodes[target].port)) {   // node down
                MoveTo(next);
                std::this_thread::sleep_for(std::chrono::milliseconds(BACKOFF_MS));
                continue;
            }
            fresh.SetTimeout(REQUEST_TIMEOUT_MS);
            sock = std::move(fresh);
        }

        last_attempts++;
        int type;
        std::string buf;
        if (!SendFrame(sock, MSG_CLIENT_REQUEST, cmd) || !RecvFrame(sock, type, buf) ||
            type != MSG_CLIENT_REPLY) {                                   // died / hung
            MoveTo(next);
            continue;
        }
        ClientReply r;
        r.Unmarshal(buf);

        if (r.status == CLIENT_OK) {
            result = r.result;
            return true;
        }
        if (r.status == CLIENT_NOT_LEADER) {
            int hinted = IndexOfId(r.leader_hint);
            if (hinted >= 0 && hinted != target) {
                last_redirects++;
                MoveTo(hinted);                 // go straight to the leader
            } else {
                MoveTo(next);                   // no (useful) hint: election in progress?
                std::this_thread::sleep_for(std::chrono::milliseconds(BACKOFF_MS));
            }
            continue;
        }
        // CLIENT_RETRY: timed out or overwritten. Do NOT retry the same node: a leader
        // cut off in a minority partition still thinks it is leader (it never hears a
        // higher term) and would time out forever. Another node either is the leader
        // or answers NOT_LEADER with a hint to the real one.
        MoveTo(next);
        std::this_thread::sleep_for(std::chrono::milliseconds(BACKOFF_MS));
    }
    return false;
}
