#ifndef PEER_CLIENT_H
#define PEER_CLIENT_H

#include <mutex>
#include <string>

#include "Socket.h"

/// Connection to one peer; reconnects on the next Call() after a failure.
/// One call in flight per peer (calls queue on `mu`).
class PeerClient {
    int peer_id;
    std::string ip;
    int port;
    Socket sock;
    std::mutex mu;

    bool EnsureConnected();

public:
    PeerClient(int id, const std::string &ip, int port);

    int Id() const { return peer_id; }

    /// False on any network error. No timeout on a slow-but-alive peer.
    bool Call(int req_type, const std::string &req,
              int &reply_type, std::string &reply);
};

#endif
