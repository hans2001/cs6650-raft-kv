# RaftQueue — 模块 spec（按步骤实现）

> 设计和动机见 `PLAN_REPORT.md`（已交）。这份文件只回答：**每一步写哪些文件、接口长什么样、做到什么程度算完成**。
> 每一步都能单独测；上一步的完成标准没过，不进下一步。
> "谁写"一栏：**Hans** = 核心逻辑，面试要讲的（自己写）；**plumbing** = 胶水代码（可以让 Claude 写，Hans review）。

## 总览

| 步 | 内容 | 主要文件 | 完成标准 | 目标日期 |
|---|---|---|---|---|
| 0 | 脚手架 | Socket, Wire, RaftMessages, PeerClient, EventLog, ServerMain, CtlMain, scripts | 3 节点启动，`status` 有回应 | ✅ 11/16 |
| 1 | Leader election | RaftNode（5 个函数） | E1 | 11/18 |
| 2 | Log replication + commit + apply | RaftNode | 所有节点 committed log 一致 | 11/20 |
| 3 | KV 服务 + client | StateMachine, RaftClient, ClientMain | E2 | 11/22 |
| 4 | 故障注入 + 正确性检查 | block/unblock, scripts, analyze.py | E3, E4 | 11/22–23 |
| — | **11/22 go/no-go：Raft 不稳 → 砍掉第 5 步** | | | |
| 5 | Job 层 | StateMachine（job table）, LeaseChecker, WorkerMain | E6, E7 | 11/24 |
| 6 | 实验 + 图 + 报告 | run_experiment.sh, analyze.py | E5, E8, E9 (+E10) | 11/27–12/3 |

## 全局约定（所有步骤都遵守）

- **一把锁**：`RaftNode::mu` 保护所有 Raft 状态。**拿着 `mu` 时不做网络 I/O**：锁内拷贝 → 解锁发送 → 重新加锁并检查 term/role 是否变了。
- **只有 leader 接请求**：follower 收到 client 请求，回复 `NOT_LEADER` 和 `leader_hint`。
- **状态机必须确定性**：`StateMachine::Apply` 不能读时钟、不能用随机数。需要的时间和 id 由 leader 写进 command 里。
- **Command 用文本格式**：`"PUT k v"`、`"SUBMIT j7 500"`……空格分隔，key/value 不含空格。好处是 log 能直接读，调试方便。
- **每次状态变化都写一条 `events->Log(...)`**。所有图和正确性检查都从 `logs/events_*.jsonl` 算出来。
- 常量：heartbeat 50 ms，election timeout 150–300 ms，client 等待 2000 ms，job lease 3000 ms，worker heartbeat 1000 ms。

---

## 第 1 步：Leader election（E1）

**文件**：`src/RaftNode.cpp`，详细步骤见 `DEV_NOTES.md`「TODO(Hans) for E1」。

| 函数 | 谁调用 | 作用 | 谁写 |
|---|---|---|---|
| `BecomeFollower(term)` | 所有看到更高 term 的地方 | **一定做**：`role = FOLLOWER` + log。**只在 `term > current_term` 时**：更新 term、清空 `voted_for` | Hans |
| `BecomeLeader()` | `StartElection` 拿到多数票时 | role=LEADER，初始化 `next_index`/`match_index`，立刻发心跳 | Hans |
| `HandleRequestVote(args)` | 连接线程（别人来要票） | term 规则 + 每 term 一票 + up-to-date 检查 | Hans |
| `HandleAppendEntries(args)` | 连接线程（leader 来的心跳） | 承认 leader，重置选举计时器 | Hans |
| `StartElection()` | TimerLoop（选举超时） | term+1，投自己，并行要票，过半变 leader | Hans |
| `SendHeartbeats()` | TimerLoop（leader，每 50 ms） | 并行发空 AppendEntries | Hans |

**调用关系：谁判断、谁执行**

```
TimerLoop（每 10ms，判断：role + 计时器）
 ├─ role==LEADER 且到点 ──────────────→ SendHeartbeats()
 │                                        └─ 回复：reply.term > current_term ? → BecomeFollower
 └─ role!=LEADER 且选举超时 ──────────→ StartElection()
                                          └─ 每张票：reply.term 更大？→ BecomeFollower
                                                     还是这次选举的 candidate？票数 == Majority？→ BecomeLeader

连接线程（别人的 RPC 到了）
 ├─ RequestVote   → HandleRequestVote   ── args.term 更大？→ BecomeFollower；能不能投？
 └─ AppendEntries → HandleAppendEntries ── args.term 更大，或我是 candidate？→ BecomeFollower
```

