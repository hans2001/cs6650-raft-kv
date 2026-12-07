#ifndef STATE_MACHINE_H
#define STATE_MACHINE_H

#include <map>
#include <sstream>
#include <string>

const long long LEASE_MS = 3000;

enum JobState { JOB_PENDING = 0, JOB_LEASED = 1, JOB_DONE = 2 };

struct Job {
    JobState state = JOB_PENDING;
    int work_ms = 0;
    std::string worker;          // LEASED: lease holder; DONE: who finished it
    long long lease_until = 0;   // LEASED only; leader time in ms
    std::string result;          // DONE only
};

/// Replicated state, fed by ApplierLoop in log order. Must be deterministic
/// (times come inside the command, written by the leader); single-threaded.
///
/// KV:   "PUT k v" -> "OK"     "GET k" -> value or ""
/// Jobs (Layer 2):
///   SUBMIT <job> <work_ms>            -> "OK"; job id already exists -> "EXISTS" (no change)
///   LEASE <worker> <now_ms>           -> "<job> <work_ms>": the job this worker already holds
///                                        (a retried LEASE must not grab a 2nd job), else the
///                                        lowest-id PENDING job; either way LEASED to it until
///                                        now + LEASE_MS. "NONE" if there is nothing to lease
///   HEARTBEAT <worker> <job> <now_ms> -> "OK" + lease_until = now + LEASE_MS if the job is LEASED
///                                        by this worker; otherwise "LOST" (no change)
///   COMPLETE <worker> <job> <result>  -> "OK": job was LEASED by this worker -> DONE, keep result;
///                                        "DUP": job already DONE (counted, no change);
///                                        "LOST": otherwise (no change)
///   EXPIRE <now_ms>                   -> every LEASED job with lease_until <= now -> PENDING;
///                                        returns how many expired, e.g. "2"
///   STATS                             -> "pending=P leased=L done=D dup=X"
///   JOB <id>                          -> "<PENDING|LEASED|DONE>,<worker or ->" (read-only, demo)
///   WORKERS                           -> "w1=<job>,<lease_until>,<done> w2=-,0,<done> ..." (read-only,
///                                        for the live demo; "-,0" = holds no job)
/// Anything else -> "ERR".
class StateMachine {
public:
    std::string Apply(const std::string &cmd);

    const std::map<int, Job> &Jobs() const { return jobs; }
    int DuplicateCompletes() const { return dup_completes; }

private:
    std::map<std::string, std::string> kv;
    std::map<int, Job> jobs;     // ordered by id, so "lowest-id PENDING" is deterministic
    int dup_completes = 0;

    std::string ApplyJob(const std::string &op, std::istringstream &in);
};

#endif
