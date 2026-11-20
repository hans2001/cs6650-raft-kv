#include "Storage.h"

#include <cstdio>
#include <cstdlib>
#include <fcntl.h>
#include <string>
#include <unistd.h>

static bool WriteAll(int fd, const std::string &s) {
    size_t done = 0;
    while (done < s.size()) {
        ssize_t n = write(fd, s.data() + done, s.size() - done);
        if (n <= 0) return false;
        done += static_cast<size_t>(n);
    }
    return true;
}

static std::string ReadFile(const std::string &path) {
    std::string out;
    int fd = open(path.c_str(), O_RDONLY);
    if (fd < 0) return out;
    char buf[1 << 16];
    ssize_t n;
    while ((n = read(fd, buf, sizeof buf)) > 0) out.append(buf, static_cast<size_t>(n));
    close(fd);
    return out;
}

Storage::~Storage() {
    if (fd >= 0) close(fd);
}

bool Storage::Open(const std::string &dir, int id, int &term, int &voted_for, std::vector<LogEntry> &log) {
    meta_path = dir + "/raft_" + std::to_string(id) + ".meta";
    log_path = dir + "/raft_" + std::to_string(id) + ".log";

    term = 0;
    voted_for = -1;
    std::string meta = ReadFile(meta_path);
    if (!meta.empty()) std::sscanf(meta.c_str(), "%d %d", &term, &voted_for);

    log.assign(1, LogEntry{});
    offset.assign(1, 0);
    std::string data = ReadFile(log_path);
    size_t pos = 0;
    while (pos < data.size()) {   // "<term> <len> <command>\n"
        size_t sp1 = data.find(' ', pos);
        size_t sp2 = sp1 == std::string::npos ? sp1 : data.find(' ', sp1 + 1);
        if (sp2 == std::string::npos) break;
        int t = std::atoi(data.substr(pos, sp1 - pos).c_str());
        long len = std::atol(data.substr(sp1 + 1, sp2 - sp1 - 1).c_str());
        if (len < 0 || sp2 + 1 + static_cast<size_t>(len) + 1 > data.size() ||
            data[sp2 + 1 + static_cast<size_t>(len)] != '\n') break;   // torn record
        offset.push_back(static_cast<off_t>(pos));
        log.push_back(LogEntry{t, data.substr(sp2 + 1, static_cast<size_t>(len))});
        pos = sp2 + 1 + static_cast<size_t>(len) + 1;
    }
    end = static_cast<off_t>(pos);

    fd = open(log_path.c_str(), O_RDWR | O_CREAT, 0644);
    if (fd < 0) return false;
    if (ftruncate(fd, end) != 0) return false;   // drop a torn tail, if any
    if (lseek(fd, end, SEEK_SET) < 0) return false;
    synced = end;
    return true;
}

void Storage::SaveMeta(int term, int voted_for) {
    std::string tmp = meta_path + ".tmp";
    int t = open(tmp.c_str(), O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (t < 0) return;
    WriteAll(t, std::to_string(term) + " " + std::to_string(voted_for) + "\n");
    fsync(t);
    close(t);
    std::rename(tmp.c_str(), meta_path.c_str());   // atomic: old or new file, never half
}

void Storage::TruncateAfter(int last_kept) {
    if (last_kept + 1 >= static_cast<int>(offset.size())) return;
    end = offset[last_kept + 1];
    offset.resize(last_kept + 1);
    if (ftruncate(fd, end) == 0) lseek(fd, end, SEEK_SET);
    dirty = true;
}

void Storage::Append(const std::vector<LogEntry> &log, int from) {
    std::string buf;
    for (int i = from; i < static_cast<int>(log.size()); i++) {
        offset.push_back(end + static_cast<off_t>(buf.size()));
        buf += std::to_string(log[i].term) + " " + std::to_string(log[i].command.size()) + " " +
               log[i].command + "\n";
    }
    if (buf.empty()) return;
    if (WriteAll(fd, buf)) end += static_cast<off_t>(buf.size());
    dirty = true;
}

void Storage::Sync() {
    if (dirty && fd >= 0) fdatasync(fd);
    dirty = false;
    synced = end;
}
