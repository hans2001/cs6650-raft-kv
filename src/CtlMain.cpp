// Control tool for monitoring / the demo.
//   ./ctl <ip> <port> status
// Prints one line: node role term leader last_log_index commit_index

#include <cstdlib>
#include <iostream>
#include <string>

#include "RaftMessages.h"
#include "RaftNode.h"   // RoleName
#include "Socket.h"
#include "Wire.h"

int main(int argc, char *argv[]) {
    if (argc != 4 || std::string(argv[3]) != "status") {
        std::cerr << "Usage: " << argv[0] << " <ip> <port> status" << std::endl;
        return 1;
    }
    Socket sock;
    if (!sock.Connect(argv[1], atoi(argv[2]))) {
        std::cout << argv[1] << ":" << argv[2] << " DOWN" << std::endl;
        return 2;
    }
    int type;
    std::string buf;
    if (!SendFrame(sock, MSG_STATUS, "") || !RecvFrame(sock, type, buf) || type != MSG_STATUS_REPLY) {
        std::cout << argv[1] << ":" << argv[2] << " NO_REPLY" << std::endl;
        return 2;
    }
    StatusReply s;
    s.Unmarshal(buf);
    std::cout << "node=" << s.node_id << " role=" << RoleName(s.role) << " term=" << s.term
              << " leader=" << s.leader_id << " last_index=" << s.last_log_index
              << " commit=" << s.commit_index << std::endl;
    return 0;
}
