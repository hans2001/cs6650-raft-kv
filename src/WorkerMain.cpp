// ./worker <cluster.conf> <worker_id> <log.jsonl> [max_seconds=60]
// Loop: LEASE -> run the job (sleep work_ms) while heartbeating every 1 s -> COMPLETE.
// One JSON line per finished attempt (flushed at once, so kill -9 keeps the log).

#include <atomic>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <sstream>
#include <string>
#include <thread>
#include <vector>

#include "EventLog.h"
#include "RaftClient.h"

static const int HEARTBEAT_EVERY_MS = 1000;
static const int IDLE_SLEEP_MS = 100;

int main(int argc, char *argv[]) {
    if (argc < 4) {
        std::cerr << "Usage: " << argv[0] << " <cluster.conf> <worker_id> <log.jsonl> [max_seconds=60]" << std::endl;
        return 1;
    }
    std::vector<PeerInfo> nodes;
    if (!LoadClusterConf(argv[1], nodes)) {
        std::cerr << "ERROR: cannot read nodes from " << argv[1] << std::endl;
        return 1;
    }
    const std::string me = std::string("w") + argv[2];
    std::ofstream log(argv[3], std::ios::app);
    const long long stop_ms = NowMs() + 1000LL * (argc > 4 ? atoi(argv[4]) : 60);
    RaftClient client(nodes, static_cast<unsigned>(atoi(argv[2]) * 7919 + 1));

    while (NowMs() < stop_ms) {
        std::string reply;
        if (!client.Do("LEASE " + me, reply) || reply == "NONE" || reply == "ERR") {
            std::this_thread::sleep_for(std::chrono::milliseconds(IDLE_SLEEP_MS));
            continue;
        }
        int job = 0, work_ms = 0;
        std::istringstream(reply) >> job >> work_ms;
        long long leased_ms = NowMs();

        std::atomic<bool> working{true};
        std::thread hb([&] {
            RaftClient hb_client(nodes, static_cast<unsigned>(job) * 31 + 7);
            std::string r;
            while (working) {
                for (int t = 0; t < HEARTBEAT_EVERY_MS / 50 && working; t++)
                    std::this_thread::sleep_for(std::chrono::milliseconds(50));
                if (working) hb_client.Do("HEARTBEAT " + me + " " + std::to_string(job), r, 2000);
            }
        });
        std::this_thread::sleep_for(std::chrono::milliseconds(work_ms));   // the "eval job"
        working = false;
        hb.join();

        std::string status = "TIMEOUT";
        if (client.Do("COMPLETE " + me + " " + std::to_string(job) + " r" + std::to_string(job), reply))
            status = reply;
        log << "{\"t\":" << NowMs() << ",\"worker\":\"" << me << "\",\"job\":" << job
            << ",\"leased_ms\":" << leased_ms << ",\"status\":\"" << status << "\"}" << std::endl;
    }
    return 0;
}
