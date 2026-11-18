#include "Wire.h"

#include <arpa/inet.h>
#include <cstring>

void PutInt(std::string &buf, int value) {
    uint32_t net_value = htonl(static_cast<uint32_t>(value));
    buf.append(reinterpret_cast<const char *>(&net_value), sizeof(net_value));
}

int GetInt(const std::string &buf, size_t &offset) {
    uint32_t net_value = 0;
    if (offset + sizeof(net_value) > buf.size()) {
        offset = buf.size();   // truncated message: caller sees zeros
        return 0;
    }
    memcpy(&net_value, buf.data() + offset, sizeof(net_value));
    offset += sizeof(net_value);
    return static_cast<int>(ntohl(net_value));
}

void PutString(std::string &buf, const std::string &s) {
    PutInt(buf, static_cast<int>(s.size()));
    buf.append(s);
}

std::string GetString(const std::string &buf, size_t &offset) {
    int len = GetInt(buf, offset);
    if (len < 0 || offset + static_cast<size_t>(len) > buf.size()) {
        offset = buf.size();
        return "";
    }
    std::string s = buf.substr(offset, len);
    offset += len;
    return s;
}

bool SendFrame(Socket &sock, int type, const std::string &payload) {
    std::string frame;
    frame.reserve(8 + payload.size());
    PutInt(frame, type);
    PutInt(frame, static_cast<int>(payload.size()));
    frame.append(payload);
    return sock.SendAll(frame.data(), static_cast<int>(frame.size()));
}

bool RecvFrame(Socket &sock, int &type, std::string &payload) {
    char header[8];
    if (!sock.RecvAll(header, 8)) return false;
    std::string h(header, 8);
    size_t offset = 0;
    type = GetInt(h, offset);
    int length = GetInt(h, offset);
    if (length < 0 || length > MAX_FRAME_BYTES) return false;
    payload.assign(length, '\0');
    if (length > 0 && !sock.RecvAll(&payload[0], length)) return false;
    return true;
}
