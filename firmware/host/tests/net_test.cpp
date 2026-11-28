// Host links and Wi-Fi setup: the line reader, the rule that the robot obeys
// the link with the latest `hello`, the Wi-Fi status event, and the Improv
// Wi-Fi service on the USB port (packets built here from the Improv via
// Serial specification, https://www.improv-wifi.com/serial/).
#include <ArduinoJson.h>
#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "helpers.h"
#include "sim.h"

namespace {

using Bytes = std::vector<uint8_t>;

// ---------------------------------------------------------------- lines

std::vector<std::string> readLines(safecracker::LineReader& r,
                                   const std::string& in) {
  std::vector<std::string> out;
  for (const char c : in) {
    if (r.feed(static_cast<uint8_t>(c))) {
      out.emplace_back(r.line(), r.length());
    }
  }
  return out;
}

TEST(LineReader, SplitsLinesAndSkipsEmptyOnesAndCarriageReturns) {
  safecracker::LineReader r;
  EXPECT_TRUE(r.atLineStart());
  const auto lines = readLines(r, "{\"a\":1}\r\n\n\n{\"b\":2}\n{\"c\"");
  ASSERT_EQ(lines.size(), 2u);
  EXPECT_EQ(lines[0], "{\"a\":1}");
  EXPECT_EQ(lines[1], "{\"b\":2}");
  EXPECT_FALSE(r.atLineStart());
}

TEST(LineReader, DropsALineLongerThanTheLimitAndRecovers) {
  safecracker::LineReader r;
  const std::string longLine(safecracker::kMaxLine + 1, 'x');
  const std::string full(safecracker::kMaxLine, 'y');
  const auto lines = readLines(r, longLine + "\n" + full + "\n");
  ASSERT_EQ(lines.size(), 1u);
  EXPECT_EQ(lines[0], full);
  EXPECT_EQ(r.dropped(), 1u);
}

// ---------------------------------------------------------------- links

int countType(const std::vector<std::string>& lines, const char* type) {
  int n = 0;
  JsonDocument doc;
  for (const std::string& line : lines) {
    if (deserializeJson(doc, line) == DeserializationError::Ok &&
        doc["t"] == type) {
      ++n;
    }
  }
  return n;
}

TEST(Links, OnlyTheActiveLinkIsObeyed) {
  test::Rig rig;
  sim::CaptureLink tcp;
  const size_t tcpLink = rig.w().links.add(tcp);
  rig.toIdle();
  rig.w().send("{\"t\":\"ping\",\"n\":5}", tcpLink);
  rig.w().send("{\"t\":\"cmd\",\"id\":900,\"op\":\"stop\"}", tcpLink);
  EXPECT_TRUE(tcp.lines.empty());
  EXPECT_EQ(rig.m().ignoredLines(), 2u);
  EXPECT_EQ(rig.m().state(), safecracker::State::Idle);
  EXPECT_EQ(countType(rig.w().capture.lines, "pong"), 0);
}

TEST(Links, HelloMakesItsLinkTheActiveOne) {
  test::Rig rig;
  sim::CaptureLink tcp;
  const size_t tcpLink = rig.w().links.add(tcp);
  rig.toIdle();
  rig.w().send("{\"t\":\"hello\",\"proto\":1}", tcpLink);
  EXPECT_EQ(rig.w().links.active(), tcpLink);
  EXPECT_EQ(countType(tcp.lines, "hello"), 1);

  // The old link is now ignored, and the new one gets the replies.
  const size_t before = rig.w().capture.lines.size();
  rig.w().send("{\"t\":\"ping\",\"n\":6}", 0);
  rig.w().send("{\"t\":\"ping\",\"n\":7}", tcpLink);
  EXPECT_EQ(rig.w().capture.lines.size(), before);
  EXPECT_EQ(countType(tcp.lines, "pong"), 1);

  // A second `hello` on the first link takes the robot back.
  rig.w().send("{\"t\":\"hello\",\"proto\":1}", 0);
  EXPECT_EQ(rig.w().links.active(), 0u);
}

TEST(Links, AJogStopsWhenAnotherLinkTakesOver) {
  test::Rig rig;
  sim::CaptureLink tcp;
  const size_t tcpLink = rig.w().links.add(tcp);
  rig.toManualExecute();
  ASSERT_TRUE(rig.cmd("\"op\":\"jog\",\"dir\":1,\"nps\":2.0"));
  rig.w().send("{\"t\":\"hello\",\"proto\":1}", tcpLink);
  // The first link keeps repeating the jog, but it is no longer obeyed, so
  // the hold-to-run timeout ends the move.
  for (int i = 0; i < 1500; ++i) {
    if (i % 100 == 0) {
      rig.w().send(
          "{\"t\":\"cmd\",\"id\":77,\"op\":\"jog\",\"dir\":1,\"nps\":2.0}", 0);
      rig.w().send("{\"t\":\"ping\",\"n\":1}", tcpLink);
    }
    rig.w().step();
  }
  EXPECT_FALSE(rig.w().stepper.isRunning());
  JsonDocument doc;
  bool released = false;
  for (const std::string& line : tcp.lines) {
    if (deserializeJson(doc, line) == DeserializationError::Ok &&
        doc["t"] == "done") {
      released = doc["why"] == "released";
    }
  }
  EXPECT_TRUE(released);
}

TEST(Links, WifiStatusIsReportedOnAChangeAndAfterHello) {
  test::Rig rig;
  rig.toIdle();
  safecracker::NetworkInfo info{false, "", "safecracker",
                                safecracker::kDefaultTcpPort};
  rig.m().onNetwork(info);
  JsonDocument doc;
  ASSERT_TRUE(rig.last("evt", "wifi", doc));
  EXPECT_FALSE(doc["online"].as<bool>());
  EXPECT_TRUE(doc["ip"].isNull());

  info.online = true;
  (void)snprintf(info.ip, sizeof(info.ip), "192.168.1.23");
  rig.m().onNetwork(info);
  rig.m().onNetwork(info);  // no change: not reported again
  int events = 0;
  for (const std::string& line : rig.w().capture.lines) {
    if (deserializeJson(doc, line) == DeserializationError::Ok &&
        doc["code"] == "wifi") {
      ++events;
    }
  }
  EXPECT_EQ(events, 2);
  ASSERT_TRUE(rig.last("evt", "wifi", doc));
  EXPECT_TRUE(doc["online"].as<bool>());
  EXPECT_STREQ(doc["ip"], "192.168.1.23");
  EXPECT_STREQ(doc["host"], "safecracker");
  EXPECT_EQ(doc["port"], safecracker::kDefaultTcpPort);

  rig.w().capture.lines.clear();
  rig.w().send("{\"t\":\"hello\",\"proto\":1}");
  EXPECT_TRUE(rig.last("evt", "wifi", doc));
}

// --------------------------------------------------------------- Improv

constexpr uint8_t kCurrentState = 0x01;
constexpr uint8_t kErrorState = 0x02;
constexpr uint8_t kRpc = 0x03;
constexpr uint8_t kRpcResult = 0x04;

// One serial packet: "IMPROV", version 1, type, length, data, checksum,
// and the newline the reference client adds.
Bytes packet(uint8_t type, const Bytes& data) {
  Bytes p = {
      'I', 'M', 'P', 'R', 'O', 'V', 1, type, static_cast<uint8_t>(data.size())};
  p.insert(p.end(), data.begin(), data.end());
  uint8_t sum = 0;
  for (const uint8_t b : p) sum = static_cast<uint8_t>(sum + b);
  p.push_back(sum);
  p.push_back('\n');
  return p;
}

Bytes rpc(uint8_t command, const Bytes& payload = {}) {
  Bytes data = {command, static_cast<uint8_t>(payload.size())};
  data.insert(data.end(), payload.begin(), payload.end());
  return packet(kRpc, data);
}

Bytes wifiSettings(const std::string& ssid, const std::string& passphrase) {
  Bytes payload = {static_cast<uint8_t>(ssid.size())};
  payload.insert(payload.end(), ssid.begin(), ssid.end());
  payload.push_back(static_cast<uint8_t>(passphrase.size()));
  payload.insert(payload.end(), passphrase.begin(), passphrase.end());
  return rpc(0x01, payload);
}

struct Reply {
  uint8_t type;
  Bytes data;
  // RPC result: the command answered and its strings.
  uint8_t command() const { return data.at(0); }
  std::vector<std::string> strings() const {
    std::vector<std::string> out;
    const size_t end = 2u + data.at(1);
    for (size_t i = 2; i < end;) {
      const size_t n = data.at(i);
      out.emplace_back(data.begin() + static_cast<long>(i) + 1,
                       data.begin() + static_cast<long>(i + 1 + n));
      i += 1 + n;
    }
    return out;
  }
};

struct ImprovRig {
  ImprovRig()
      : wifi(clock),
        improv(safecracker::ImprovSerial::Deps{clock, wifi, credentials, out,
                                               stepper, flash},
               safecracker::DeviceInfo{"safeCracker", "v1.2-3", "ESP32-S3",
                                       "safecracker"}) {}

