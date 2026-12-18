// SPDX-License-Identifier: GPL-3.0-or-later
#include "outage_record.h"
#include <string.h>

// NOLOAD region below the boot record, outside stack and startup clearing.
extern "C" {
__attribute__((section(".outage_retained"), used)) volatile uint32_t mt7697_outage_record[16];
}
namespace mt7697 {
namespace {
constexpr uint32_t magic = 0x3154554F;  // "OUT1", format version.
constexpr unsigned words = sizeof(OutageRecord) / 4;
static_assert(sizeof(OutageRecord) % 4 == 0 && words <= 14, "Outage record exceeds retained SRAM");
uint32_t checksum(const uint32_t* data) {
  uint32_t sum = magic;
  for (unsigned i = 0; i < words; ++i) sum = ((sum << 5) | (sum >> 27)) ^ data[i];
  return ~sum;
}
}
void save_outage(const OutageRecord& record) {
  uint32_t data[words];
  memcpy(data, &record, sizeof(data));
  mt7697_outage_record[0] = 0;  // Commit the signature last.
  mt7697_outage_record[1] = checksum(data);
  for (unsigned i = 0; i < words; ++i) mt7697_outage_record[2 + i] = data[i];
  __sync_synchronize();
  mt7697_outage_record[0] = magic;
  __sync_synchronize();
}
bool load_outage(OutageRecord& record) {
  uint32_t data[words];
  for (unsigned i = 0; i < words; ++i) data[i] = mt7697_outage_record[2 + i];
  if (mt7697_outage_record[0] != magic || mt7697_outage_record[1] != checksum(data)) return false;
  memcpy(static_cast<void*>(&record), data, sizeof(data));
  return true;
}
}
