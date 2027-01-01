"""Run the linked station code and the SDK's real lwIP against a simulated router.

Checks that a wrong static address cannot keep the lamp off the network: it must take
a DHCP lease instead. Only the radio, the RTOS and the clock are substituted."""
import argparse
import random
import struct
from pathlib import Path
from elftools.elf.elffile import ELFFile
from unicorn import Uc, UC_ARCH_ARM, UC_MODE_THUMB, UC_MODE_MCLASS, UC_HOOK_CODE
from unicorn.arm_const import *

parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("elf", type=Path)
args = parser.parse_args()
with args.elf.open("rb") as f:
    elf = ELFFile(f)
    symbols = {s.name: s["st_value"] for s in elf.get_section_by_name(".symtab").iter_symbols()
               if s["st_shndx"] != "SHN_UNDEF"}
    sections = [(s["sh_addr"], s.data()) for s in elf.iter_sections()
                if s["sh_flags"] & 2 and s["sh_type"] != "SHT_NOBITS"]


def find(part):
    names = [n for n in symbols if part in n and n.startswith("_ZN6mt7697")]
    assert len(names) == 1, (part, names)
    return symbols[names[0]]


STOP, CODE, DATA, STACK = 0x10000000, 0x20030000, 0x20031000, 0x2003F000
NETIF = DATA
# struct netif and struct pbuf, layout checked by tcp_diagnostics_test.py for netif
N_IP, N_MASK, N_GW, N_OUTPUT, N_LINKOUTPUT, N_MTU, N_HWLEN, N_HWADDR, N_FLAGS = 4, 8, 12, 20, 24, 44, 46, 47, 53
MAC, ROUTER_MAC = bytes.fromhex("020000000050"), bytes.fromhex("020000000001")
BROADCAST = b"\xff" * 6


def ip(text):
    return bytes(int(n) for n in text.split("."))


