// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
#include <stdint.h>

namespace mt7697 {
// The SDK can keep reporting an association, and the lease stays valid, while no
// traffic passes any more. Frames addressed to this station prove the connection;
// without any, the gateway is asked by ARP, which it always answers by unicast.
constexpr uint32_t kSilenceProbeMs = 10000;
constexpr uint32_t kSilenceLimitMs = 60000;
constexpr unsigned kSilenceProbes = 4;

class SilenceWatch {
 public:
  void reset(uint32_t now, uint32_t frames) {
    frames_ = frames; heard_ = probed_ = now; probes_ = 0;
  }
  // Returns true when a probe is due.
  bool poll(uint32_t now, uint32_t frames) {
    if (frames != frames_) { reset(now, frames); }
    return now - probed_ >= kSilenceProbeMs;
  }
  // Counts attempts, as sending may fail for the same reason.
  void probed(uint32_t now) {
    probed_ = now;
    if (probes_ < kSilenceProbes) { ++probes_; }
  }
  bool silent(uint32_t now) {
    // Latched by the probes: a wrapped clock cannot end the silence.
    if (probes_ < kSilenceProbes || now - heard_ < kSilenceLimitMs) { return false; }
    heard_ = now - kSilenceLimitMs;
    return true;
  }

 private:
  uint32_t frames_ = 0, heard_ = 0, probed_ = 0;
  unsigned probes_ = 0;
};
}
