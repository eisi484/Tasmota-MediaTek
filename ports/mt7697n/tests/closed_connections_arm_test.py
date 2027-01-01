"""Close connections in the linked ARM image, with the SDK's real lwIP heap and lists."""
import argparse
from pathlib import Path
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_HOOK_CODE
from unicorn.arm_const import UC_ARM_REG_LR, UC_ARM_REG_PC, UC_ARM_REG_R0, UC_ARM_REG_R2, UC_ARM_REG_SP

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("elf", type=Path)
args = parser.parse_args()
with args.elf.open("rb") as f:
    elf = ELFFile(f)
    symbols = {s.name: s["st_value"] for s in elf.get_section_by_name(".symtab").iter_symbols()
               if s["st_shndx"] != "SHN_UNDEF"}
    sections = [(s["sh_addr"], s.data()) for s in elf.iter_sections()
                if s["sh_flags"] & 2 and s["sh_type"] != "SHT_NOBITS"]
RELEASE = symbols["_ZN6mt769726release_closed_connectionsEv"]
LIMIT = 16
FRAME = 1664       # PBUF_POOL_BUFSIZE, needed for every received frame
TIME_WAIT = 10
NEXT, STATE = 12, 24  # struct tcp_pcb, layout checked by tcp_diagnostics_test.py
STOP = 0x10000000


class Lamp:
    def __init__(self):
        self.cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        for address, size in [(0x10000000, 0x400000), (0x20000000, 0x40000), (0x100000, 0x10000)]:
            self.cpu.mem_map(address, size)
        for address, data in sections:
            self.cpu.mem_write(address, data)
        self.queued = []
        names = ("sys_mutex_new", "sys_mutex_lock", "sys_mutex_unlock", "sys_arch_protect",
                 "sys_arch_unprotect", "iprintf", "tcpip_callback_with_block")
        self.hooks = {symbols[n] & ~1: n for n in names}
        for address in self.hooks:
            self.cpu.hook_add(UC_HOOK_CODE, self.stub, begin=address, end=address)
        self.call("mem_init")

    def stub(self, cpu, address, size, data):
        name = self.hooks[address]
        assert name != "iprintf", "lwIP assertion failed"
        if name == "tcpip_callback_with_block":
            assert cpu.reg_read(UC_ARM_REG_R2) & 255 == 0, "must not block"
            self.queued.append(cpu.reg_read(UC_ARM_REG_R0))
        cpu.reg_write(UC_ARM_REG_R0, 0)
        cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))

    def call(self, function, argument=0):
        address = symbols[function] if isinstance(function, str) else function
        self.cpu.reg_write(UC_ARM_REG_SP, 0x2003F000)
        self.cpu.reg_write(UC_ARM_REG_LR, STOP | 1)
        self.cpu.reg_write(UC_ARM_REG_R0, argument)
        self.cpu.emu_start(address | 1, STOP, count=200000)
        assert self.cpu.reg_read(UC_ARM_REG_PC) & ~1 == STOP, "function did not return"
        return self.cpu.reg_read(UC_ARM_REG_R0)

    def word(self, address):
        return int.from_bytes(self.cpu.mem_read(address, 4), "little")

    def close_connection(self):
        pcb = self.call("tcp_alloc", 64)
        assert pcb
        self.cpu.mem_write(pcb + STATE, bytes([TIME_WAIT]))
        self.cpu.mem_write(pcb + NEXT, self.word(symbols["tcp_tw_pcbs"]).to_bytes(4, "little"))
        self.cpu.mem_write(symbols["tcp_tw_pcbs"], pcb.to_bytes(4, "little"))
        return pcb

    def receives(self):
        frame = self.call("mem_malloc", FRAME)
        if frame:
            self.call("mem_free", frame)
        return bool(frame)

    def waiting(self):
        found, pcb = [], self.word(symbols["tcp_tw_pcbs"])
        while pcb:
            found.append(pcb)
            pcb = self.word(pcb + NEXT)
        return found


lamp = Lamp()
held = 0
while lamp.receives():
    lamp.close_connection()
    held += 1
    assert held < 400
assert 150 < held < 210, held

lamp = Lamp()
newest = []
for _ in range(1000):
    newest = [lamp.close_connection()] + newest[:LIMIT - 1]
    lamp.call(RELEASE)
    lamp.call(lamp.queued.pop())
    assert not lamp.queued and lamp.receives()
    assert lamp.waiting() == newest
print(f"Linked lwIP: deaf after {held} closed connections without the limit, "
      f"1000 pass with at most {LIMIT} kept")
