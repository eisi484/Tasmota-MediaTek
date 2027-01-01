// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>

namespace mt7697 {
// Network byte order, in the order of Tasmota's IPAddress1 to IPAddress5.
struct StaticIp { uint32_t ip = 0, gateway = 0, mask = 0, dns1 = 0, dns2 = 0; };

// The gateway must be in the same subnet: the station asks it whether the address works.
inline bool static_ip_valid(const StaticIp& config) {
  const auto host = [](uint32_t n) { return n << 24 | (n & 0xFF00) << 8 | (n >> 8 & 0xFF00) | n >> 24; };
  const auto unicast = [](uint32_t a) { return a >> 24 && a >> 24 != 127 && a >> 24 < 224; };
  const uint32_t ip = host(config.ip), gateway = host(config.gateway), mask = host(config.mask);
  const uint32_t hosts = ~mask;
  if (!mask || hosts < 3 || (hosts & (hosts + 1))) { return false; }  // /1 to /30, contiguous
  const uint32_t both[] = {ip, gateway};
  for (uint32_t address : both) {
    if (!unicast(address) || !(address & hosts) || (address & hosts) == hosts) { return false; }
  }
  return ip != gateway && (ip & mask) == (gateway & mask) &&
         (!config.dns1 || unicast(host(config.dns1))) && (!config.dns2 || unicast(host(config.dns2)));
}
}