def checksum(data):
    total = sum(struct.unpack("!%dH" % (len(data) // 2), data))
    while total >> 16:
        total = (total & 0xFFFF) + (total >> 16)
    return ~total & 0xFFFF


class Router:
    def __init__(self, address="192.0.2.1", lease="192.0.2.77", dhcp=True):
        self.address, self.lease, self.dhcp = ip(address), ip(lease), dhcp
        self.arp_requests, self.dhcp_messages = [], []

    def receive(self, frame):
        kind = frame[12:14]
        if kind == b"\x08\x06" and frame[20:22] == b"\0\1":
            sender, target = frame[28:32], frame[38:42]
            self.arp_requests.append((sender, target))
            if target == self.address:
                arp = b"\0\1\x08\0\6\4\0\2" + ROUTER_MAC + self.address + frame[22:28] + sender
                return MAC + ROUTER_MAC + b"\x08\x06" + arp + bytes(18)
        if kind == b"\x08\0" and frame[23] == 17 and frame[36:38] == b"\0\x43":
            request, options = frame[42:], {}
            data = request[240:]
            while data and data[0] != 255:
                if not data[0]:
                    data = data[1:]
                    continue
                options[data[0]] = data[2:2 + data[1]]
                data = data[2 + data[1]:]
            kind = options[53][0]
            self.dhcp_messages.append(kind)
            if self.dhcp and kind in (1, 3):
                reply = (b"\2\1\6\0" + request[4:8] + bytes(8) + self.lease + self.address + bytes(4) +
                         MAC + bytes(10 + 192) + b"\x63\x82\x53\x63" +
                         bytes([53, 1, 2 if kind == 1 else 5]) + b"\x36\4" + self.address +
                         b"\x33\4" + struct.pack("!I", 86400) + b"\1\4" + ip("255.255.255.0") +
                         b"\3\4" + self.address + b"\6\4" + self.address + b"\xff")
                udp = struct.pack("!4H", 67, 68, 8 + len(reply), 0) + reply
                head = struct.pack("!BBHHHBBH", 0x45, 0, 20 + len(udp), 0, 0, 64, 17, 0) + self.address + self.lease
                head = head[:10] + struct.pack("!H", checksum(head)) + head[12:]
                return MAC + ROUTER_MAC + b"\x08\0" + head + udp
        return None


class Lamp:
    def __init__(self, router):
        self.router, self.now, self.link, self.ready, self.inbox = router, 1000, 0, 0, []
        self.cpu = cpu = Uc(UC_ARCH_ARM, UC_MODE_THUMB | UC_MODE_MCLASS)
        for address, size in [(0x10000000, 0x400000), (0x20000000, 0x40000), (0x100000, 0x10000),
                              (0xE000E000, 0x1000)]:
            cpu.mem_map(address, size)
        for address, data in sections:
            cpu.mem_write(address, data)
        # tcpip_callback: run the function here, then return ERR_OK.
        cpu.mem_write(CODE, bytes.fromhex("10b5034608469847002010bd"))
        cpu.mem_write(CODE + 0x100, bytes.fromhex("7047") * 8)
        self.hooks = {}
        zero = ("sys_mutex_new", "sys_mutex_lock", "sys_mutex_unlock", "sys_arch_protect", "sys_arch_unprotect",
                "sys_sem_new", "sys_sem_signal", "sys_sem_free", "sys_arch_sem_wait", "sys_timeout",
                "sys_timeout_add", "sys_init", "tcp_timer_needed", "wifi_config_set_ip_mode",
                "wifi_connection_disconnect_ap", "wifi_config_reload_setting")
        for name in zero:
            if name in symbols:
                self.hook(symbols[name], lambda: 0)
        # Only in a --network-trace build: the log and the radio details in it.
        for name in symbols:
            if "network_trace_printf" in name or name in ("wifi_config_get_bssid", "wifi_config_get_channel", "wifi_config_get_rx_filter",):
                self.hook(symbols[name], lambda: 0)
        for name in ("millis", "variant_millis", "sys_now"):
            self.hook(symbols[name], lambda: self.now)
        for name in ("iprintf", "printf", "abort"):
            if name in symbols:
                self.hook(symbols[name], self.failed)
        self.hook(symbols["rand"], lambda: 0x1234567)
        self.hook(symbols["wifi_ready"], lambda: 1)
        self.hook(symbols["netif_find_by_type"], lambda: NETIF)
        self.hook(symbols["wifi_connection_get_link_status"], lambda: self.store(self.link))
        self.hook(symbols["wifi_config_get_opmode"], lambda: self.store(1))
        self.hook(symbols["wifi_connection_inform_ip_ready"], self.inform)
        self.hook(find("configure_station"), lambda: 1)
        self.hook(CODE + 0x100, lambda: 0)       # netif init
        self.hook(CODE + 0x102, self.transmit)   # linkoutput
        cpu.hook_add(UC_HOOK_CODE, self.callback, begin=symbols["tcpip_callback_with_block"] & ~1,
                     end=symbols["tcpip_callback_with_block"] & ~1)
        self.call("lwip_init")
        cpu.mem_write(NETIF, bytes(76))
        cpu.mem_write(NETIF + 0x80, bytes(4))
        any_ip = NETIF + 0x80
        assert self.call("netif_add", NETIF, any_ip, any_ip, any_ip, 0, CODE + 0x101, symbols["ethernet_input"])
        self.word(NETIF + N_OUTPUT, symbols["etharp_output"])
        self.word(NETIF + N_LINKOUTPUT, CODE + 0x103)
        cpu.mem_write(NETIF + N_MTU, struct.pack("<H", 1500))
        cpu.mem_write(NETIF + N_HWLEN, b"\6" + MAC)
        flags = cpu.mem_read(NETIF + N_FLAGS, 1)[0]
        cpu.mem_write(NETIF + N_FLAGS, bytes([flags | 2 | 8 | 0x10 | 0x20 | 0x40]))  # broadcast, DHCP, ARP
        cpu.mem_write(DATA + 0x200, b"router\0\0password\0")

    def failed(self):
        raise AssertionError("firmware assertion: " + self.text(self.cpu.reg_read(UC_ARM_REG_R0)))

    def text(self, address):
        return bytes(self.cpu.mem_read(address, 80)).split(b"\0")[0].decode(errors="replace")

    def hook(self, address, function):
        def stub(cpu, *_):
            cpu.reg_write(UC_ARM_REG_R0, function() & 0xFFFFFFFF)
            cpu.reg_write(UC_ARM_REG_PC, cpu.reg_read(UC_ARM_REG_LR))
        self.cpu.hook_add(UC_HOOK_CODE, stub, begin=address & ~1, end=address & ~1)

    def callback(self, cpu, *_):
        cpu.reg_write(UC_ARM_REG_PC, CODE | 1)

    def store(self, value):
        self.cpu.mem_write(self.cpu.reg_read(UC_ARM_REG_R0), bytes([value]))
        return 0

    def inform(self):
        self.ready += 1
        return 0

    def transmit(self):
        pbuf, frame = self.cpu.reg_read(UC_ARM_REG_R1), b""
        while pbuf:
            following, payload, _, length = struct.unpack("<IIHH", self.cpu.mem_read(pbuf, 12))
            frame += bytes(self.cpu.mem_read(payload, length))
            pbuf = following
        reply = self.router.receive(frame) if self.link else None
        if reply:
            self.inbox.append(reply)
        return 0

    def call(self, function, *arguments):
        address = symbols[function] if isinstance(function, str) else function
        cpu = self.cpu
        cpu.mem_write(STACK, b"".join(struct.pack("<I", a) for a in arguments[4:]))
        for register, value in zip((UC_ARM_REG_R0, UC_ARM_REG_R1, UC_ARM_REG_R2, UC_ARM_REG_R3), arguments):
            cpu.reg_write(register, value)
        cpu.reg_write(UC_ARM_REG_SP, STACK)
        cpu.reg_write(UC_ARM_REG_LR, STOP | 1)
        cpu.emu_start(address | 1, STOP, count=2000000)
        assert cpu.reg_read(UC_ARM_REG_PC) & ~1 == STOP, "function did not return"
        return cpu.reg_read(UC_ARM_REG_R0)

    def word(self, address, value=None):
        if value is not None:
            self.cpu.mem_write(address, struct.pack("<I", value))
        return struct.unpack("<I", self.cpu.mem_read(address, 4))[0]

    def deliver(self):
        while self.inbox:
            frame = self.inbox.pop(0)
            pbuf = self.call("pbuf_alloc", 4, len(frame), 3)  # PBUF_RAW, PBUF_POOL
            assert pbuf
            self.cpu.mem_write(self.word(pbuf + 4), frame)
            self.call(find("station_frame_received"))
            self.call("ethernet_input", pbuf, NETIF)

    def seconds(self, count):
        """Tasmota polls the station once per second; lwIP's timers run in between."""
        online = False
        for _ in range(count):
            for half in range(2):
                self.now += 500
                self.call("dhcp_fine_tmr")
                self.deliver()
            if self.now // 1000 % 5 == 0:
                self.call("etharp_tmr")
            if self.now // 1000 % 60 == 0:
                self.call("dhcp_coarse_tmr")
            online = bool(self.call(find("station_online")) & 255)
            self.deliver()
        return online

    def until_online(self, limit):
        for second in range(1, limit + 1):
            if self.seconds(1):
                return second
        raise AssertionError("not online after %d seconds" % limit)

    def start(self, *addresses):
        config = b"".join(ip(a) for a in addresses) or bytes(20)
        self.cpu.mem_write(DATA + 0x100, config.ljust(20, b"\0"))
        self.call(find("station_set_static_ip"), DATA + 0x100)
        assert self.call(find("station_startEPKc"), DATA + 0x200, DATA + 0x208) & 255
        self.link = 1

    def address(self):
        return ".".join(str(b) for b in self.cpu.mem_read(NETIF + N_IP, 4))

    def dns(self):
        servers = [self.call(find("station_dns_server"), i) for i in range(2)]
        return [".".join(str(b) for b in struct.pack("<I", s)) for s in servers]

    def heap(self):
        return struct.unpack("<H", self.cpu.mem_read(symbols["lwip_stats"] + 172, 2))[0]


GOOD = ("192.0.2.50", "192.0.2.1", "255.255.255.0", "192.0.2.1", "0.0.0.0")
# DHCP as before.
lamp = Lamp(Router())
lamp.start()
dhcp_time = lamp.until_online(30)
assert lamp.address() == "192.0.2.77" and lamp.router.dhcp_messages[:2] == [1, 3] and lamp.ready == 1

# A working static address, without any DHCP message, also after the link was lost.
lamp = Lamp(Router())
lamp.start(*GOOD)
static_time = lamp.until_online(5)
assert lamp.address() == GOOD[0] and not lamp.router.dhcp_messages and lamp.ready == 1
assert lamp.router.arp_requests[-1] == (ip(GOOD[0]), ip(GOOD[1]))
assert lamp.seconds(300)
lamp.link = 0
assert not lamp.seconds(5) and lamp.address() == "0.0.0.0"
lamp.link = 1
lamp.until_online(5)
assert lamp.address() == GOOD[0] and not lamp.router.dhcp_messages

# Wrong settings: the lamp must take a lease and stay online with it.
WRONG = {
    "unused gateway": ("192.0.2.50", "192.0.2.99", "255.255.255.0", "192.0.2.99", "192.0.2.98"),
    "other network": ("198.51.100.50", "198.51.100.1", "255.255.255.0", "198.51.100.1", "0.0.0.0"),
    "gateway outside the subnet": ("192.0.2.50", "198.51.100.1", "255.255.255.0", "0.0.0.0", "0.0.0.0"),
    "no gateway": ("192.0.2.50", "0.0.0.0", "255.255.255.0", "0.0.0.0", "0.0.0.0"),
    "wrong mask": ("192.0.2.50", "192.0.2.1", "255.0.255.0", "0.0.0.0", "0.0.0.0"),
}
slowest = 0
for name, config in WRONG.items():
    lamp = Lamp(Router())
    lamp.start(*config)
    taken = lamp.until_online(60)
    slowest = max(slowest, taken)
    assert lamp.address() == "192.0.2.77", (name, lamp.address())
    assert lamp.seconds(200) and lamp.address() == "192.0.2.77", name
    assert lamp.dns() == ["192.0.2.1", "0.0.0.0"], (name, lamp.dns())  # the router offers one server

# DHCP fails too at first: the client keeps asking and recovers.
lamp = Lamp(Router(dhcp=False))
lamp.start(*WRONG["unused gateway"])
assert not lamp.seconds(90) and len(lamp.router.dhcp_messages) >= 3
lamp.router.dhcp = True
lamp.until_online(70)

# Repeated associations neither lose memory nor get stuck.
lamp = Lamp(Router())
lamp.start(*WRONG["unused gateway"])
used = []
for _ in range(8):
    lamp.link = 1
    lamp.until_online(60)
    assert lamp.address() == "192.0.2.77"
    lamp.link = 0
    assert not lamp.seconds(3)
    used.append(lamp.heap())
assert used[-1] <= used[1], used
# The router's address becomes valid: the static address is used at the next association.
lamp.router.address = ip("192.0.2.99")
lamp.link = 1
lamp.until_online(5)
assert lamp.address() == "192.0.2.50"
# Random outages and router changes: always back online, with the static address only
# when its gateway really answers.
chance = random.Random(7697)
fallbacks = 0
for _ in range(6):
    config = chance.choice([GOOD, *WRONG.values()])
    lamp = Lamp(Router())
    lamp.start(*config)
    for _ in range(25):
        lamp.link = 0
        assert not lamp.seconds(chance.randint(1, 4))
        lamp.router.address = ip(chance.choice(["192.0.2.1", "192.0.2.99", "198.51.100.1"]))
        lamp.link = 1
        lamp.seconds(chance.randint(0, 40))
        lamp.until_online(60)
        usable = config in (GOOD, WRONG["unused gateway"], WRONG["other network"])
        works = usable and lamp.router.address == ip(config[1])
        assert lamp.address() == (config[0] if works else "192.0.2.77"), (config, lamp.router.address)
        fallbacks += not works
assert fallbacks > 50
print(f"Linked station with real lwIP: DHCP {dhcp_time} s, static address {static_time} s, "
      f"{len(WRONG)} wrong settings recovered by DHCP within {slowest} s")
