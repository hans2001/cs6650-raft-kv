#include "StateMachine.h"

std::string StateMachine::Apply(const std::string &cmd) {
    std::istringstream in(cmd);
    std::string op;
    in >> op;
    if (op == "PUT" || op == "GET") {
        std::string key, value;
        in >> key;
        if (key.empty()) return "ERR";
        if (op == "PUT") {
            if (!(in >> value)) return "ERR";
            kv[key] = value;
            return "OK";
        }
        auto it = kv.find(key);
        return it == kv.end() ? "" : it->second;
    }
    if (op == "SUBMIT" || op == "LEASE" || op == "HEARTBEAT" || op == "COMPLETE" ||
        op == "EXPIRE" || op == "STATS" || op == "WORKERS" || op == "JOB") {
        return ApplyJob(op, in);
    }
    return "ERR";
}

std::string StateMachine::ApplyJob(const std::string &op, std::istringstream &in) {
    if (op == "SUBMIT") {
        int id; int work_ms;

        if (!(in >> id >> work_ms)) return "ERR";
        if (jobs.find(id) != jobs.end()) return "EXISTS";

        Job j;
        j.work_ms = work_ms;
        jobs[id] = j;
        return "OK";
    }

    if (op == "LEASE") {
        std::string worker; long long now;
        if (!(in >> worker >> now)) return "ERR";

        Job *first_pending = nullptr;
        int first_id = 0;

         for (auto &kv : jobs) {
            Job &j = kv.second;
            if (j.state == JOB_LEASED && j.worker == worker) {
                j.lease_until = now + LEASE_MS;
                return std::to_string(kv.first) + " " + std::to_string(j.work_ms);
            }
            if (j.state == JOB_PENDING && first_pending == nullptr) {
                first_pending = &j;
                first_id = kv.first;
            }
        }

        if (first_pending == nullptr) return "NONE";

        first_pending->state = JOB_LEASED;
        first_pending->worker = worker;
        first_pending->lease_until = now + LEASE_MS;
        return std::to_string(first_id) + " " + std::to_string(first_pending->work_ms);
    }

    if (op == "HEARTBEAT") {
        std::string worker; int id; long long now;
        if (!(in >> worker >> id >> now)) return "ERR";

        auto it = jobs.find(id);
        if (it == jobs.end()) return "LOST";

        Job &j = it->second;
        if (j.state != JOB_LEASED || j.worker != worker) return "LOST";
        j.lease_until = now + LEASE_MS;

        return "OK";
    }

    if (op == "COMPLETE") {
        std::string worker; int id; std::string result;
        if (!(in >> worker >> id >> result)) return "ERR";

        auto it = jobs.find(id);
        if (it == jobs.end()) return "LOST";

        Job &j = it->second;

        if (j.state == JOB_DONE ){
            dup_completes++;
            return "DUP";
        }
        if (j.state != JOB_LEASED || j.worker != worker) return "LOST";

        j.state  = JOB_DONE;
        j.worker = worker;
        j.result = result;

        return "OK";
    }

    if (op == "EXPIRE") {
        long long now;
        if (!(in >> now)) return "ERR";

        int count = 0;

        for (auto &kv : jobs) {
            Job &j = kv.second;
            if (j.state == JOB_LEASED && j.lease_until <= now) {
                j.state = JOB_PENDING;
                j.worker.clear();
                count++;
            }
        }
        return std::to_string(count);
    }

    if (op == "STATS") {
        int done = 0, pending = 0, leased = 0;
        for (auto &kv : jobs) {
            Job &j = kv.second;
            if (j.state == JOB_LEASED) {
                leased++;
            } else if (j.state == JOB_PENDING) {
                pending++;
            } else {
                done++;
            }
        }
        return "pending=" + std::to_string(pending) + " leased=" + std::to_string(leased) + " done=" + std::to_string(done) + " dup=" + std::to_string(dup_completes);
    }

    if (op == "JOB") {
        // Read-only view for the live demo: "<state>,<worker>" of one job (PENDING/LEASED/DONE).
        int id;
        if (!(in >> id)) return "ERR";
        auto it = jobs.find(id);
        if (it == jobs.end()) return "NONE";
        const Job &j = it->second;
        const char *st = j.state == JOB_DONE ? "DONE" : j.state == JOB_LEASED ? "LEASED" : "PENDING";
        return std::string(st) + "," + (j.worker.empty() ? "-" : j.worker);
    }
    if (op == "WORKERS") {
        // Read-only view for the live demo: per worker, the job it holds (or -), that
        // lease's lease_until (leader ms, 0 if none) and how many jobs it has finished.
        std::map<std::string, std::pair<int, long long>> held;
        std::map<std::string, int> done;
        for (auto &kv : jobs) {
            const Job &j = kv.second;
            if (j.state == JOB_LEASED) held[j.worker] = {kv.first, j.lease_until};
            else if (j.state == JOB_DONE) done[j.worker]++;
        }
        for (auto &h : held) done[h.first] += 0;
        std::string out;
        for (auto &d : done) {
            auto it = held.find(d.first);
            out += (out.empty() ? "" : " ") + d.first + "=" +
                   (it == held.end() ? std::string("-,0") : std::to_string(it->second.first) + "," + std::to_string(it->second.second)) +
                   "," + std::to_string(d.second);
        }
        return out.empty() ? "NONE" : out;
    }

    return "ERR";
}