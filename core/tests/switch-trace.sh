#!/bin/bash
# E056. Optional, private tracefs instance for hybrid.sh in an idle Linux guest.
set -euo pipefail
pid=$1
engine=$2
shift 2
thread=$(awk '$0=="uapi" {split(FILENAME,f,"/"); print f[5]}' /proc/"$pid"/task/*/comm)
[[ $thread =~ ^[0-9]+$ ]]
t=/sys/kernel/tracing/instances/axis-switch-$$
mkdir "$t"
trap 'echo 0 >"$t/tracing_on"; rmdir "$t"' EXIT
echo 0 >"$t/tracing_on"
echo mono >"$t/trace_clock"
if [[ ${AXIS_SWITCH_EVENTS:-} == stages ]]; then
    # Time nested driver teardown, RTNL acquisition and the three ip commands.
    echo 'axis_uninit axis_nl_event udp_tunnel_sock_release synchronize_net unregister_netdevice_many_notify rtnl_lock __rtnl_unlock netdev_run_todo' >"$t/set_ftrace_filter"
    echo function_graph >"$t/current_tracer"
    for opt in abstime proc tail; do echo 1 >"$t/options/funcgraph-$opt"; done
elif [[ -n ${AXIS_SWITCH_EVENTS:-} ]]; then
    echo 'axis_uninit axis_nl_event' >"$t/set_ftrace_filter"
    echo function >"$t/current_tracer"
fi
event() {
    echo "$2" >"$t/events/$1/filter"
    echo 1 >"$t/events/$1/enable"
}
for sys in enter_sendto exit_sendto enter_recvfrom exit_recvfrom enter_close exit_close enter_futex exit_futex enter_openat \
           enter_ioctl exit_ioctl enter_bind exit_bind enter_clone3 enter_wait4 exit_wait4; do
    event syscalls/sys_"$sys" "common_pid == $pid"
done
for sys in enter_ppoll exit_ppoll; do
    event syscalls/sys_"$sys" "common_pid == $thread"
done
extra_switch= extra_wake=
if [[ ${AXIS_SWITCH_EVENTS:-} == stages ]]; then
    extra_switch=' || prev_comm == "ip" || next_comm == "ip" || prev_comm == "sh" || next_comm == "sh"'
    extra_wake=' || comm == "ip" || comm == "sh"'
    for sys in enter_sendto exit_sendto exit_recvfrom; do
        echo "common_pid == $pid || comm == \"switch\"" >"$t/events/syscalls/sys_$sys/filter"
    done
    event sched/sched_wakeup_new 'comm == "switch" || comm == "ip" || comm == "sh"'
    for op in begin end; do event lock/contention_$op "common_pid == $pid || comm == \"ip\""; done
fi
event sched/sched_switch "prev_pid == $pid || next_pid == $pid || prev_pid == $thread || next_pid == $thread || prev_comm == \"switch\" || next_comm == \"switch\"$extra_switch"
event sched/sched_wakeup "pid == $pid || pid == $thread || comm == \"switch\"$extra_wake"
event sched/sched_process_exit 'comm == "ip" || comm == "uapi"'
event net/net_dev_queue 'name == "v1" || name == "v2"'
echo "service=$pid status=$thread"
echo 1 >"$t/tracing_on"

# Vary the poll phase with one read during warm-up. A second read during
# shutdown can wake the listener even if it exits before sending a reply.
query() {
    sleep "$1"
    nsenter --target "$pid" --mount --net "$engine" show ac1 >/dev/null 2>&1
}
if [[ -n ${AXIS_SWITCH_DELAY:-} ]]; then sleep "$AXIS_SWITCH_DELAY"; fi
if [[ -n ${AXIS_SWITCH_READ:-} ]]; then query "$AXIS_SWITCH_READ" & early=$!; fi
if [[ -n ${AXIS_SWITCH_WAKE:-} ]]; then query "$AXIS_SWITCH_WAKE" & late=$!; fi
"$@"
if [[ -n ${early:-} ]]; then wait "$early"; fi
if [[ -n ${late:-} ]]; then wait "$late" || echo "Status client exited during shutdown"; fi
echo 0 >"$t/tracing_on"
cat "$t/trace" >"$AXIS_SWITCH_TRACE"
if grep -Eq '(overrun|dropped events): [1-9]' "$t"/per_cpu/cpu*/stats; then
    echo 'Incomplete switch trace' >&2
    exit 1
fi
# Only the original listener's polls are traced. With no late reader the
# stop pipe must wake its final poll, regardless of guest scheduling delay.
if [[ -z ${AXIS_SWITCH_WAKE:-} ]]; then
    awk '/sys_ppoll ->/ { result = $NF == "*/" ? $(NF-1) : $NF } END { exit result != "0x1" }' "$AXIS_SWITCH_TRACE" ||
        { echo "Final status poll did not report one ready descriptor" >&2; exit 1; }
fi
# A tick may win the race. Check emission independently of which path detected loss.
if [[ ${AXIS_SWITCH_EVENTS:-} == check ]]; then
    grep -q 'axis_nl_event <-axis_uninit' "$AXIS_SWITCH_TRACE" ||
        { echo "Missing removal notification from axis_uninit" >&2; exit 1; }
fi
