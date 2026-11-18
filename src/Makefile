# make          -> builds ./server and ./ctl
# make debug    -> same, with -g -O0 -fsanitize=address,undefined (use while developing)
# make clean

CXX      := g++
CXXFLAGS := -Wall -Wextra -std=c++17 -O2 -MMD -MP
LDFLAGS  := -pthread

COMMON := Socket.o Wire.o RaftMessages.o PeerClient.o EventLog.o RaftNode.o

all: server ctl

debug: CXXFLAGS := -Wall -Wextra -std=c++17 -g -O0 -fsanitize=address,undefined -MMD -MP
debug: LDFLAGS  += -fsanitize=address,undefined
debug: clean all

server: ServerMain.o $(COMMON)
	$(CXX) $(LDFLAGS) -o $@ $^

ctl: CtlMain.o $(COMMON)
	$(CXX) $(LDFLAGS) -o $@ $^

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

clean:
	rm -f *.o *.d server ctl

-include $(wildcard *.d)

.PHONY: all debug clean
