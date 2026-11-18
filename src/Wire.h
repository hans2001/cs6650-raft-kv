#ifndef WIRE_H
#define WIRE_H

#include <cstdint>
#include <string>

#include "Socket.h"

// Byte-level helpers (PutInt/GetInt come from PA3 Message.cpp, now on std::string
// so messages can be variable length, e.g. AppendEntries with N entries).
void PutInt(std::string &buf, int value);
int GetInt(const std::string &buf, size_t &offset);
void PutString(std::string &buf, const std::string &s);    // [len][bytes]
std::string GetString(const std::string &buf, size_t &offset);

// Framing: every message on the wire is [type:int][length:int][payload bytes].
// One frame = one request or one reply. Both sides read the header first,
// then exactly `length` bytes, so message boundaries never get mixed up.
bool SendFrame(Socket &sock, int type, const std::string &payload);
bool RecvFrame(Socket &sock, int &type, std::string &payload);

// Upper bound on one frame, to reject garbage lengths.
const int MAX_FRAME_BYTES = 16 * 1024 * 1024;

#endif