- **判断"要不要转换角色"的，只有调用方**：TimerLoop、StartElection、SendHeartbeats，以及两个 Handle 函数。
- **`BecomeFollower` / `BecomeLeader` 只执行转换，不判断要不要转**，调用方持有 `mu`。`BecomeFollower` 内部唯一的 `if` 判断的是"是不是新 term"，这决定要不要清空 `voted_for`。

**完成标准（E1）**
- `run_local.sh 3`：1 秒内出现恰好 1 个 leader，之后 term 不再上涨。
- `kill_node.sh <leader>`：新 leader 出现，term 更高。
- 重启旧 leader：它变成 follower。
- `events_*.jsonl`：每个 term 最多 1 条 `became_leader`。

---

## 第 2 步：Log replication + commit + apply

**目标**：leader 收到一条 command → 复制到多数节点 → commit → 每个节点按顺序 apply。

### RaftNode 新增接口

```cpp
// leader 才能调用成功。把 command 追加到 leader 的 log。
// 返回 false = 我不是 leader。index/term 用来之后确认这条 entry 有没有被覆盖。
bool Propose(const std::string &cmd, int &index, int &term);

// 阻塞等待 index 这条 entry 被 apply，最多 timeout_ms。
// 成功：result = 状态机的返回值。
// 失败：超时，或者 log[index].term != term（entry 被新 leader 覆盖了）→ client 重试。
bool WaitApplied(int index, int term, int timeout_ms, std::string &result);

void SetStateMachine(StateMachine *sm);   // 第 3 步接上；第 2 步可以先用一个只记录的假状态机
```

### RaftNode 新增字段
- `std::vector<bool> in_flight`：每个 peer 是否有一个 AppendEntries 还没回来。有的话这一轮跳过它，免得线程堆积（PeerClient 对同一个 peer 是串行的）。
- `std::condition_variable apply_cv`：commit_index 变大时唤醒 applier；last_applied 变大时唤醒 `WaitApplied`。
- `std::map<int, std::string> results`：index → Apply 的返回值，`WaitApplied` 取走后删除。

### 要改/新增的逻辑（全部 Hans 写）

| 函数 | 做什么 |
|---|---|
| `SendHeartbeats()` → 改名 `Replicate()` | 对每个 peer：`prev = next_index[i]-1`，`entries = log[next_index[i] ..]`（可以为空，这时就是心跳）。`Propose` 后把 `next_heartbeat` 设成 now，让新 entry 马上发出去 |
| 处理 AppendEntries 回复 | `success` → `match_index[i] = reply.match_index`，`next_index[i] = match+1`，调用 `AdvanceCommitIndex()`。失败且 term 没变高 → `next_index[i]--`（最小为 1），下一轮重试 |
| `HandleAppendEntries` 完整版 | ① `prev_log_index > LastLogIndex()` 或 `log[prev].term != prev_log_term` → `success=false`。② 逐条比较：**只在冲突时**截断后面的 log，再追加新的（不能无条件截断，否则一个迟到的旧 RPC 会删掉已经追加的 entry）。③ **只在 `leader_commit > commit_index` 时**：`commit_index = min(leader_commit, prev + entries.size())`（commit_index 只能变大，不能变小）。④ `reply.match_index = prev + entries.size()` |
| `AdvanceCommitIndex()`（新，持有 mu） | 从 `LastLogIndex()` 往下找最大的 N：`log[N].term == current_term` 且（自己 + `match_index >= N` 的 peer 数）≥ Majority → `commit_index = N`，`apply_cv.notify_all()`。**`term == current_term` 这条不能省**（Raft 论文 Figure 8） |
| `ApplierLoop()`（新线程） | `while (last_applied < commit_index)`：取出 `log[last_applied+1]`，解锁，`sm->Apply(cmd)`，加锁，存进 `results`，`last_applied++`，`notify_all`。只有这一个线程 apply，所以顺序一定对 |

