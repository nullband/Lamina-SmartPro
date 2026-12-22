#!/bin/sh
# Lamina (iOS version) for Knulli handhelds. Put this file and the "lamina_ios" folder in /userdata/roms/ports/
APP=/userdata/roms/ports/lamina_ios
cd "$APP" || exit 1
LOG="$APP/lamina_ios.log"
( echo "=== $(date) ===" >> "$LOG" ) 2>/dev/null || LOG=/tmp/lamina_ios.log
mkdir -p "$APP/songs" 2>> "$LOG"
# keep the CPU clock up while it runs: at idle the handheld drops to 408 MHz and a note arriving then can miss its audio deadline (heard as a click)
GOV=/sys/devices/system/cpu/cpu0/cpufreq/scaling_governor
OLDGOV=$(cat $GOV 2>/dev/null)
for g in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do echo performance > "$g" 2>/dev/null; done
./lamina >> "$LOG" 2>&1
rc=$?
for g in /sys/devices/system/cpu/cpu*/cpufreq/scaling_governor; do echo "${OLDGOV:-schedutil}" > "$g" 2>/dev/null; done
if [ $rc -eq 126 ] || [ $rc -eq 127 ]; then
  echo "running from /tmp (exit $rc)" >> "$LOG"
  cp "$APP/lamina" /tmp/lamina_ios_bin && chmod +x /tmp/lamina_ios_bin && /tmp/lamina_ios_bin >> "$LOG" 2>&1
fi
