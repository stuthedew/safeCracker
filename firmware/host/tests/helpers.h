// Shared test fixture: the simulated robot with the simulator's settings.
#pragma once
#include <ArduinoJson.h>
#include <gtest/gtest.h>

#include <memory>
#include <string>

#include "sim.h"

namespace test {

struct Rig {
  explicit Rig(const sim::LockParams& p = sim::LockParams(), bool preset = true)
      : world(std::make_unique<sim::World>(p)) {
    if (preset) {
      sim::presetSettings(world->store, p.wheelPack.has_value());
    }
  }
  // The same robot after a restart (sim.h, World): begin() has not run yet.
  // The command ids go on from those of `before`.
  Rig(Rig& before, bool ringKept)
      : world(std::make_unique<sim::World>(before.w().lock, nullptr,
                                           &before.w(), ringKept)),
        nextId(before.nextId) {}
  sim::World& w() { return *world; }
  safecracker::Machine& m() { return world->machine; }

  // Power-on, through Resetting to Idle.
  void toIdle() {
    m().begin(safecracker::ResetReason::PowerOn);
    ASSERT_TRUE(w().runUntil(safecracker::State::Idle, 2000));
  }
  // Sends a command and returns whether it was accepted.
  bool cmd(const std::string& body) {
    const int id = ++nextId;
    w().send("{\"t\":\"cmd\",\"id\":" + std::to_string(id) + "," + body + "}");
    JsonDocument doc;
    for (auto it = w().capture.lines.rbegin(); it != w().capture.lines.rend();
         ++it) {
      if (deserializeJson(doc, *it) == DeserializationError::Ok &&
          doc["t"] == "ack" && doc["id"] == id) {
        lastWhy = doc["why"] | "";
        return doc["ok"].as<bool>();
      }
    }
    ADD_FAILURE() << "no ack for " << body;
    return false;
  }
  void runSettings() {
    ASSERT_TRUE(cmd("\"op\":\"set\",\"k\":\"grad\",\"v\":100"));
    ASSERT_TRUE(cmd("\"op\":\"set\",\"k\":\"n_read\",\"v\":3"));
    ASSERT_TRUE(cmd("\"op\":\"set\",\"k\":\"cr_mid_mnum\",\"v\":15000"));
    ASSERT_TRUE(cmd("\"op\":\"set\",\"k\":\"cr_span_mnum\",\"v\":7000"));
    ASSERT_TRUE(cmd("\"op\":\"set\",\"k\":\"rd_stop_unm\",\"v\":2000"));
    speedProfile();
  }
  // The speeds of the lock profile: 1 number/s, 1 rev/s and 2 rev/s2.
  void speedProfile() {
    ASSERT_TRUE(cmd("\"op\":\"set\",\"k\":\"feed_mnps\",\"v\":1000"));
    ASSERT_TRUE(cmd("\"op\":\"set\",\"k\":\"rapid_mrps\",\"v\":1000"));
    ASSERT_TRUE(cmd("\"op\":\"set\",\"k\":\"accel_mrps2\",\"v\":2000"));
  }
  // Idle, Manual mode, Execute, with the dial position set to the true one.
  void toManualExecute() {
    toIdle();
    runSettings();
    ASSERT_TRUE(cmd("\"op\":\"stop\""));
    ASSERT_TRUE(w().runUntil(safecracker::State::Stopped, 1000));
    ASSERT_TRUE(cmd("\"op\":\"mode\",\"mode\":\"manual\""));
    ASSERT_TRUE(cmd("\"op\":\"reset\""));
    ASSERT_TRUE(w().runUntil(safecracker::State::Idle, 2000));
    ASSERT_TRUE(cmd("\"op\":\"start\"")) << lastWhy;
    ASSERT_TRUE(w().runUntil(safecracker::State::Execute, 3000));
    ASSERT_TRUE(cmd("\"op\":\"dial\",\"n\":0"));
  }
  // Manual mode to set the dial position, then back to Idle in Production.
  void toProductionIdle() {
    toManualExecute();
    ASSERT_TRUE(cmd("\"op\":\"stop\""));
    ASSERT_TRUE(w().runUntil(safecracker::State::Stopped, 1000));
    ASSERT_TRUE(cmd("\"op\":\"mode\",\"mode\":\"production\""));
    ASSERT_TRUE(cmd("\"op\":\"reset\""));
    ASSERT_TRUE(w().runUntil(safecracker::State::Idle, 2000));
  }
  // The newest line of type `t` (and event code `code`, when given).
  bool last(const char* t, const char* code, JsonDocument& doc) {
    for (auto it = w().capture.lines.rbegin(); it != w().capture.lines.rend();
         ++it) {
      if (deserializeJson(doc, *it) != DeserializationError::Ok) continue;
      if (doc["t"] != t) continue;
      if (code != nullptr && doc["code"] != code) continue;
      return true;
    }
    return false;
  }
  // How many lines of type `t` and event code `code` were sent.
  int count(const char* t, const char* code) {
    int n = 0;
    JsonDocument doc;
    for (const auto& line : w().capture.lines) {
      if (deserializeJson(doc, line) == DeserializationError::Ok &&
          doc["t"] == t && doc["code"] == code) {
        ++n;
      }
    }
    return n;
  }
  // Runs until an event with the code `code` is sent, at most `maxMs`.
  // Returns true if it came.
  bool runUntilEvent(const char* code, int64_t maxMs) {
    const std::string key = std::string("\"code\":\"") + code + "\"";
    size_t seen = w().capture.lines.size();
    for (int64_t i = 0; i < maxMs; ++i) {
      w().step();
      for (; seen < w().capture.lines.size(); ++seen) {
        if (w().capture.lines[seen].find(key) != std::string::npos) {
          return true;
        }
      }
    }
    return false;
  }
  void keepAlive(int ms) {  // runs while the host heartbeat keeps arriving
    for (int i = 0; i < ms; ++i) {
      if (i % 125 == 0) w().send("{\"t\":\"ping\",\"n\":1}");
      w().step();
    }
  }

  std::unique_ptr<sim::World> world;
  int nextId = 0;
  std::string lastWhy;
};

}  // namespace test
