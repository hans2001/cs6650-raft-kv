#ifndef WIRE_H
#define WIRE_H

#include <cstdint>
#include <string>

#include "Socket.h"

void PutInt(std::string &buf, int value);
int GetInt(const std::string &buf, size_t &offset);
void PutString(std::string &buf, const std::string &s);
std::string GetString(const std::string &buf, size_t &offset);

/// Frame = [type:int][length:int][payload]; one request or one reply.
bool SendFrame(Socket &sock, int type, const std::string &payload);
bool RecvFrame(Socket &sock, int &type, std::string &payload);

const int MAX_FRAME_BYTES = 16 * 1024 * 1024;

#endif
