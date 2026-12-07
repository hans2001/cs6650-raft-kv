// ./jobctl <cluster.conf> submit <n_jobs> <work_ms>   -> SUBMIT jobs 1..n
// ./jobctl <cluster.conf> stats                        -> pending/leased/done/dup (read through the log)
// ./jobctl <cluster.conf> workers                      -> per worker: held job, lease_until, done count

#include <cstdlib>
#include <iostream>
#include <string>
#include <vector>

#include "RaftClient.h"

int main(int argc, char *argv[]) {
    std::vector<PeerInfo> nodes;
    if (argc < 3 || !LoadClusterConf(argv[1], nodes)) {
        std::cerr << "Usage: " << argv[0] << " <cluster.conf> submit <n_jobs> <work_ms> | stats | workers | job <id>" << std::endl;
        return 1;
    }
    RaftClient client(nodes);
    std::string cmd = argv[2], reply;
    if (cmd == "submit" && argc == 5) {
        int n = atoi(argv[3]), failed = 0;
        for (int j = 1; j <= n; j++)
            if (!client.Do("SUBMIT " + std::to_string(j) + " " + argv[4], reply) ||
                (reply != "OK" && reply != "EXISTS")) failed++;
        std::cout << "submitted=" << n - failed << " failed=" << failed << std::endl;
        return failed ? 3 : 0;
    }
    if (cmd == "job" && argc == 4) {
        if (!client.Do(std::string("JOB ") + argv[3], reply)) { std::cout << "NO_REPLY" << std::endl; return 2; }
        std::cout << reply << std::endl;
        return 0;
    }
    if (cmd == "stats" || cmd == "workers") {
        if (!client.Do(cmd == "stats" ? "STATS" : "WORKERS", reply)) { std::cout << "NO_REPLY" << std::endl; return 2; }
        std::cout << reply << std::endl;
        return 0;
    }
    std::cerr << "Usage: " << argv[0] << " <cluster.conf> submit <n_jobs> <work_ms> | stats | workers | job <id>" << std::endl;
    return 1;
}
