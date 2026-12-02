#!/usr/bin/env bash

check_chrony_hwtimestamp() {
    local iface="$1"

    # 1. Verify argument and required binaries
    if [[ -z "$iface" ]]; then
        echo "Error: Network interface name required (e.g., check_chrony_hwtimestamp eth0)." >&2
        return 2
    fi

    for cmd in chronyd ethtool; do
        if ! command -v "$cmd" &>/dev/null; then
            echo "Error: '$cmd' is not installed or not in PATH." >&2
            return 2
        fi
    done

    # 2. Fetch ethtool timestamping parameters
    local ts_info
    if ! ts_info=$(ethtool -T "$iface" 2>/dev/null); then
        echo "Error: Unable to query timestamping capabilities for interface '$iface'." >&2
        return 2
    fi

    # 3. Verify mandatory hardware capabilities
    local required_caps=("hardware-transmit" "hardware-receive" "hardware-raw-clock")
    local missing_caps=()

    for cap in "${required_caps[@]}"; do
        if ! grep -qw "$cap" <<< "$ts_info"; then
            missing_caps+=("$cap")
        fi
    done

    if (( ${#missing_caps[@]} > 0 )); then
        echo "Unsupported on $iface: Missing capabilities: ${missing_caps[*]}"
        return 1
    fi

    # 4. Verify a valid PTP Hardware Clock index exists (not 'none')
    if grep -Eq "PTP Hardware Clock:\s*none" <<< "$ts_info"; then
        echo "Unsupported on $iface: No PTP Hardware Clock available."
        return 1
    fi

    # 5. Verify Hardware Receive Filter Mode includes 'all' or 'ntp' (required by chrony)
    local rx_filters
    rx_filters=$(awk '/Hardware Receive Filter Modes:/{flag=1; next} /^[^[:space:]]/{flag=0} flag' <<< "$ts_info")
    if ! grep -Eqw "(all|ntp)" <<< "$rx_filters"; then
        echo "Unsupported on $iface: Receive filter does not support 'all' or 'ntp'."
        return 1
    fi

    echo "Supported: chrony hardware timestamping is fully supported on $iface."
    return 0
}

if check_chrony_hwtimestamp "eth0"; then
    #echo "hwtimestamp eth0" >> /etc/chrony.conf
    #systemctl restart chronyd
    echo "Chrony is supported in eth0"
else
    echo "Chrony is not supported in eth0"
fi

if check_chrony_hwtimestamp "eth1"; then
    #echo "hwtimestamp eth1" >> /etc/chrony.conf
    #systemctl restart chronyd
    echo "Chrony is supported in eth1"
else
    echo "Chrony is not supported in eth1"
fi

