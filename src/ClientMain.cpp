// Load generator for E2 (and later E5 throughput/latency).
//   ./client <cluster.conf> <threads> <ops_per_thread> <history.jsonl> [keys_per_thread=10] [put_percent=50]
//
// Thread t only touches its own keys "r<run>_t<t>_k<j>", so every key has ONE writer.
// <run> is unique per client run, so a second run on the same cluster does not
// read values written by the first one (the history would not explain them).
// Each PUT writes the next integer for that key (1, 2, 3...), so values per key
// only grow. That makes the E2 check simple (scripts/check_e2.py):
//   a GET must return >= the last PUT acknowledged before the GET started.
// Every operation becomes one JSON line in <history.jsonl>.

#include <algorithm>
#include <atomic>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <mutex>
#include <random>
#include <string>
#include <thread>
#include <vector>

#include "EventLog.h"   // NowMs
#include "RaftClient.h"

struct OpRecord {
    int thread;
    std::string op, key, value;   // value: PUT = written, GET = read ("" = never written)
    long long start_ms, end_ms;
    bool ok;
    int attempts, redirects;
};

static void Worker(int t, const std::vector<PeerInfo> &nodes, int ops, int keys, int put_pct,
                   const std::string &run, std::vector<OpRecord> &out) {
    RaftClient client(nodes, 1000u + static_cast<unsigned>(t));
    std::mt19937 rng(42u + static_cast<unsigned>(t));
    std::vector<int> next_val(keys, 1);
    for (int i = 0; i < ops; i++) {
        int k = static_cast<int>(rng() % keys);
        bool is_put = static_cast<int>(rng() % 100) < put_pct;
        OpRecord r;
        r.thread = t;
        r.key = "r" + run + "_t" + std::to_string(t) + "_k" + std::to_string(k);
        std::string cmd;
        if (is_put) {
            r.op = "PUT";
            r.value = std::to_string(next_val[k]++);
            cmd = "PUT " + r.key + " " + r.value;
        } else {
            r.op = "GET";
            cmd = "GET " + r.key;
        }
        std::string result;
        r.start_ms = NowMs();
        r.ok = client.Do(cmd, result);
        r.end_ms = NowMs();
        if (!is_put) r.value = result;
        r.attempts = client.last_attempts;
        r.redirects = client.last_redirects;
        out.push_back(r);
    }
}

int main(int argc, char *argv[]) {
    if (argc < 5) {
        std::cerr << "Usage: " << argv[0]
                  << " <cluster.conf> <threads> <ops_per_thread> <history.jsonl> [keys_per_thread=10] [put_percent=50]"
                  << std::endl;
        return 1;
    }
    std::vector<PeerInfo> nodes;
    if (!LoadClusterConf(argv[1], nodes)) {
        std::cerr << "ERROR: cannot read nodes from " << argv[1] << std::endl;
        return 1;
    }
    int threads = atoi(argv[2]);
    int ops = atoi(argv[3]);
    int keys = argc > 5 ? atoi(argv[5]) : 10;
    int put_pct = argc > 6 ? atoi(argv[6]) : 50;
    if (threads < 1 || ops < 1 || keys < 1) {
        std::cerr << "ERROR: threads, ops and keys must be >= 1" << std::endl;
        return 1;
    }

    std::vector<std::vector<OpRecord>> per_thread(threads);
    long long t0 = NowMs();
    const std::string run = std::to_string(t0 % 100000000);
    std::vector<std::thread> pool;
    for (int t = 0; t < threads; t++)
        pool.emplace_back(Worker, t, std::cref(nodes), ops, keys, put_pct, std::cref(run),
                          std::ref(per_thread[t]));
    for (auto &th : pool) th.join();
    long long t1 = NowMs();

    std::ofstream hist(argv[4]);
    std::vector<long long> lat;
    int ok = 0, failed = 0, max_redirects = 0;
    for (auto &v : per_thread) {
        for (auto &r : v) {
            hist << "{\"thread\":" << r.thread << ",\"op\":\"" << r.op << "\",\"key\":\"" << r.key
                 << "\",\"value\":\"" << r.value << "\",\"start_ms\":" << r.start_ms
                 << ",\"end_ms\":" << r.end_ms << ",\"ok\":" << (r.ok ? "true" : "false")
                 << ",\"attempts\":" << r.attempts << ",\"redirects\":" << r.redirects << "}\n";
            if (r.ok) { ok++; lat.push_back(r.end_ms - r.start_ms); } else { failed++; }
            max_redirects = std::max(max_redirects, r.redirects);
        }
    }
    std::sort(lat.begin(), lat.end());
    auto pct = [&](double p) { return lat.empty() ? 0LL : lat[static_cast<size_t>(p * (lat.size() - 1))]; };
    double secs = (t1 - t0) / 1000.0;
    std::cout << "ops=" << ok + failed << " ok=" << ok << " failed=" << failed
              << " time_s=" << secs << " throughput=" << (secs > 0 ? ok / secs : 0) << "/s"
              << " p50_ms=" << pct(0.50) << " p99_ms=" << pct(0.99)
              << " max_redirects=" << max_redirects << std::endl;
    return failed ? 3 : 0;
}
