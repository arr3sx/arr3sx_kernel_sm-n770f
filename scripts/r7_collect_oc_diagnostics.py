"""Host logger. First push scripts/r7_oc_diagnose.sh to /data/local/tmp/r7-oc-diagnose.sh.

Usage: python3 scripts/r7_collect_oc_diagnostics.py [seconds] [bypass: 0|1] [burst|ramp] [margin: 0|-1]
Default: 120 seconds with thermal protection enabled. Requires rooted ADB.
Raw logs stay on the host in the printed temporary directory.
"""

import datetime
import json
from pathlib import Path
import subprocess
import tempfile
import time
import sys
import threading

duration = int(sys.argv[1]) if len(sys.argv) > 1 else 120
bypass = int(sys.argv[2]) if len(sys.argv) > 2 else 0
load_mode = sys.argv[3] if len(sys.argv) > 3 else 'burst'
voltage_margin = int(sys.argv[4]) if len(sys.argv) > 4 else 0
if not (1 <= duration <= 120 and bypass in (0, 1) and
        (not bypass or duration <= 30) and load_mode in ('burst', 'ramp') and
        voltage_margin in (0, -1) and
        (not voltage_margin or (bypass and load_mode == 'ramp'))):
    raise SystemExit('Invalid duration, bypass, load mode or voltage margin')

out = Path(tempfile.mkdtemp(prefix='r7-oc-load-'))
Path('/tmp/r7-oc-last-run-path').write_text(str(out))
print('LOG_DIRECTORY=' + str(out), flush=True)

def capture(name, command, timeout=12):
    try:
        r = subprocess.run(['adb', 'shell', command], capture_output=True,
                           timeout=timeout)
        (out / name).write_bytes(r.stdout + r.stderr)
        return r.returncode
    except subprocess.TimeoutExpired as e:
        (out / name).write_bytes((e.stdout or b'') + (e.stderr or b''))
        return 'timeout'

baseline = ('date; uname -r; cat /proc/sys/kernel/random/boot_id; '
            'cat /proc/uptime; cat /proc/reset_reason; '
            'cat /sys/devices/system/cpu/online; '
            'cat /sys/module/thermal_sys/parameters/performance_bypass; '
            'cat /sys/devices/system/cpu/cpu4/cpufreq/scaling_max_freq; '
            'cat /sys/class/thermal/thermal_zone0/temp; '
            'cat /sys/power/percent_margin/big_margin_percent; '
            'cat /sys/kernel/debug/pm_qos/cluster1_freq_min; '
            'cat /sys/kernel/debug/pm_qos/cluster1_freq_max; '
            'for p in /sys/module/*/parameters/cpu_ocp_limit; do '
            '[ -r "$p" ] && echo "$p=$(cat "$p")"; done; '
            'grep -E "B2-OCP|th120|th140" /proc/interrupts')
capture('before.txt', baseline)
trace_root = '/sys/kernel/debug/tracing/instances/r7_oc_diag'
capture('trace-setup.txt',
    'mkdir ' + trace_root + ' && '
    'echo 1 > ' + trace_root + '/events/power/cpu_frequency/enable && '
    'echo 1 > ' + trace_root + '/events/power/cpu_frequency_limits/enable && '
    'echo 1 > ' + trace_root + '/tracing_on')
telemetry_command = r'''
cpu=/sys/devices/system/cpu/cpu4/cpufreq
regulator=""
for r in /sys/class/regulator/regulator.*; do
    if [ "$(cat "$r/name" 2>/dev/null)" = vdd_cpucl1 ]; then
        regulator=$r/microvolts
        break
    fi
done
i=0
ocp_guard=""
for p in /sys/module/*/parameters/cpu_ocp_limit; do
    [ -r "$p" ] && ocp_guard=$p
done
while [ "$i" -lt 800 ]; do
    read -r uptime rest < /proc/uptime
    echo "independent_sample uptime=$uptime"
    printf 'voltage_margin_percent='; cat /sys/power/percent_margin/big_margin_percent
    if [ -n "$ocp_guard" ]; then
        printf 'cpu_ocp_limit='; cat "$ocp_guard"
    fi
    printf 'cpu_online='; cat /sys/devices/system/cpu/online
    printf 'cpu_khz='; cat "$cpu/cpuinfo_cur_freq"
    if [ -n "$regulator" ]; then
        printf 'cpucl1_uv_readback='; cat "$regulator"
    fi
    printf 'big_mc='; cat /sys/class/thermal/thermal_zone0/temp
    printf 'battery_voltage_now_raw='; cat /sys/class/power_supply/battery/voltage_now
    printf 'battery_current_now_raw='; cat /sys/class/power_supply/battery/current_now
    printf 'battery_status='; cat /sys/class/power_supply/battery/status
    i=$((i+1))
    sleep 0.2
done
'''
streams = []
telemetry_threads = []
host_cutoff = threading.Event()

def relay_telemetry(process, destination):
    for line in process.stdout:
        destination.write(line)
        destination.flush()
        if not bypass or not line.startswith(b'big_mc='):
            continue
        try:
            too_hot = int(line.split(b'=', 1)[1]) >= 85000
        except ValueError:
            continue
        if not too_hot or host_cutoff.is_set():
            continue
        host_cutoff.set()
        print('HOST_TEMPERATURE_CUTOFF=' + line.decode().strip(), flush=True)
        # Independent of the probe's next sysfs read, which may block on ACPM.
        capture('host-cutoff-recovery.txt',
            'echo 0 > /sys/module/thermal_sys/parameters/performance_bypass; '
            'echo -1 > /sys/power/cpufreq_min_limit_wo_boost; '
            'echo 1794000 > /sys/devices/system/cpu/cpu4/cpufreq/scaling_max_freq; '
            'echo 1794000 > /sys/power/cpufreq_max_limit; '
            'echo 0 > /sys/power/percent_margin/big_margin_percent', timeout=4)