### 新控制消息（plumbing）
- `MSG_PROPOSE = 12`：`ctl <ip> <port> propose "<cmd>"`，调试用，不等 commit。
- `MSG_DUMP_LOG = 14`：回复 `commit_index` 和 committed 前缀的 hash（`std::hash` 逐条拼接即可）。`ctl ... dumplog`。

**完成标准**
- 往 leader propose 100 条 → 3 个节点的 `commit_index` 都是 100，`dumplog` hash 相同。
- propose 期间 kill 一个 follower 再重启 → 它追上来，hash 相同（验证 `next_index--` 修复路径）。

---

## 第 3 步：KV 服务 + client（E2）

### `src/StateMachine.h/.cpp`（Hans 写 Apply）

```cpp
class StateMachine {
public:
    // 只被 ApplierLoop 调用，按 log 顺序。必须确定性。
    std::string Apply(const std::string &cmd);
private:
    std::map<std::string, std::string> kv;
};
```

| Command | 返回值 |
|---|---|
| `PUT k v` | `"OK"` |
| `GET k` | value，不存在则 `""`（读也走 log，最简单的 linearizable read） |
| 无法解析 | `"ERR"` |

### Client 消息（plumbing，加到 RaftMessages）

```cpp
MSG_CLIENT_REQUEST = 20   // { string command }
MSG_CLIENT_REPLY   = 21   // { int status; int leader_hint; string result }
enum ClientStatus { OK = 0, NOT_LEADER = 1, RETRY = 2 };   // RETRY = 超时或 entry 被覆盖
```

### RaftNode::HandleClientRequest（Hans 写，很短）
`Propose` 失败 → `NOT_LEADER` + `leader_id`；成功 → `WaitApplied(index, term, 2000)` → `OK` + result，否则 `RETRY`。

### `src/RaftClient.h/.cpp`（plumbing，ctl/client/worker 共用）

```cpp
class RaftClient {
public:
    explicit RaftClient(const std::vector<PeerInfo> &nodes);
    // 自动处理：NOT_LEADER → 去问 hint；连不上 → 换下一个节点；RETRY → 重发。
    // 总超时内成功返回 true。
    bool Do(const std::string &cmd, std::string &result, int total_timeout_ms = 10000);
};
```

### `src/ClientMain.cpp`（plumbing）
`./client <cluster.conf> <threads> <ops_per_thread> <history.jsonl>`：每个线程只写自己的 key（`t<i>_k<j>`），值递增；Put 和 Get 混合。每个操作记一行 `{thread, op, key, value, start_ms, end_ms, result}`。

**完成标准（E2）**
- 请求发给随机节点，全部完成；leader 稳定时最多 1 次 redirect。
- 每个 Get 返回的值 ≥ 该 key 最后一次**已确认**的 Put（每个 key 只有一个写者，所以这个检查足够）。
- 结束后所有节点 `dumplog` hash 相同。

> 不做：client 去重（session / seq）。重发的 PUT 写的是同一个值，是幂等的；job 层的重复由 job 状态本身处理（第 5 步）。

---

## 第 4 步：故障注入 + 正确性检查（E3, E4）

### Block / unblock（模拟网络分区，不需要 root）
- `MSG_BLOCK = 16 { vector<int> peer_ids }`，`MSG_UNBLOCK = 17`。`ctl ... block 1 2`。
- 被 block 的 peer：`PeerClient::Call` 直接返回 false（发不出去）；收到它的 RequestVote/AppendEntries（看 `candidate_id`/`leader_id`）直接关闭连接（收不到）。
- 谁写：plumbing，但 Hans 要能讲清楚"为什么这样就等价于分区"。

### Scripts（plumbing）
- `cluster.conf`：每行 `id host port`。
- `scripts/run_cluster.sh`：ssh 到 Khoury 机器启动节点（本地用 `run_local.sh`）。
- `scripts/partition.sh <node> <其他节点...>` / `heal.sh`。
- `scripts/analyze.py check`：① 每个 term 最多 1 个 leader；② 所有节点 committed 前缀 hash 相同；③ E2 的读写检查。

**完成标准**
- **E3**：把 leader 分到少数派，往它写（这些写不会 commit）→ 恢复网络 → 它退位，未 commit 的 entry 被覆盖，hash 一致。
- **E4**：5 个节点在负载下 kill 2 个（含 leader）→ 0 个已确认的写入丢失；kill 3 个 → 写入停止；恢复到 3 个 → 继续。

---