  void send(const Bytes& bytes) {
    for (const uint8_t b : bytes) {
      if (improv.feed(b, reader.atLineStart())) continue;
      if (reader.feed(b)) lines.emplace_back(reader.line(), reader.length());
    }
  }
  void send(const std::string& text) { send(Bytes(text.begin(), text.end())); }
  void runMs(int ms) {
    for (int i = 0; i < ms; ++i) {
      clock.now += 1000;
      improv.tick();
    }
  }
  // Splits what the robot wrote into packets, checking each one's framing,
  // and empties the capture.
  std::vector<Reply> replies() {
    std::vector<Reply> found;
    const Bytes& b = out.bytes;
    size_t i = 0;
    while (i < b.size()) {
      EXPECT_GE(b.size() - i, 11u);
      EXPECT_EQ(std::string(b.begin() + static_cast<long>(i),
                            b.begin() + static_cast<long>(i) + 6),
                "IMPROV");
      EXPECT_EQ(b[i + 6], 1);
      const size_t len = b[i + 8];
      uint8_t sum = 0;
      for (size_t k = i; k < i + 9 + len; ++k) {
        sum = static_cast<uint8_t>(sum + b[k]);
      }
      EXPECT_EQ(b[i + 9 + len], sum);
      EXPECT_EQ(b[i + 10 + len], '\n');
      found.push_back(
          Reply{b[i + 7], Bytes(b.begin() + static_cast<long>(i) + 9,
                                b.begin() + static_cast<long>(i + 9 + len))});
      i += 11 + len;
    }
    out.bytes.clear();
    return found;
  }

