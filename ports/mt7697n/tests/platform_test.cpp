// SPDX-License-Identifier: GPL-3.0-or-later
#include "../platform/network.h"
#include "../platform/settings.h"
#include <array>
#include <cassert>
#include <cstdio>
#include <cstring>
#include <string>

using namespace mt7697;
struct FakeNetwork : NetworkDriver {
  bool starts_ok = true, stops_ok = true, connected = false;
  int starts = 0, stops = 0;
  bool start(const char*, const char*) override { ++starts; return starts_ok; }
  bool stop() override { ++stops; connected = false; return stops_ok; }
  bool online() override { return connected; }
  bool recovers_ok = true;
  std::string steps;
  bool recover(RecoveryStep step, const char* ssid, const char*) override {
    assert(ssid[0]);
    steps += static_cast<char>('0' + static_cast<int>(step));
    return recovers_ok;
  }
};
struct FakeStorage : SettingsBackend {
  std::array<uint8_t, kSettingsSize> saved{};
  StorageResult read_result = StorageResult::Missing, write_result = StorageResult::Ok;
  size_t read_size = kSettingsSize;
  bool corrupt_write = false;
  int writes = 0;
  StorageResult read(uint8_t* data, size_t& size) override {
    assert(size == kSettingsSize);
    memcpy(data, saved.data(), saved.size());
    size = read_size;
    return read_result;
  }
  StorageResult write(const uint8_t* data, size_t size) override {
    ++writes;
    if (write_result != StorageResult::Ok) { return write_result; }
    assert(size == saved.size());
    memcpy(saved.data(), data, size);
    if (corrupt_write) { saved[10] ^= 1; }
    read_result = StorageResult::Ok;
    return write_result;
  }
};

