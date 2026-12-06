# Host settings for the Khoury scripts (sourced by kh.sh and the experiment scripts).
# Every value can be overridden from the environment, for example
#   KH_NODES="linux-071 linux-072 linux-073 linux-074 linux-079" scripts/khoury/e1_failover.sh
#
# KH_NODES    5 machines for the Raft nodes (node i runs on the i-th one; 3-node runs use the first 3)
# KH_CLIENTS  3 machines for the KV client, the job workers and jobctl (the first one also runs ctl)
# KH_USER     Khoury user name on those machines (default: the current user)
# KH_JUMP     ssh jump host; empty when the scripts run ON a Khoury machine (the normal case).
#             Set it (e.g. KH_JUMP=khoury-login) only when driving the cluster from a laptop.
KH_NODES=${KH_NODES:-"linux-075 linux-076 linux-077 linux-078 linux-079"}
KH_CLIENTS=${KH_CLIENTS:-"linux-080 linux-081 linux-082"}
KH_DOMAIN=${KH_DOMAIN:-khoury.northeastern.edu}
KH_USER=${KH_USER:-$(id -un)}
KH_JUMP=${KH_JUMP:-}
KH_PORT=${KH_PORT:-12000}

read -r -a NODE_HOSTS <<<"$KH_NODES"
read -r -a CLIENT_HOSTS <<<"$KH_CLIENTS"
C1=${CLIENT_HOSTS[0]}     # the client machine used by the KV experiments

# Where the repository lives on the Khoury machines. On Khoury the home directory is NFS,
# so the directory you run from is visible on every machine. From a laptop, `kh.sh sync`
# copies the tree to ~/cs6650-raft-kv.
if [[ -n "$KH_JUMP" ]]; then
    KH_REPO=${KH_REPO:-'~/cs6650-raft-kv'}
else
    KH_REPO=${KH_REPO:-$(pwd -P)}
fi
