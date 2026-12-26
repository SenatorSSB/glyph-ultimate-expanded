"""Check the per-key and timer arithmetic independently of FastLED."""
from pathlib import Path
import subprocess
import tempfile

root = Path(__file__).resolve().parents[1]
with tempfile.TemporaryDirectory() as tmp:
    exe = Path(tmp) / "lighting"
    subprocess.run(["c++", "-std=c++17", "-I", root / "HAL/pico/include",
                    "-x", "c++", "-", "-o", exe], text=True, check=True, input=r"""
#include <cassert>
#include "rgb/KeyLighting.hpp"
using namespace key_lighting;
int main() {
    for (unsigned i = 1; i <= 60; ++i) {
        uint64_t mask = uint64_t(1) << (i-1);
        for (unsigned j = 1; j <= 60; ++j)
            assert(level(mask,j) == (i == j ? 255 : 31));
        assert(level(0,i) == 31 && level(mask | 1,i) == 255);
    }
    assert(pulse(0) == 16 && pulse(UINT32_MAX) == 16);
    assert(pulse(1u << 21) == 255);
    for (unsigned i = 1; i < 256; ++i) {
        assert(pulse(i << 13) >= pulse((i-1) << 13));
        assert(pulse(i << 13) == pulse((511-i) << 13));
    }
}
""")
    subprocess.run([exe], check=True)