## 第 5 步：Job 层（E6, E7）——11/22 go 才做

### 核心设计：所有 job 操作都只是 command
Worker 和 client 一样用 `RaftClient::Do`，**不需要新的消息类型**。

### Job table（加到 StateMachine，Hans 写）

```cpp
struct Job {
    std::string id;
    int duration_ms;
    enum { PENDING, LEASED, DONE } state;
    int worker = -1;
    int lease_epoch = 0;        // 每次 LEASE / RENEW +1
    std::string result;
    long long local_renew_ms;   // 软状态：本节点 apply LEASE/RENEW 时的本地时间，只给 LeaseChecker 用
};
std::map<std::string, Job> jobs;
std::deque<std::string> pending;   // FIFO
```

| Command | Apply 逻辑 | 返回值 |
|---|---|---|
| `SUBMIT j d` | 新 job → PENDING，入队（重复 id 忽略） | `"OK"` |
| `LEASE w` | 队首 PENDING → LEASED，worker=w，epoch++ | `"j d"` 或 `"NONE"` |
| `RENEW j w` | 仍是 LEASED 且 worker==w → epoch++ | `"OK"` / `"LOST"` |
| `EXPIRE j e` | 仍是 LEASED 且 epoch==e → PENDING，重新入队 | `"OK"` / `"STALE"` |
| `COMPLETE j w score` | 已 DONE → 不变（**first result wins**）；否则 → DONE，记录 result | `"OK"` / `"DUP"` |
| `STATS` | 各状态的 job 数 | `"P L D"` |

**为什么 EXPIRE 带 epoch**：LeaseChecker 决定 expire 和这条 EXPIRE 被 commit 之间，worker 的 RENEW 可能已经先 commit 了。带上 epoch，过时的 EXPIRE 就变成 no-op，不会把正在干活的 worker 的 job 收回。

**为什么用 `local_renew_ms` 而不是绝对过期时间**：各机器时钟不同步。每个节点用**自己**的时钟记录"我什么时候 apply 了最近一次 LEASE/RENEW"。新 leader 上任后用自己的记录判断，最多多给一点宽限，不会因为时钟偏差误判过期。这个字段不影响任何状态转换，所以不破坏确定性。

### `src/LeaseChecker`（Hans 写）
leader 专用线程，每 200 ms：扫描 LEASED 且 `now - local_renew_ms > 3000` 的 job → `Propose("EXPIRE j <epoch>")`（不等结果）。

### `src/WorkerMain.cpp`（plumbing 骨架，Hans 写循环）
`./worker <cluster.conf> <worker_id> [--crash-after N] [--drop-complete-reply]`
循环：`LEASE` → NONE 就睡 100 ms → 否则启动 heartbeat 线程（每秒 `RENEW`）→ 睡 duration → `COMPLETE`（失败就重试直到 OK/DUP）。`--drop-complete-reply`：发完 COMPLETE 假装没收到回复，再发一次（测 E7）。

`ClientMain` 加 submit 模式：提交 N 个 job，然后轮询 `STATS` 直到全部 DONE。

**完成标准**
- **E6**：1000 个 job，8 个 worker，每 5 秒 kill 一个 worker → 1000 个全部 DONE；记录从 worker 崩溃到 job 被重新分配的时间。
- **E7**：开 `--drop-complete-reply` + 让过期的 worker 晚点完成 → 每个 job 恰好 1 个结果（0 重复，0 缺失；从 events 统计）。

---

## 第 6 步：实验 + 报告

- `scripts/run_experiment.sh E<n>`：一条命令跑一个实验（启动、负载、故障注入、收日志）。
- `scripts/analyze.py E<n>`：日志 → 数字 + 图（matplotlib）。
- E5（吞吐/延迟，1–64 线程，N=3 vs 5），E8（job 负载下 kill Raft leader），E9（1→16 worker 的 jobs/s），E10（持久化，stretch）。
- `README.md`：在 Khoury 机器上从零 clone、make、跑每个实验的步骤。

---

## 已知限制（写进报告）
- `PeerClient::Call` 对"活着但很慢"的 peer 没有超时；kill -9 测试没问题，分区用应用层 block 模拟所以也不会卡住。
- 没有持久化（S1 之前）：所有节点同时崩溃会丢数据。
- 没有 snapshot：log 无限增长，实验规模内可以接受。