int main() {
  FakeNetwork driver;
  Network network(driver);
  assert(!network.begin("", "", 0));
  assert(!network.begin("ssid", "short", 0));
  assert(!network.begin("ssid", "password\n", 0));
  assert(driver.starts == 0);
  assert(network.begin("ssid", "password", 100));
  assert(network.state() == NetworkState::Connecting);
  // The SDK gets two minutes undisturbed, then the steps escalate and repeat.
  network.poll(120099);
  assert(driver.steps.empty() && driver.stops == 0 && driver.starts == 1);
  network.poll(120100);
  assert(driver.steps == "1" && network.error() == NetworkError::TimedOut);
  network.poll(180099);
  assert(driver.steps == "1");
  network.poll(180100);
  assert(driver.steps == "12" && driver.stops == 0);
  network.poll(240100);
  assert(driver.stops == 1 && driver.starts == 2 && network.step() == RecoveryStep::Reconnect);
  driver.recovers_ok = false;  // A failed step does not end the escalation.
  network.poll(300100);
  network.poll(360100);
  assert(driver.steps == "1212" && network.state() == NetworkState::Connecting);
  driver.recovers_ok = true;
  driver.connected = true;
  network.poll(360101);
  assert(network.state() == NetworkState::Online);
  // The step that worked stays readable while online.
  assert(network.step() == RecoveryStep::Radio);
  assert(network.tries(RecoveryStep::Reload) == 2 && network.tries(RecoveryStep::Radio) == 2 &&
         network.tries(RecoveryStep::Reconnect) == 1);
  assert(!network.begin("ssid", "bad", 360102));
  assert(network.state() == NetworkState::Online && driver.connected);
  // A lost link is left to the SDK first, without a stop or start.
  driver.connected = false;
  network.poll(360103);
  assert(network.state() == NetworkState::Connecting && network.step() == RecoveryStep::Wait);
  assert(network.tries(RecoveryStep::Radio) == 0);
  network.poll(480102);
  assert(driver.stops == 1 && driver.starts == 2 && driver.steps == "1212");
  driver.connected = true;
  network.poll(480102);
  assert(network.state() == NetworkState::Online && network.step() == RecoveryStep::Wait);
  assert(network.stop());
  network.poll(1000000);
  assert(driver.starts == 2 && network.state() == NetworkState::Disabled);

  // Unsigned elapsed-time comparisons across millis() wrap.
  assert(network.begin("open", "", UINT32_MAX - 10000));
  network.poll(109998);
  assert(driver.steps == "1212");
  network.poll(109999);
  assert(driver.steps == "12121");
  assert(network.stop());
  driver.starts_ok = false;
  assert(!network.begin("ssid", "password", 20000));
  assert(network.state() == NetworkState::RetryWait && network.error() == NetworkError::StartFailed);
  int attempts = driver.starts;
  network.poll(24999);
  assert(driver.starts == attempts);
  network.poll(25000);
  assert(driver.starts == attempts + 1);
  network.poll(34999);
  assert(driver.starts == attempts + 1);
  network.poll(35000);
  assert(driver.starts == attempts + 2);
  ++attempts;
  // Stop failure is a fault, never silently "disabled".
  driver.stops_ok = false;
  assert(!network.stop());
  assert(network.state() == NetworkState::Fault);
  assert(network.error() == NetworkError::StopFailed);
  network.poll(999999);
  assert(driver.starts == attempts + 1 && network.state() == NetworkState::Fault);
  // An intentional stop that succeeds later ends disabled, without a start.
  driver.stops_ok = true;
  network.poll(1999999);
  assert(driver.starts == attempts + 1 && network.state() == NetworkState::Disabled);
  assert(network.stop());

  // A stop failure during an outage is retried with backoff, then reconnects.
  driver.starts_ok = true;
  driver.connected = false;
  assert(network.begin("ssid", "password", 0));
  attempts = driver.starts;
  driver.stops_ok = false;
  network.poll(120000);
  network.poll(180000);
  network.poll(240000);
  assert(network.state() == NetworkState::Fault && network.error() == NetworkError::StopFailed);
  int stops = driver.stops;
  network.poll(244999);
  assert(driver.stops == stops);
  network.poll(245000);
  assert(driver.stops == stops + 1 && network.state() == NetworkState::Fault);
  network.poll(254999);
  assert(driver.stops == stops + 1);
  driver.stops_ok = true;
  network.poll(255000);
  assert(driver.starts == attempts + 1 && network.state() == NetworkState::Connecting);
  driver.connected = true;
  network.poll(255001);
  assert(network.state() == NetworkState::Online);
  assert(network.stop());

  FakeStorage storage;
  std::array<uint8_t, kSettingsSize> settings;
  settings.fill(0x5a);
  const auto original = settings;
  assert(load_settings(storage, settings.data(), settings.size()) == StorageResult::Missing);
  assert(settings == original);  // Even if a failed backend read scribbled into scratch.
  storage.read_result = StorageResult::Corrupt;
  assert(load_settings(storage, settings.data(), settings.size()) == StorageResult::Corrupt);
  assert(settings == original);
  storage.read_result = StorageResult::Ok;
  storage.read_size = 100;
  assert(load_settings(storage, settings.data(), settings.size()) == StorageResult::InvalidSize);
  assert(settings == original);
  storage.read_size = kSettingsSize;
  assert(save_settings(storage, settings.data(), settings.size()) == StorageResult::Ok);
  settings.fill(0);
  assert(load_settings(storage, settings.data(), settings.size()) == StorageResult::Ok);
  assert(settings == original);
  storage.write_result = StorageResult::NoSpace;
  assert(save_settings(storage, settings.data(), settings.size()) == StorageResult::NoSpace);
  storage.write_result = StorageResult::Ok;
  storage.corrupt_write = true;
  assert(save_settings(storage, settings.data(), settings.size()) == StorageResult::Corrupt);
  const int writes = storage.writes;
  assert(save_settings(storage, settings.data(), 12) == StorageResult::InvalidSize);
  assert(storage.writes == writes);
  puts("Platform tests passed: connection lifecycle, retry, timer wrap, failures, settings preservation and readback.");
}
