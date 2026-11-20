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
        op == "EXPIRE" || op == "STATS") {
        return ApplyJob(op, in);
    }
    return "ERR";
}

// TODO(Hans): the job commands, exactly as specified in StateMachine.h.
// `in` is positioned right after the op, e.g. for "LEASE w3 1700" read: in >> worker >> now_ms.
// Malformed input -> "ERR". Tests: `cd src && make test` (cases J1..J8).
std::string StateMachine::ApplyJob(const std::string &op, std::istringstream &in) {
    if (op == "SUBMIT") {
        int id; int work_ms;
        
        if (!(in >> id >> work_ms)) return "ERR";
        if (jobs.find(id) != jobs.end()) return "EXISTS";
        
        Job j;                 // state 默认就是 JOB_PENDING（Job 定义里写了 = JOB_PENDING）
        j.work_ms = work_ms;
        jobs[id] = j;          // 放进表里，key = id
        return "OK";
    }

    if (op == "LEASE") {
        std::string worker; long long now;
        if (!(in >> worker >> now)) return "ERR";


        Job *first_pending = nullptr;     // 记住第一个 PENDING（指针，指向表里那一行）
        int first_id = 0;

         for (auto &kv : jobs) {
            Job &j = kv.second;
            if (j.state == JOB_LEASED && j.worker == worker) {     // 优先：自己已经持有的
                j.lease_until = now + LEASE_MS;
                return std::to_string(kv.first) + " " + std::to_string(j.work_ms);
            }
            if (j.state == JOB_PENDING && first_pending == nullptr) {   // 只记第一个
                first_pending = &j;
                first_id = kv.first;
            }
        }
        
        if (first_pending == nullptr) return "NONE";      // 两种都没找到

        first_pending->state = JOB_LEASED;                 // 循环结束后才修改
        first_pending->worker = worker;
        first_pending->lease_until = now + LEASE_MS;
        return std::to_string(first_id) + " " + std::to_string(first_pending->work_ms);
    }

    if (op == "HEARTBEAT") {
        std::string worker; int id; long long now;
        if (!(in >> worker >> id >> now)) return "ERR";
        
        auto it = jobs.find(id);            // it 指向表里 key = id 的那一行
        if (it == jobs.end()) return "LOST";   // 没找到这个 job
        
        Job &j = it->second;
        if (j.state != JOB_LEASED || j.worker != worker) return "LOST"; 
        j.lease_until = now + LEASE_MS;
        
        return "OK";
    }

    if (op == "COMPLETE") {
        std::string worker; int id; std::string result;
        if (!(in >> worker >> id >> result)) return "ERR";
        
        auto it = jobs.find(id);            // it 指向表里 key = id 的那一行
        if (it == jobs.end()) return "LOST";   // 没找到这个 job
        
        Job &j = it->second;
        
        if (j.state == JOB_DONE ){ 
            dup_completes++;
            return "DUP";
        } 
        if (j.state != JOB_LEASED || j.worker != worker) return "LOST"; 
        
        j.state  = JOB_DONE;                            // ④ 归你 → 完成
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
            if (j.state == JOB_LEASED && j.lease_until <= now) {   // 借出了，而且已经过期
                j.state = JOB_PENDING;                              // 收回
                j.worker.clear();                                   // 不再归任何人
                count++;
            }
        }
        return std::to_string(count);
    }

    if (op == "STATS") {
        int done = 0, pending = 0, leased = 0;
        for (auto &kv : jobs) {
            Job &j = kv.second;
            if (j.state == JOB_LEASED) {   // 借出了，而且已经过期
                leased++;
            } else if (j.state == JOB_PENDING) { 
                pending++;
            } else {
                done++;
            }
        }
        return "pending=" + std::to_string(pending) + " leased=" + std::to_string(leased) + " done=" + std::to_string(done) + " dup=" + std::to_string(dup_completes);
    }

    return "ERR";
}