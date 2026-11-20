// Usage (same peer format as PA3):
//   ./server <port> <node id> <# peers> (repeat <peer id> <peer ip> <peer port>) [log dir]
// Example, node 0 of a 3-node local cluster:
//   ./server 12000 0 2  1 127.0.0.1 12001  2 127.0.0.1 12002  logs

#include <cstdlib>
#include <iostream>
#include <thread>
#include <utility>
#include <vector>

#include "EventLog.h"
#include "RaftMessages.h"
#include "RaftNode.h"
#include "Socket.h"
#include "StateMachine.h"
#include "Wire.h"

static void PrintUsage(const char *prog) {
    std::cerr << "Usage: " << prog
              << " <port> <node id> <# peers> (repeat <peer id> <peer ip> <peer port>) [log dir]"
              << std::endl;
}

// One thread per incoming connection (like PA3's EngineerThread). A peer keeps
// its connection open and sends many frames; we answer each one in order.
static void ConnectionThread(Socket conn, RaftNode *node) {
    int type;
    std::string payload;
    while (RecvFrame(conn, type, payload)) {
        bool ok = true;
        switch (type) {
            case MSG_REQUEST_VOTE: {
                RequestVoteArgs args;
                args.Unmarshal(payload);
                if (node->IsBlocked(args.candidate_id)) { ok = false; break; }   // partition: drop + close
                ok = SendFrame(conn, MSG_REQUEST_VOTE_REPLY, node->HandleRequestVote(args).Marshal());
                break;
            }
            case MSG_APPEND_ENTRIES: {
                AppendEntriesArgs args;
                args.Unmarshal(payload);
                if (node->IsBlocked(args.leader_id)) { ok = false; break; }      // partition: drop + close
                ok = SendFrame(conn, MSG_APPEND_ENTRIES_REPLY, node->HandleAppendEntries(args).Marshal());
                break;
            }
            case MSG_BLOCK: {
                BlockArgs args;
                args.Unmarshal(payload);
                node->SetBlocked(args.peer_ids);
                ok = SendFrame(conn, MSG_CONTROL_ACK, "");
                break;
            }
            case MSG_UNBLOCK: {
                node->SetBlocked({});
                ok = SendFrame(conn, MSG_CONTROL_ACK, "");
                break;
            }
            case MSG_STATUS: {
                ok = SendFrame(conn, MSG_STATUS_REPLY, node->GetStatus().Marshal());
                break;
            }
            case MSG_PROPOSE: {
                ProposeReply reply;
                reply.ok = node->Propose(payload, reply.index, reply.term);
                if (!reply.ok) { 
                    reply.leader_id = node->GetStatus().leader_id;
                }
                ok = SendFrame(conn, MSG_PROPOSE_REPLY, reply.Marshal());
                break;
            }
            case MSG_DUMP_LOG: {
                ok = SendFrame(conn, MSG_DUMP_LOG_REPLY, node->DumpLog().Marshal());
                break;
            }
            case MSG_CLIENT_REQUEST: {
                // Blocks this connection thread up to ~2 s (WaitApplied); other
                // connections have their own threads, so Raft RPCs are not delayed.
                ok = SendFrame(conn, MSG_CLIENT_REPLY, node->HandleClientRequest(payload).Marshal());
                break;
            }
            default:
                std::cerr << "unknown message type " << type << ", closing connection" << std::endl;
                ok = false;
        }
        if (!ok) break;
    }
}

int main(int argc, char *argv[]) {
    if (argc < 4) {
        PrintUsage(argv[0]);
        return 1;
    }
    int port = atoi(argv[1]);
    int node_id = atoi(argv[2]);
    int num_peers = atoi(argv[3]);

    if (port < 10000 || port > 65535) {
        std::cerr << "ERROR: port must be between 10000 and 65535" << std::endl;
        return 1;
    }
    int expected = 4 + 3 * num_peers;
    if (num_peers < 0 || (argc != expected && argc != expected + 1)) {
        PrintUsage(argv[0]);
        return 1;
    }

    std::vector<PeerInfo> peers;
    for (int i = 0; i < num_peers; i++) {
        int base = 4 + 3 * i;
        peers.push_back(PeerInfo{atoi(argv[base]), argv[base + 1], atoi(argv[base + 2])});
    }
    std::string log_dir = (argc == expected + 1) ? argv[expected] : ".";

    EventLog events;
    events.Open(node_id, log_dir);

    Socket listener;
    if (!listener.Listen(port)) {
        std::cerr << "ERROR: cannot listen on port " << port << std::endl;
        return 1;
    }

    StateMachine sm;
    RaftNode node(node_id, peers, &events);
    node.SetStateMachine(&sm);
    node.Start();

    while (true) {
        Socket conn = listener.Accept();
        if (!conn.IsValid()) continue;
        std::thread(ConnectionThread, std::move(conn), &node).detach();
    }
}
