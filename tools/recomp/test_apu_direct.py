"""APU registers at constant addresses are runtime calls, not trapped accesses."""
from tools.recomp.translator import _direct_apu


def test_reads_and_writes_become_calls():
    assert _direct_apu("MEM32(-25033992) = edi;") == "recomp_apu_write(0xFE8202F8u, (uint32_t)(edi), 4);"
    assert _direct_apu("edx = MEM32(-25034736);") == "edx = recomp_apu_read(0xFE820010u, 4);"
    assert (_direct_apu("_fa = (uint32_t)(MEM8(-25161728)) & 0xFFu; _fb = (uint32_t)(1) & 0xFFu;")
            == "_fa = (uint32_t)(recomp_apu_read(0xFE801000u, 1)) & 0xFFu; _fb = (uint32_t)(1) & 0xFFu;")
    assert (_direct_apu("MEM32(-25161472) = MEM32(-25161472) | 0x80u; /* or MEM32(-25161472) */")
            == "recomp_apu_write(0xFE801100u, (uint32_t)(recomp_apu_read(0xFE801100u, 4) | 0x80u), 4);"
               " /* or MEM32(-25161472) */")


def test_everything_else_is_left():
    for stmt in ("MEM32(-24772612) = 0;",                       # 0xFE85FFFC: DSP memory
                 "eax = MEM32(-19922944);",                     # 0xFED00000: USB
                 "MEM32(eax + -25034736) = ecx;",
                 "MEM32(-25034736)++;",
                 "MEM32(-25034736) += 1;",
                 "RECOMP_POLL_WAIT(&MEM32(-25034736), 1, 1, 0);",
                 "eax = SMEM8(-25161728);",
                 "eax = ebx; /* MEM32(-25034736) */"):
        assert _direct_apu(stmt) == stmt


def test_a_plain_address_beside_a_register():
    assert (_direct_apu("MEM32(-1000) = MEM32(-25034736);")
            == "MEM32(-1000) = recomp_apu_read(0xFE820010u, 4);")