  sim::SimClock clock;
  sim::SimWifi wifi;
  sim::MemCredentials credentials;
  sim::ByteCapture out;
  sim::SimStepper stepper;
  sim::NoLock flash;
  safecracker::ImprovSerial improv;
  safecracker::LineReader reader;
  std::vector<std::string> lines;
};

TEST(Improv, ANewRobotIsReadyForCredentials) {
  ImprovRig rig;
  rig.improv.begin();
  EXPECT_EQ(rig.wifi.joins, 0);
  rig.send(rpc(0x02));
  const auto r = rig.replies();
  ASSERT_EQ(r.size(), 1u);
  EXPECT_EQ(r[0].type, kCurrentState);
  EXPECT_EQ(r[0].data, Bytes{0x02});  // Ready (Authorized)
}

TEST(Improv, StatePacketBytesMatchTheSpecification) {
  ImprovRig rig;
  rig.improv.begin();
  rig.send(rpc(0x02));
  // "IMPROV" sums to 477; with version 1, type 1, length 1 and state 2 the
  // checksum is 482 mod 256 = 226.
  const Bytes want = {'I', 'M', 'P', 'R', 'O', 'V', 1, 1, 1, 2, 226, '\n'};
  EXPECT_EQ(rig.out.bytes, want);
}

TEST(Improv, DeviceInformationHasFourStrings) {
  ImprovRig rig;
  rig.improv.begin();
  rig.send(rpc(0x03));
  const auto r = rig.replies();
  ASSERT_EQ(r.size(), 1u);
  EXPECT_EQ(r[0].type, kRpcResult);
  EXPECT_EQ(r[0].command(), 0x03);
  const std::vector<std::string> want = {"safeCracker", "v1.2-3", "ESP32-S3",
                                         "safecracker"};
  EXPECT_EQ(r[0].strings(), want);
}

TEST(Improv, TheSpecificationsExamplePacketIsUnderstood) {
  ImprovRig rig;
  rig.improv.begin();
  // "Example: SSID = MyWirelessAP, Password = mysecurepassword:
  //  01 1E 0C {MyWirelessAP} 10 {mysecurepassword}"
  Bytes data = {0x01, 0x1E, 0x0C};
  const std::string ssid = "MyWirelessAP";
  const std::string pass = "mysecurepassword";
  data.insert(data.end(), ssid.begin(), ssid.end());
  data.push_back(0x10);
  data.insert(data.end(), pass.begin(), pass.end());
  rig.send(packet(kRpc, data));
  EXPECT_EQ(rig.wifi.joins, 1);
  EXPECT_EQ(rig.wifi.joinedSsid, "MyWirelessAP");
}

TEST(Improv, CredentialsThatWorkAreSavedAndReported) {
  ImprovRig rig;
  rig.improv.begin();
  rig.send(wifiSettings("SimNet", "simulator"));
  auto r = rig.replies();
  ASSERT_EQ(r.size(), 1u);
  EXPECT_EQ(r[0].data, Bytes{0x03});  // Provisioning
  EXPECT_TRUE(rig.credentials.ssid.empty());

  rig.runMs(2500);
  r = rig.replies();
  ASSERT_EQ(r.size(), 2u);
  EXPECT_EQ(r[0].type, kCurrentState);
  EXPECT_EQ(r[0].data, Bytes{0x04});  // Provisioned
  EXPECT_EQ(r[1].type, kRpcResult);
  EXPECT_EQ(r[1].command(), 0x01);
  EXPECT_TRUE(r[1].strings().empty());  // no web page, so no URL
  EXPECT_EQ(rig.credentials.ssid, "SimNet");
  EXPECT_EQ(rig.credentials.passphrase, "simulator");
  EXPECT_EQ(rig.flash.locks, 1);
  EXPECT_EQ(rig.flash.depth, 0);
  EXPECT_TRUE(rig.improv.hasCredentials());
}

TEST(Improv, AWrongPassphraseTimesOutAndKeepsTheOldNetwork) {
  ImprovRig rig;
  rig.credentials.ssid = "OpenNet";
  rig.improv.begin();
  EXPECT_EQ(rig.wifi.joinedSsid, "OpenNet");
  rig.send(wifiSettings("SimNet", "wrong"));
  (void)rig.replies();
  rig.runMs(29000);
  EXPECT_TRUE(rig.replies().empty());
  rig.runMs(2000);
  const auto r = rig.replies();
  ASSERT_EQ(r.size(), 2u);
  EXPECT_EQ(r[0].type, kErrorState);
  EXPECT_EQ(r[0].data, Bytes{0x03});  // Unable to connect
  EXPECT_EQ(r[1].type, kCurrentState);
  EXPECT_EQ(r[1].data, Bytes{0x02});
  EXPECT_EQ(rig.credentials.ssid, "OpenNet");
  EXPECT_EQ(rig.wifi.joinedSsid, "OpenNet");  // back on the stored network
  rig.runMs(2500);
  EXPECT_TRUE(rig.wifi.online());
}

TEST(Improv, AStoredNetworkIsJoinedAtStartAndReportedAsProvisioned) {
  ImprovRig rig;
  rig.credentials.ssid = "SimNet";
  rig.credentials.passphrase = "simulator";
  rig.improv.begin();
  EXPECT_EQ(rig.wifi.joins, 1);
  rig.send(rpc(0x02));
  const auto r = rig.replies();
  ASSERT_EQ(r.size(), 2u);
  EXPECT_EQ(r[0].data, Bytes{0x04});
  EXPECT_EQ(r[1].type, kRpcResult);
  EXPECT_EQ(r[1].command(), 0x02);
}

TEST(Improv, NoCredentialsAreTakenWhileTheDriverIsEnabled) {
  ImprovRig rig;
  rig.improv.begin();
  ASSERT_EQ(rig.stepper.enable(), safecracker::Status::Ok);
  rig.send(rpc(0x02));
  auto r = rig.replies();
  ASSERT_EQ(r.size(), 1u);
  EXPECT_EQ(r[0].data, Bytes{0x00});  // Stopped: provisioning unavailable
  rig.send(wifiSettings("SimNet", "simulator"));
  r = rig.replies();
  ASSERT_EQ(r.size(), 1u);
  EXPECT_EQ(r[0].type, kErrorState);
  EXPECT_EQ(r[0].data, Bytes{0x03});
  EXPECT_EQ(rig.wifi.joins, 0);
}

TEST(Improv, NothingIsSavedIfTheDriverIsEnabledWhileJoining) {
  ImprovRig rig;
  rig.improv.begin();
  rig.send(wifiSettings("SimNet", "simulator"));
  (void)rig.replies();
  ASSERT_EQ(rig.stepper.enable(), safecracker::Status::Ok);
  rig.runMs(2500);
  const auto r = rig.replies();
  ASSERT_EQ(r.size(), 2u);
  EXPECT_EQ(r[0].type, kErrorState);
  EXPECT_EQ(r[0].data, Bytes{0xFF});
  EXPECT_TRUE(rig.credentials.ssid.empty());
  EXPECT_EQ(rig.flash.locks, 0);
}

TEST(Improv, AScanListsEachNetworkNameOnceThenAnEmptyReply) {
  ImprovRig rig;
  rig.improv.begin();
  rig.send(rpc(0x04));
  rig.runMs(1000);
  EXPECT_TRUE(rig.replies().empty());  // the scan is still running
  rig.runMs(1000);
  const auto r = rig.replies();
  ASSERT_EQ(r.size(), 3u);
  const std::vector<std::string> first = {"SimNet", "-52", "YES"};
  const std::vector<std::string> second = {"OpenNet", "-60", "NO"};
  EXPECT_EQ(r[0].strings(), first);
  EXPECT_EQ(r[1].strings(), second);
  EXPECT_EQ(r[2].command(), 0x04);
  EXPECT_TRUE(r[2].strings().empty());
}

TEST(Improv, AScanListsOnlyTheStrongestSixteenEntries) {
  ImprovRig rig;
  rig.wifi.networks.clear();
  for (int i = 0; i < 20; ++i) {  // strongest first, as the driver sorts
    rig.wifi.networks.push_back(
        {"Net" + std::to_string(i), "", static_cast<int8_t>(-40 - i)});
  }
  rig.improv.begin();
  rig.send(rpc(0x04));
  rig.runMs(2000);
  const auto r = rig.replies();
  ASSERT_EQ(r.size(), static_cast<size_t>(safecracker::kScanMax) + 1);
  EXPECT_EQ(r[0].strings()[0], "Net0");
  EXPECT_EQ(r[15].strings()[0], "Net15");
  EXPECT_TRUE(r[16].strings().empty());
}

TEST(Improv, AScanThatCannotStartOrNeverEndsStillGetsItsEmptyReply) {
  ImprovRig rig;
  rig.improv.begin();
  rig.wifi.scanResultStatus = safecracker::Status::IoError;
  rig.send(rpc(0x04));
  auto r = rig.replies();
  ASSERT_EQ(r.size(), 1u);
  EXPECT_TRUE(r[0].strings().empty());

  rig.wifi.scanResultStatus = safecracker::Status::Ok;
  rig.wifi.scanDelayUs = 3600000000LL;
  rig.send(rpc(0x04));
  rig.runMs(10500);
  r = rig.replies();
  ASSERT_EQ(r.size(), 1u);
  EXPECT_TRUE(r[0].strings().empty());
}

TEST(Improv, NoScanStartsWhileNewCredentialsAreTried) {
  ImprovRig rig;
  rig.improv.begin();
  rig.send(wifiSettings("SimNet", "simulator"));
  (void)rig.replies();
  rig.send(rpc(0x04));
  const auto r = rig.replies();
  ASSERT_EQ(r.size(), 1u);
  EXPECT_TRUE(r[0].strings().empty());
  EXPECT_EQ(rig.wifi.scans, 0);
  rig.runMs(2500);
  EXPECT_TRUE(rig.improv.hasCredentials());
}

TEST(Improv, AfterAScanTheRobotGoesBackToItsStoredNetwork) {
  ImprovRig rig;
  rig.credentials.ssid = "OpenNet";
  rig.improv.begin();
  rig.send(rpc(0x04));  // the scan stops the join that begin() started
  rig.runMs(2500);
  EXPECT_EQ(rig.replies().size(), 3u);
  EXPECT_EQ(rig.wifi.joins, 2);
  rig.runMs(2500);
  EXPECT_TRUE(rig.wifi.online());
}

TEST(Improv, NetworkStateReportsWifiAndOnline) {
  ImprovRig rig;
  rig.improv.begin();
  rig.send(rpc(0x07));
  auto r = rig.replies();
  ASSERT_EQ(r.size(), 1u);
  EXPECT_EQ(r[0].strings(), std::vector<std::string>{"2"});  // Wi-Fi, offline
  rig.send(wifiSettings("OpenNet", ""));
  rig.runMs(2500);
  (void)rig.replies();
  rig.send(rpc(0x07));
  r = rig.replies();
  ASSERT_EQ(r.size(), 1u);
  EXPECT_EQ(r[0].strings(), std::vector<std::string>{"3"});  // and online
}

TEST(Improv, BadPacketsGetAnErrorAndTheNextCommandClearsIt) {
  ImprovRig rig;
  rig.improv.begin();
  Bytes bad = rpc(0x03);
  bad[bad.size() - 2] ^= 0xFF;  // wrong checksum
  rig.send(bad);
  auto r = rig.replies();
  ASSERT_EQ(r.size(), 1u);
  EXPECT_EQ(r[0].type, kErrorState);
  EXPECT_EQ(r[0].data, Bytes{0x01});  // Invalid RPC packet

  rig.send(rpc(0x05));  // Get hostname: not implemented
  r = rig.replies();
  ASSERT_EQ(r.size(), 2u);
  EXPECT_EQ(r[0].data, Bytes{0x00});  // the new command clears the error
  EXPECT_EQ(r[1].data, Bytes{0x02});  // Unknown RPC command

  rig.send(rpc(0x03));
  r = rig.replies();
  ASSERT_EQ(r.size(), 2u);
  EXPECT_EQ(r[0].type, kErrorState);
  EXPECT_EQ(r[0].data, Bytes{0x00});
  EXPECT_EQ(r[1].type, kRpcResult);
}

TEST(Improv, PacketsAndJsonLinesShareThePort) {
  ImprovRig rig;
  rig.improv.begin();
  rig.send(std::string("{\"t\":\"ping\",\"n\":1}\n"));
  rig.send(rpc(0x03));
  // "IMPROV" inside a line is text, not a packet.
  rig.send(std::string("{\"t\":\"cmd\",\"id\":1,\"op\":\"IMPROV\"}\n"));
  // A packet whose data holds the byte 10, which is also the newline.
  rig.send(wifiSettings("12345678", ""));
  rig.send(std::string("{\"t\":\"ping\",\"n\":2}\n"));
  ASSERT_EQ(rig.lines.size(), 3u);
  EXPECT_EQ(rig.lines[0], "{\"t\":\"ping\",\"n\":1}");
  EXPECT_EQ(rig.lines[1], "{\"t\":\"cmd\",\"id\":1,\"op\":\"IMPROV\"}");
  EXPECT_EQ(rig.lines[2], "{\"t\":\"ping\",\"n\":2}");
  EXPECT_EQ(rig.wifi.joins, 1);
  EXPECT_EQ(rig.replies().size(), 2u);
}

TEST(Improv, AHalfPacketIsDroppedAfter100Ms) {
  ImprovRig rig;
  rig.improv.begin();
  const Bytes whole = rpc(0x03);
  rig.send(Bytes(whole.begin(), whole.begin() + 9));
  rig.runMs(150);
  rig.send(std::string("{\"t\":\"ping\",\"n\":3}\n"));
  ASSERT_EQ(rig.lines.size(), 1u);
  EXPECT_TRUE(rig.replies().empty());
  rig.send(whole);
  EXPECT_EQ(rig.replies().size(), 1u);
}

TEST(Improv, TextThatOnlyStartsLikeAPacketGoesToTheLineReader) {
  ImprovRig rig;
  rig.improv.begin();
  rig.send(std::string("IMPORT this\n{\"t\":\"ping\",\"n\":4}\n"));
  ASSERT_EQ(rig.lines.size(), 2u);
  EXPECT_EQ(rig.lines[1], "{\"t\":\"ping\",\"n\":4}");
  EXPECT_TRUE(rig.out.bytes.empty());
}

TEST(Improv, NamesThatAreTooLongAreRefused) {
  ImprovRig rig;
  rig.improv.begin();
  rig.send(wifiSettings(std::string(33, 'a'), "x"));
  auto r = rig.replies();
  ASSERT_EQ(r.size(), 1u);
  EXPECT_EQ(r[0].data, Bytes{0x03});
  rig.send(wifiSettings("SimNet", std::string(65, 'p')));
  r = rig.replies();
  ASSERT_EQ(r.size(), 2u);
  EXPECT_EQ(r[1].data, Bytes{0x03});
  EXPECT_EQ(rig.wifi.joins, 0);
}

TEST(Improv, AFailedSaveIsReported) {
  ImprovRig rig;
  rig.improv.begin();
  rig.credentials.saveResult = safecracker::Status::IoError;
  rig.send(wifiSettings("SimNet", "simulator"));
  rig.runMs(2500);
  const auto r = rig.replies();
  ASSERT_EQ(r.size(), 3u);
  EXPECT_EQ(r[1].type, kErrorState);
  EXPECT_EQ(r[1].data, Bytes{0xFF});
  EXPECT_EQ(r[2].data, Bytes{0x02});
  EXPECT_FALSE(rig.improv.hasCredentials());
}

}  // namespace
