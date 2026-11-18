#include "PeerClient.h"

#include <utility>

#include "Wire.h"

PeerClient::PeerClient(int id, const std::string &ip_, int port_)
    : peer_id(id), ip(ip_), port(port_) {}

bool PeerClient::EnsureConnected() {
    if (sock.IsValid()) return true;
    Socket fresh;
    if (!fresh.Connect(ip, port)) return false;
    sock = std::move(fresh);
    return true;
}

bool PeerClient::Call(int req_type, const std::string &req,
                      int &reply_type, std::string &reply) {
    std::lock_guard<std::mutex> lock(mu);
    if (!EnsureConnected()) return false;
    if (!SendFrame(sock, req_type, req) || !RecvFrame(sock, reply_type, reply)) {
        sock.Close();   // force a reconnect on the next call
        return false;
    }
    return true;
}
