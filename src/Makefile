# make          -> builds ./server, ./ctl, ./client, ./worker, ./jobctl
# make debug    -> same, with -g -O0 -fsanitize=address,undefined (use while developing)
# make clean
# make test     -> builds + runs ../tests/raft_unit_test.cpp with sanitizers
# Sanitizers: address+undefined when the compiler can link both; otherwise (Khoury has no
# libubsan) address only. Override with SAN=..., e.g. make test SAN=address

CXX      := g++
CXXFLAGS := -Wall -Wextra -std=c++17 -O2 -MMD -MP
LDFLAGS  := -pthread
SAN      ?= $(shell echo 'int main(){}' | $(CXX) -x c++ -fsanitize=address,undefined - -o /dev/null 2>/dev/null && echo address,undefined || echo address)

COMMON := Socket.o Wire.o RaftMessages.o PeerClient.o EventLog.o RaftNode.o StateMachine.o Storage.o

all: server ctl client worker jobctl

debug: CXXFLAGS := -Wall -Wextra -std=c++17 -g -O0 -fsanitize=$(SAN) -MMD -MP
debug: LDFLAGS  += -fsanitize=$(SAN)
debug: clean all

server: ServerMain.o $(COMMON)
	$(CXX) $(LDFLAGS) -o $@ $^

ctl: CtlMain.o $(COMMON)
	$(CXX) $(LDFLAGS) -o $@ $^

client: ClientMain.o RaftClient.o $(COMMON)
	$(CXX) $(LDFLAGS) -o $@ $^

worker: WorkerMain.o RaftClient.o $(COMMON)
	$(CXX) $(LDFLAGS) -o $@ $^

jobctl: JobCtlMain.o RaftClient.o $(COMMON)
	$(CXX) $(LDFLAGS) -o $@ $^

%.o: %.cpp
	$(CXX) $(CXXFLAGS) -c $< -o $@

TEST_SRCS := RaftNode.cpp PeerClient.cpp Socket.cpp Wire.cpp RaftMessages.cpp EventLog.cpp StateMachine.cpp Storage.cpp

# Compiles from sources (not the .o files) so it never mixes debug/release objects.
test:
	$(CXX) -std=c++17 -g -O0 -fsanitize=$(SAN) -Wall -I. \
	    ../tests/raft_unit_test.cpp $(TEST_SRCS) -pthread -o raft_unit_test
	./raft_unit_test

clean:
	rm -f *.o *.d server ctl client worker jobctl raft_unit_test

-include $(wildcard *.d)

.PHONY: all debug clean test
