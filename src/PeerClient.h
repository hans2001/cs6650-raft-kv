#ifndef PEER_CLIENT_H
#define PEER_CLIENT_H

#include <mutex>
#include <string>

#include "Socket.h"

// Outgoing connection to ONE peer (replaces PA3 ServerPeerStub).
// Call() = send one request frame, wait for one reply frame.
// If the peer is down, Call() returns false and the next Call() reconnects,
// so a restarted peer is picked up automatically.
// Thread-safe: one call in flight per peer (calls to the same peer queue up).
class PeerClient {
    int peer_id;
    std::string ip;
    int port;
    Socket sock;
    std::mutex mu;

    bool EnsureConnected();   // caller holds mu

public:
    PeerClient(int id, const std::string &ip, int port);

    int Id() const { return peer_id; }

    // Returns false on any network error (peer down, connection reset).
    // Does NOT time out on a slow-but-alive peer; fine for kill -9 tests,
    // revisit for partition tests (E3) if a call ever hangs.
    bool Call(int req_type, const std::string &req,
              int &reply_type, std::string &reply);
};

#endif
