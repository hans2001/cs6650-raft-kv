// Control tool for monitoring / the demo.
//   ./ctl <ip> <port> status | propose "<cmd>" | dumplog | block <id>... | unblock
// Prints one line: node role term leader last_log_index commit_index

#include <cstdlib>
#include <iostream>
#include <string>

#include "RaftMessages.h"
#include "RaftNode.h"   // RoleName
#include "Socket.h"
#include "Wire.h"

int main(int argc, char *argv[]) {
    if (argc < 4) {
        std::cerr << "Usage: " << argv[0] << " <ip> <port> status | propose <cmd> | dumplog | block <id>... | unblock" << std::endl;
        return 1;
    }
    Socket sock;
    if (!sock.Connect(argv[1], atoi(argv[2]))) {
        std::cout << argv[1] << ":" << argv[2] << " DOWN" << std::endl;
        return 2;
    }
    int type;
    std::string buf;
    std::string cmd = argv[3];
    if (cmd == "status") {
        if (!SendFrame(sock, MSG_STATUS, "") || !RecvFrame(sock, type, buf) || type != MSG_STATUS_REPLY) {
            std::cout << argv[1] << ":" << argv[2] << " NO_REPLY" << std::endl;
            return 2;
        }
        StatusReply s;
        s.Unmarshal(buf);
        std::cout << "node=" << s.node_id << " role=" << RoleName(s.role) << " term=" << s.term
                << " leader=" << s.leader_id << " last_index=" << s.last_log_index
                << " commit=" << s.commit_index << std::endl;
    } else if (cmd == "propose" && argc == 5) {
        if (!SendFrame(sock, MSG_PROPOSE, argv[4]) || !RecvFrame(sock, type, buf) || type != MSG_PROPOSE_REPLY) {
            std::cout << argv[1] << ":" << argv[2] << " NO_REPLY" << std::endl;
            return 2;
        }
        ProposeReply r; 
        r.Unmarshal(buf);
        if (r.ok) std::cout << "ok index=" << r.index << " term=" << r.term << std::endl;
        else std::cout << "not_leader leader=" << r.leader_id << std::endl;
    } else if (cmd == "dumplog") {
        if (!SendFrame(sock, MSG_DUMP_LOG, "") || !RecvFrame(sock, type, buf) || type != MSG_DUMP_LOG_REPLY) {
            std::cout << argv[1] << ":" << argv[2] << " NO_REPLY" << std::endl;
            return 2;
        }
        DumpLogReply d;
        d.Unmarshal(buf);
        std::cout << "commit=" << d.commit_index << " hash=" << d.hash << std::endl;
    } else if (cmd == "block" || cmd == "unblock") {
        // block <id> [<id>...]: this node stops talking to those peers (replaces the set).
        BlockArgs b;
        for (int i = 4; i < argc; i++) b.peer_ids.push_back(atoi(argv[i]));
        int msg = (cmd == "block") ? MSG_BLOCK : MSG_UNBLOCK;
        if (!SendFrame(sock, msg, b.Marshal()) || !RecvFrame(sock, type, buf) || type != MSG_CONTROL_ACK) {
            std::cout << argv[1] << ":" << argv[2] << " NO_REPLY" << std::endl;
            return 2;
        }
        std::cout << "ok" << std::endl;
    } else {
        std::cerr << "Usage: " << argv[0]
                  << " <ip> <port> status | propose '<cmd>' | dumplog | block <id>... | unblock" << std::endl;
        return 1;
    }
    return 0;
}
