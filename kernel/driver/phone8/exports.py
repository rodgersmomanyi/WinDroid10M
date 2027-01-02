"""exports.py AgHostSvcs.dll: the .def of ours (build.sh), with everything that Windows' own file exports by a name."""
import os
import struct
import sys

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', '..', 'tools'))
from pe import PE  # noqa: E402

OURS = {'GetTaskHostInfo': 'OurGetTaskHostInfo', 'GetTaskInstanceInformation': 'OurGetTaskInstanceInformation'}
image = PE(sys.argv[1])
base, _, count, _, names, ordinals = struct.unpack_from('<IIIIII', image.b, image.off(image.dirs[0][0]) + 16)
print('LIBRARY AgHostSvcs.dll\nEXPORTS')
for i in range(count):
    name = image.cstr(image.u32(names + 4 * i))
    ordinal = base + struct.unpack_from('<H', image.b, image.off(ordinals + 2 * i))[0]
    if name in OURS:
        print(f'    "{name}"="{OURS[name]}" @{ordinal}')
    else:  # DATA: of a function for ARM32 lld sets the lowest bit of the address, which here is that of the text
        print(f'    "{name}"="C:\\Windows\\System32\\AgHostSvcs.{name}" @{ordinal} DATA')
