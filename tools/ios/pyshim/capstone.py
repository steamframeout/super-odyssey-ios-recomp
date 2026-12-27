"""tools/analyze.py imports capstone for its --census report only, which the phone never runs."""
CS_ARCH_ARM64 = CS_MODE_ARM = 0


class Cs:
    def __init__(self, *a):
        raise RuntimeError('capstone is not part of the iPhone build')
