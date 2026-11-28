#!/system/bin/sh
# Run on the rooted r7 through ADB, with host-side logging already active.
set -u
DURATION=${1:-120}
BYPASS=${2:-0}
LOAD_MODE=${3:-burst}
VOLT_MARGIN=${4:-0}
case "$DURATION" in
    ''|*[!0-9]*) echo "Duration must be seconds" >&2; exit 2 ;;
esac
[ "$DURATION" -ge 1 ] && [ "$DURATION" -le 120 ] || exit 2
case "$BYPASS" in 0|1) ;; *) exit 2 ;; esac
[ "$BYPASS" -eq 0 ] || [ "$DURATION" -le 30 ] || exit 2
case "$LOAD_MODE" in burst|ramp) ;; *) exit 2 ;; esac
case "$VOLT_MARGIN" in 0|-1) ;; *) exit 2 ;; esac
if [ "$VOLT_MARGIN" -ne 0 ]; then
    [ "$BYPASS" -eq 1 ] && [ "$LOAD_MODE" = ramp ] || exit 2
fi
CPU=/sys/devices/system/cpu/cpu4/cpufreq
PIDS=""
WORKERS=0

stage() {
    echo "R7_OC_STAGE $1"
    if [ -w /dev/kmsg ]; then
        echo "<6>R7_OC_STAGE $1" > /dev/kmsg
    fi
    if [ -w /sys/kernel/debug/tracing/instances/r7_oc_diag/trace_marker ]; then
        echo "R7_OC_STAGE $1" > /sys/kernel/debug/tracing/instances/r7_oc_diag/trace_marker
    fi
}

start_worker() {
    stage "before_worker_$1"
    taskset "$1" sh -c 'while :; do :; done' &
    PIDS="$PIDS $!"
    WORKERS=$((WORKERS+1))
    stage "after_worker_$1 workers=$WORKERS"
}

cleanup() {
    trap - EXIT HUP INT TERM
    for pid in $PIDS; do kill "$pid" 2>/dev/null; done
    echo 0 > /sys/module/thermal_sys/parameters/performance_bypass
    echo -1 > /sys/power/cpufreq_min_limit_wo_boost
    echo 650000 > "$CPU/scaling_min_freq"
    echo 1794000 > "$CPU/scaling_max_freq"
    echo 1794000 > /sys/power/cpufreq_max_limit
    echo 0 > /sys/power/percent_margin/big_margin_percent
    echo 'R7_OC_PROBE cleanup: thermal enabled, max 1794000'
}
trap cleanup EXIT
trap 'exit 130' HUP INT TERM

echo 0 > /sys/module/thermal_sys/parameters/performance_bypass
if [ "$BYPASS" -eq 1 ]; then
    INITIAL_TEMP=$(cat /sys/class/thermal/thermal_zone0/temp)
    [ "$INITIAL_TEMP" -le 55000 ] || {
        echo "R7_OC_PROBE refused warm start: $INITIAL_TEMP"; exit 2;
    }
fi
REGULATOR=""
OCP_GUARD_LIMIT=""
for p in /sys/module/*/parameters/cpu_ocp_limit; do
    [ -r "$p" ] && OCP_GUARD_LIMIT=$p
done
for r in /sys/class/regulator/regulator.*; do
    if [ "$(cat "$r/name" 2>/dev/null)" = vdd_cpucl1 ]; then
        REGULATOR=$r/microvolts
        break
    fi
done
read -r START REST < /proc/uptime
START=${START%%.*}
echo "R7_OC_PROBE begin: requested 2860000, mode=$LOAD_MODE, bypass=$BYPASS, margin=$VOLT_MARGIN"
if [ "$VOLT_MARGIN" -ne 0 ]; then
    # Apply the qualified small margin while still at the lower frequency.
    echo -1 > /sys/power/cpufreq_min_limit_wo_boost
    echo 1794000 > /sys/power/cpufreq_max_limit
    echo 1794000 > "$CPU/scaling_max_freq"
fi
stage before_voltage_margin
echo "$VOLT_MARGIN" > /sys/power/percent_margin/big_margin_percent
stage after_voltage_margin
stage before_bypass
echo "$BYPASS" > /sys/module/thermal_sys/parameters/performance_bypass
stage after_bypass
stage before_power_max
echo 2860000 > /sys/power/cpufreq_max_limit
stage after_power_max
stage before_policy_max
echo 2860000 > "$CPU/scaling_max_freq"
stage after_policy_max
stage before_qos_floor
echo 2860000 > /sys/power/cpufreq_min_limit_wo_boost
stage after_qos_floor

if [ "$LOAD_MODE" = burst ]; then
    for mask in 10 20 40 80; do start_worker "$mask"; done
    stage all_workers_started
fi
while :; do
    read -r NOW REST < /proc/uptime
    ELAPSED=$((${NOW%%.*} - START))
    [ "$ELAPSED" -lt "$DURATION" ] || break
    echo "sample elapsed=$ELAPSED uptime=$NOW workers=$WORKERS"
    printf 'voltage_margin_percent='; cat /sys/power/percent_margin/big_margin_percent
    if [ -n "$OCP_GUARD_LIMIT" ]; then
        LIMIT=$(cat "$OCP_GUARD_LIMIT")
        echo "cpu_ocp_limit=$LIMIT"
        if [ "$LIMIT" -gt 0 ]; then
            echo 'R7_OC_PROBE stopped: OCP guard fallback latched'
            printf 'current_after_ocp='; cat "$CPU/cpuinfo_cur_freq"
            break
        fi
    fi
    if [ -n "$REGULATOR" ]; then
        printf 'cpucl1_regulator_readback_uv='; cat "$REGULATOR"
    fi
    printf 'cpu_online='; cat /sys/devices/system/cpu/online
    TEMP=$(cat /sys/class/thermal/thermal_zone0/temp)
    echo "guard_temperature=$TEMP"
    if [ "$BYPASS" -eq 1 ] && [ "$TEMP" -ge 85000 ]; then
        echo 'R7_OC_PROBE stopped: 85 C diagnostic cutoff'
        break
    fi
    for key in cpuinfo_cur_freq scaling_cur_freq scaling_min_freq scaling_max_freq; do
        printf '%s=' "$key"; cat "$CPU/$key"
    done
    printf 'qos_floor='; cat /sys/power/cpufreq_min_limit_wo_boost
    printf 'thermal_bypass='; cat /sys/module/thermal_sys/parameters/performance_bypass
    for z in 0 1 2 5; do
        printf 'thermal_zone%s=' "$z"
        cat "/sys/class/thermal/thermal_zone$z/temp"
    done
    for c in /sys/class/thermal/thermal_zone0/cdev[0-9]*; do
        [ -r "$c/cur_state" ] || continue
        printf '%s=' "$c"; cat "$c/cur_state"
    done
    grep -E 'B2-OCP|th120C|th140C' /proc/interrupts
    if [ "$LOAD_MODE" = ramp ] && [ "$WORKERS" -lt 4 ] &&
       [ "$ELAPSED" -ge $(((WORKERS+1)*5)) ]; then
        case "$WORKERS" in
            0) start_worker 10 ;;
            1) start_worker 20 ;;
            2) start_worker 40 ;;
            3) start_worker 80 ;;
        esac
    fi
    sleep 0.5
done
echo 'R7_OC_PROBE completed'