for name, cmd in [
    ('kernel-live.txt', ['adb', 'exec-out', 'dmesg', '-w']),
    ('android-crash-system.txt', ['adb', 'logcat', '-b', 'crash', '-b', 'system', '-v', 'epoch']),
    ('frequency-trace.txt', ['adb', 'exec-out', 'cat', trace_root + '/trace_pipe']),
    ('independent-telemetry.txt', ['adb', 'exec-out', 'sh', '-c', telemetry_command]),
]:
    f = (out / name).open('wb')
    if name == 'independent-telemetry.txt':
        p = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
        t = threading.Thread(target=relay_telemetry, args=(p, f), daemon=True)
        t.start()
        telemetry_threads.append(t)
    else:
        p = subprocess.Popen(cmd, stdout=f, stderr=subprocess.STDOUT)
    streams.append((p, f))
time.sleep(3)
started = datetime.datetime.now(datetime.timezone.utc).isoformat()
with (out / 'samples.txt').open('wb') as samples:
    test = subprocess.Popen(['adb', 'exec-out', 'sh', '/data/local/tmp/r7-oc-diagnose.sh', str(duration), str(bypass), load_mode, str(voltage_margin)],
                            stdout=samples, stderr=subprocess.STDOUT)
    deadline = time.monotonic() + duration + 30
    while test.poll() is None and time.monotonic() < deadline:
        time.sleep(10)
        print('TEST_RUNNING sample_log_bytes=' + str((out / 'samples.txt').stat().st_size), flush=True)
    timed_out = test.poll() is None
    if timed_out:
        test.terminate()
        try:
            test.wait(timeout=3)
        except subprocess.TimeoutExpired:
            test.kill()
            test.wait()
    print('TEST_EXIT=' + str(test.returncode), flush=True)

for p, f in streams:
    p.terminate()
    try:
        p.wait(timeout=3)
    except subprocess.TimeoutExpired:
        p.kill()
        p.wait()
for t in telemetry_threads:
    t.join(timeout=6)
for p, f in streams:
    f.close()

try:
    subprocess.run(['adb', 'wait-for-device'], timeout=45, check=True)
    recovery = capture('recovery.txt',
        'echo 0 > /sys/module/thermal_sys/parameters/performance_bypass; '
        'echo -1 > /sys/power/cpufreq_min_limit_wo_boost; '
        'echo 650000 > /sys/devices/system/cpu/cpu4/cpufreq/scaling_min_freq; '
        'echo 1794000 > /sys/devices/system/cpu/cpu4/cpufreq/scaling_max_freq; '
        'echo 1794000 > /sys/power/cpufreq_max_limit; '
        'echo 0 > /sys/power/percent_margin/big_margin_percent; ' + baseline)
    capture('after-dmesg.txt', 'dmesg')
    capture('after-last-kmsg.txt', 'cat /proc/last_kmsg')
    capture('after-reset-info.txt',
        'cat /proc/reset_reason; cat /proc/reset_reason_extra_info; '
        'getprop ro.boot.bootreason; getprop sys.boot.reason; '
        'cat /sys/class/sec/sec_hw_param/extrb_info; '
        'cat /sys/class/sec/sec_hw_param/extra_info; ls /sys/fs/pstore')
    capture('trace-cleanup.txt',
        'if [ -d ' + trace_root + ' ]; then '
        'echo 0 > ' + trace_root + '/tracing_on; '
        'echo 0 > ' + trace_root + '/events/power/cpu_frequency/enable; '
        'echo 0 > ' + trace_root + '/events/power/cpu_frequency_limits/enable; '
        'rmdir ' + trace_root + '; fi')
except (subprocess.TimeoutExpired, subprocess.CalledProcessError):
    recovery = 'device unavailable'
    print('DEVICE_NOT_RECONNECTED', flush=True)

sample_text = (out / 'samples.txt').read_text(errors='replace')
before_lines = (out / 'before.txt').read_text(errors='replace').splitlines()
after_path = out / 'recovery.txt'
after_lines = after_path.read_text(errors='replace').splitlines() if after_path.exists() else []
boot_before = before_lines[2] if len(before_lines) > 2 else None
boot_after = after_lines[2] if len(after_lines) > 2 else None
rebooted = bool(boot_before and boot_after and boot_before != boot_after)
if rebooted:
    outcome = 'rebooted'
elif 'refused warm start' in sample_text:
    outcome = 'warm_start_refused'
elif 'OCP guard fallback latched' in sample_text:
    outcome = 'ocp_guard_fallback'
elif host_cutoff.is_set() or 'diagnostic cutoff' in sample_text:
    outcome = 'temperature_cutoff'
elif 'R7_OC_PROBE completed' in sample_text:
    outcome = 'completed'
else:
    outcome = 'incomplete'

# adb exec-out may exit zero when the device disappears: check markers/boot ID.
meta = dict(started_utc=started, adb_transport_exit=test.returncode,
            host_timeout=timed_out, recovery_status=recovery,
            thermal_bypass_requested=bool(bypass), duration_requested_seconds=duration,
            load_mode=load_mode, boot_id_before=boot_before,
            boot_id_after=boot_after, host_temperature_cutoff=host_cutoff.is_set(),
            voltage_margin_percent=voltage_margin, outcome=outcome)
(out / 'metadata.json').write_text(json.dumps(meta, indent=2) + '\n')
print(json.dumps(meta), flush=True)
print('LOG_DIRECTORY=' + str(out), flush=True)
