"""tools/gen.py on the phone (ios/builder/builder.cpp odb_generate): argv[1] is the log, the rest is gen.py's.

The generated code is the same as on a PC. What differs is memory: gen.py keeps every lifted instruction of a module
(millions of small objects, gigabytes) from its scan to its output; here the oldest go and are lifted again.
"""
import sys

log = open(sys.argv[1], 'w', buffering=1)
sys.stdout = sys.stderr = log
del sys.argv[1]
if '--simd' not in sys.argv:  # (gen.py goes by platform.machine(), a device name like iPhone19,1 here)
    sys.argv += ['--simd', 'asm']

import gen  # noqa: E402


class Bounded(dict):
    LIMIT = 300_000

    def __setitem__(self, k, v):
        if len(self) >= self.LIMIT:
            self.clear()
        dict.__setitem__(self, k, v)


init = gen.Module.__init__


def bounded_init(self, *a, **kw):
    init(self, *a, **kw)
    self.cache = Bounded()


gen.Module.__init__ = bounded_init
try:
    gen.main()
except MemoryError:
    print('out of memory')
    sys.exit(1)
except SystemExit:
    raise
except BaseException:
    import traceback
    traceback.print_exc()
    sys.exit(1)
