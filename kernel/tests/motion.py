"""Print a shell fixture for a separate test drive prepared with vm.sh and tests/build.sh.

Run with python3 kernel/tests/motion.py | adb -s "$SERIAL" shell -T sh.
It never requests physical sensors. Use the same DIR and WINROOT as vm.sh.
"""

import os
import shlex
import struct


# Timings are supplied by the test itself. Android uses SI units and [w, x, y, z]
# for the quaternion after getQuaternionFromVector. No physical sensors are used.
def bits(value):
    return struct.unpack("<i", struct.pack("<f", value))[0]


def fixture():
    absent = (0, 0, -1)
    sensors = [(bits(20), bits(.002), 10000), absent, absent, (bits(1), bits(.001), 10000)] + [absent]*5
    inventory = "M have " + " ".join(str(v) for s in sensors for v in s)

    def sample(i, values, age=0):
        return f"M {i} {age} 3 " + " ".join(str(bits(v)) for v in values)

    up = sample(0, [0, 0, 9.80665, 0])
    steps = {
        "stale": [sample(0, [0, 0, 1, 0], 1000001), sample(0, [0, 0, float("nan"), 0])],
        "faceup": [up],
        "resume": ["M clear", up],
        "identity": [sample(3, [1, 0, 0, 0])],
        "reverse": [sample(3, [-1, 0, 0, 0])],
        "turn": [sample(3, [2**-.5, 0, 0, 2**-.5])],
        "off": ["M off", inventory, up],
    }
    cases = "\n".join(f'    "fixture {name}") printf "%s\\n" {shlex.join(rows)} >> "$POCKETNT_INPUT" ;;'
                      for name, rows in steps.items())
    return inventory, cases


if __name__ == "__main__":
    inventory, cases = fixture()
    directory = shlex.quote(os.environ.get("DIR", "/data/local/tmp/kernel"))
    root = shlex.quote(os.environ.get("WINROOT", "core"))
    print(f"""set -eu
cd {directory}
tmp=$(mktemp -d ./motion.XXXXXX)
trap 'rm -f "$tmp/input" "$tmp/status" "$tmp/log"; rmdir "$tmp"' EXIT
export POCKETNT_INPUT="$PWD/$tmp/input"
run() {{
    printf '%s\\n' '{inventory}' > "$POCKETNT_INPUT"
    timeout 30 ./pocketnt --root {root} --no-console --acp 1252 --log "$tmp/log" "C:\\\\t\\\\$1.exe"
}}
run motionsensor
# Only the fixed markers below can request data. Other output is passed through.
( run motionread && echo 0 > "$tmp/status" || echo 1 > "$tmp/status" ) |
while IFS= read -r line; do
    case "$line" in
{cases}
    *) printf '%s\\n' "$line" ;;
    esac
done
test "$(cat "$tmp/status")" = 0""")
