# make          -> builds ./server and ./ctl
# make debug    -> same, with -g -O0 -fsanitize=address,undefined (use while developing)
# make clean
# make test     -> builds + runs ../tests/raft_unit_test.cpp with sanitizers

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

TEST_SRCS := RaftNode.cpp PeerClient.cpp Socket.cpp Wire.cpp RaftMessages.cpp EventLog.cpp

# Compiles from sources (not the .o files) so it never mixes debug/release objects.
test:
	$(CXX) -std=c++17 -g -O0 -fsanitize=address,undefined -Wall -I. \
	    ../tests/raft_unit_test.cpp $(TEST_SRCS) -pthread -o raft_unit_test
	./raft_unit_test

clean:
	rm -f *.o *.d server ctl raft_unit_test

-include $(wildcard *.d)

.PHONY: all debug clean test
