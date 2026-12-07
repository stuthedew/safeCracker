#include "safecracker/protocol.h"

#include <ArduinoJson.h>
#include <gtest/gtest.h>

#include <string>

#include "sim.h"

namespace {

safecracker::ParseResult parse(const std::string& line,
                               safecracker::Message& m) {
  static safecracker::Parser parser;
  return parser.parse(line.c_str(), line.size(), m);
}

TEST(Parser, PackmlCommands) {
  for (const char* op :
       {"reset", "start", "stop", "hold", "unhold", "abort", "clear"}) {
    safecracker::Message m{};
    ASSERT_EQ(
        parse(std::string("{\"t\":\"cmd\",\"id\":7,\"op\":\"") + op + "\"}", m),
        safecracker::ParseResult::Ok);
    EXPECT_EQ(m.type, safecracker::MsgType::Cmd);
    EXPECT_EQ(m.op, safecracker::Op::Packml);
    EXPECT_EQ(m.id, 7u);
    EXPECT_STREQ(safecracker::commandName(m.command), op);
  }
}

TEST(Parser, MovesAndSettings) {
  safecracker::Message m{};
  ASSERT_EQ(parse(R"({"t":"cmd","id":1,"op":"jog","dir":-1,"nps":0.5})", m),
            safecracker::ParseResult::Ok);
  EXPECT_EQ(m.op, safecracker::Op::Jog);
  EXPECT_EQ(m.dir, -1);
  EXPECT_EQ(m.mnps, 500);
  ASSERT_EQ(
      parse(
          R"({"t":"cmd","id":2,"op":"read","to":45.0,"dir":1,"nps":1.0,"stop_mNm":30})",
          m),
      safecracker::ParseResult::Ok);
  EXPECT_EQ(m.op, safecracker::Op::Read);
  EXPECT_EQ(m.toMnum, 45000);
  EXPECT_EQ(m.stopUnm, 30000);
  ASSERT_EQ(
      parse(R"({"t":"cmd","id":3,"op":"goto","to":12.5,"dir":1,"turns":4})", m),
      safecracker::ParseResult::Ok);
  EXPECT_EQ(m.toMnum, 12500);
  EXPECT_EQ(m.turns, 4);
  ASSERT_EQ(
      parse(R"({"t":"cmd","id":4,"op":"set","k":"torque_lim_unm","v":30000})",
            m),
      safecracker::ParseResult::Ok);
  EXPECT_STREQ(m.key, "torque_lim_unm");
  EXPECT_EQ(m.value, 30000);
  ASSERT_EQ(parse(R"({"t":"cmd","id":5,"op":"mode","mode":"manual"})", m),
            safecracker::ParseResult::Ok);
  EXPECT_EQ(m.mode, safecracker::UnitMode::Manual);
  ASSERT_EQ(parse(R"({"t":"hello","proto":2})", m),
            safecracker::ParseResult::Ok);
  ASSERT_EQ(parse(R"({"t":"ping","n":88})", m), safecracker::ParseResult::Ok);
  EXPECT_EQ(m.n, 88u);
  ASSERT_EQ(parse(R"({"t":"resend","from":123401})", m),
            safecracker::ParseResult::Ok);
  EXPECT_EQ(m.from, 123401u);
}

TEST(Parser, UnholdCanNameTheWheelCountToGoOnWith) {
  safecracker::Message m{};
  ASSERT_EQ(parse(R"({"t":"cmd","id":7,"op":"unhold","wheels":3})", m),
            safecracker::ParseResult::Ok);
  EXPECT_EQ(m.command, safecracker::Command::Unhold);
  EXPECT_EQ(m.wheels, 3);
  ASSERT_EQ(parse(R"({"t":"cmd","id":7,"op":"unhold"})", m),
            safecracker::ParseResult::Ok);
  EXPECT_EQ(m.wheels, 0);  // not given
  // A lock has 2 to 4 wheels, and the count is a whole number.
  for (const char* bad : {"1", "5", "0", "3.5", "\"3\"", "true"}) {
    EXPECT_EQ(
        parse(std::string(R"({"t":"cmd","id":7,"op":"unhold","wheels":)") +
                  bad + "}",
              m),
        safecracker::ParseResult::BadField)
        << bad;
  }
}

TEST(Parser, TheRunCopyCommandsTakeWholeNumbersUpTo32Bits) {
  safecracker::Message m{};
  ASSERT_EQ(parse(R"({"t":"cmd","id":1,"op":"run_read","run":4294967295,)"
                  R"("at":4294967295,"len":4294967295})",
                  m),
            safecracker::ParseResult::Ok);
  EXPECT_EQ(m.op, safecracker::Op::RunRead);
  EXPECT_EQ(m.run, 4294967295u);
  EXPECT_EQ(m.at, 4294967295u);
  EXPECT_EQ(m.len, 4294967295u);
  ASSERT_EQ(parse(R"({"t":"cmd","id":1,"op":"run_copied","run":7,)"
                  R"("bytes":1600000,"crc":3421780262})",
                  m),
            safecracker::ParseResult::Ok);
  EXPECT_EQ(m.op, safecracker::Op::RunCopied);
  EXPECT_EQ(m.run, 7u);
  EXPECT_EQ(m.len, 1600000u);
  EXPECT_EQ(m.crc, 3421780262u);
  ASSERT_EQ(parse(R"({"t":"cmd","id":1,"op":"run_read_stop"})", m),
            safecracker::ParseResult::Ok);
  EXPECT_EQ(m.op, safecracker::Op::RunReadStop);
  for (
      const char* bad : {
          R"({"t":"cmd","id":1,"op":"run_read","run":1,"at":0})",
          R"({"t":"cmd","id":1,"op":"run_read","run":1,"at":-1,"len":4})",
          R"({"t":"cmd","id":1,"op":"run_read","run":1,"at":0.5,"len":4})",
          R"({"t":"cmd","id":1,"op":"run_read","run":1,"at":0,"len":4294967296})",
          R"({"t":"cmd","id":1,"op":"run_copied","run":1,"bytes":4})",
          R"({"t":"cmd","id":1,"op":"run_copied","run":"1","bytes":4,"crc":1})",
      }) {
    EXPECT_EQ(parse(bad, m), safecracker::ParseResult::BadField) << bad;
  }
}

TEST(Parser, RefusesBadLines) {
  safecracker::Message m{};
  EXPECT_EQ(parse("", m), safecracker::ParseResult::BadJson);
  EXPECT_EQ(parse("{\"t\":\"cmd\",\"id\":1,\"op\":\"st", m),
            safecracker::ParseResult::BadJson);
  EXPECT_EQ(parse("[1,2,3]", m), safecracker::ParseResult::BadJson);
  EXPECT_EQ(parse(R"({"t":"bogus"})", m),
            safecracker::ParseResult::UnknownType);
  EXPECT_EQ(parse(R"({"t":"cmd","op":"start"})", m),
            safecracker::ParseResult::BadField);  // no id
  EXPECT_EQ(parse(R"({"t":"cmd","id":1,"op":"fly"})", m),
            safecracker::ParseResult::BadField);
  EXPECT_EQ(parse(R"({"t":"cmd","id":1,"op":"jog","dir":2})", m),
            safecracker::ParseResult::BadField);
  EXPECT_EQ(
      parse(
          R"({"t":"cmd","id":1,"op":"set","k":"a_key_that_is_far_too_long","v":1})",
          m),
      safecracker::ParseResult::BadField);
  EXPECT_EQ(parse(R"({"t":"cmd","id":1,"op":"set","k":"grad","v":"x"})", m),
            safecracker::ParseResult::BadField);
  EXPECT_EQ(parse(R"({"t":"cmd","id":1,"op":"dial","n":-3})", m),
            safecracker::ParseResult::BadField);
  const std::string longLine =
      "{\"t\":\"ping\",\"n\":1,\"pad\":\"" + std::string(300, 'x') + "\"}";
  EXPECT_EQ(parse(longLine, m), safecracker::ParseResult::TooLong);
}

// The hello line always goes out. Its count of starts is the one part left
// out where the line would not fit (RFC 2181, section 9, does the same with
// extra records in a DNS reply).
TEST(Reporter, HelloLeavesTheStartCountOutWhereItWouldNotFit) {
  sim::CaptureLink link;
  safecracker::Reporter r(link);
  // The longest hello of a robot built from this repository: the version
  // text of an uncommitted build (tools/build.sh leaves tags out), with a
  // commit name of 9 characters for a repository that has grown, both
  // sensor latencies at the most their settings take, and the largest count
  // the settings store holds.
  safecracker::HelloInfo h{
      "abcdef123-dirty", false,  "AS5600", 4096,  999999,     false,
      "HX711",           999999, "fram",   false, "power_on", 2147483647u};
  r.hello(h);
  ASSERT_EQ(link.lines.size(), 1u);
  EXPECT_LE(link.lines[0].size(), safecracker::kMaxLine);
  EXPECT_NE(link.lines[0].find("\"boot_n\":2147483647}"), std::string::npos);
  // A version text from a tagged build, in the simulator: too long.
  h.fw = "v0.1.0-123-gabcdef12-dirty";
  h.simulated = true;
  r.hello(h);
  ASSERT_EQ(link.lines.size(), 2u);
  EXPECT_LE(link.lines[1].size(), safecracker::kMaxLine);
  EXPECT_EQ(link.lines[1].find("boot_n"), std::string::npos);
  EXPECT_EQ(r.dropped(), 0u);
}

// Every message the firmware writes is one JSON object of at most 256 bytes
// that starts with its type "t".
TEST(Reporter, EveryMessageIsValidAndFits) {
  sim::CaptureLink link;
  safecracker::Reporter r(link);
  safecracker::HelloInfo h{"v0.1.0-123-gabcdef12-dirty",
                           true,
                           "AS5600",
                           4096,
                           2200,
                           true,
                           "HX711",
                           0,
                           "fram",
                           true,
                           "brownout",
                           4294967295u};
  r.hello(h);  // too long with the count, so it goes out without it
  r.ack(4294967295u, false, "not_set:lc_cnt_per_mnm");
  r.done(17, "torque_stop", 1200, 1980);
  r.doneReading(4294967295u, "torque_stop", 4294967295u, 4294967295u,
                "out_of_range", true, 99999);
  r.sample(
      {4294967295u, 4294967296123LL, -2147483647, -2147483647, -8388608, 31});
  r.state(safecracker::State::Unholding, safecracker::UnitMode::Production,
          4294967295u, nullptr);
  r.state(safecracker::State::Holding, safecracker::UnitMode::Production,
          4294967295u, safecracker::kHoldReadingRejected);
  r.fault(safecracker::Fault::FollowingError, 0xFFFFu,
          safecracker::State::Unholding, 4294967295u, 4294967296123LL,
          -2147483647, -8388608, "magnet_strong");
  r.event("reading_rejected", 4294967295u);
  r.eventValue("tare", 4294967295u, "counts", -8388608);
  // The longest place an AssertRecord can give.
  r.eventText("assert", 4294967295u, "at",
              "nnnnnnnnnnnnnnnnnnnnnnnnnnnnnnn:2147483647");
  r.selfTest(false, false, false, 16777215, 4294967295u);
  r.reading(1, 8, "too_few_points", true, 99999, 90000, true, 4294967295u,
            4294967295u);
  safecracker::FitReport fit;
  fit.triggerSeq = 4294967295u;
  fit.baseCounts = -8388608;
  fit.fitted = true;
  fit.cpMdeg = -2147483647;
  fit.levelCounts = -2147483647;
  fit.riseCounts = -2147483647;
  fit.slopeFree = -2147483647;
  fit.slopeRise = -2147483647;
  fit.nFree = 1024;
  fit.nRise = 1024;
  fit.residualCounts = 2147483647;
  fit.hasLine = true;
  fit.lineMilli = safecracker::kFitRatioTopMilli;
  fit.noiseCounts = 2147483647;
  fit.hasSlope = true;
  fit.slopeMilli = -safecracker::kFitRatioTopMilli;
  fit.slopeRef = -2147483647;
  r.fitDetail(fit, 4294967295u);
  const int32_t four[4] = {99999, 99999, 99999, 99999};
  r.position(5, 99999, four, 4, 99999, 99999, 4294967295u);
  r.lowPoint(5, true, 99999, 99999, 99999, 4294967295u);
  r.deferred(5, 99999, 4, 40, safecracker::kHoldReadingRejected, 4294967295u);
  r.redo(5, 40, 4294967295u);
  r.redone(5, 99999, 4, false, 40, 4294967295u);
  const int32_t turns[6] = {-2147483647, -2147483647, -2147483647,
                            -2147483647, -2147483647, -2147483647};
  const bool found[4] = {true, true, true, true};
  r.wheelCount(4, 4, 99999, turns, 6, four, found, 4294967295u);
  r.wheelId(99999, four, found, 4, 4, 99999, 99999, 4294967295u);
  r.pong(88);
  r.driverReg(4294967295u, 127, 4294967295u);
  r.diag(4294967295u, false, false, false);
  r.stallStep(4294967295u, 2147483647, 2147483647, 2147483647);
  const safecracker::StallReport stall{
      -1,          2147483647, "heartbeat", 2147483647, 2147483647,
      2147483647,  2147483647, 2147483647,  2147483647, 2147483647,
      "unchecked", 2147483647, 1000};
  r.stallTest(4294967295u, stall);
  r.dialZero(4294967295u, true, -2147483647);
  r.dialZero(4294967295u, false, 0);
  // The run is named only with a valid checkpoint (schema, evt_storage).
  r.boot(4294967295u, 4294967295u, "watchdog",
         "sample_ring_recovery.cpp:1234567890-1234567",
         "v0.0.0-123-g1234567-dirty", "fram", 4294967295u);
  r.boot(4294967295u, 1, "power_on", nullptr, "v1", "ram", 0);
  r.ring(4294967295u, "fram", 4294967295u,
         safecracker::RecoveryReport{false, false, false, false, false,
                                     4294967295u, 4294967295u, 0});
  r.ring(4294967295u, "ram", 8190,
         safecracker::RecoveryReport{true, false, true, true, true, 0, 0, 0});
  const safecracker::HealthRecord health{4294967295u, 4294967295u, 4294967295u,
                                         4294967295u, 4294967295u, 4294967295u};
  const safecracker::SystemHealth system{
      4294967295u, {-1, 100}, 4294967295u, 4294967295u};
  r.health(4294967295u, health, &system);
  r.health(4294967295u, safecracker::HealthRecord{}, nullptr);
  r.storage(4294967295u, true, "formatted", "valid", true, true, 4294967295u,
            true);
  r.storage(4294967295u, false, "damaged", "other_version", true, false, 0,
            false);
  r.run(4294967295u, 4294967295u, 4294967295u, true);
  r.runs(4294967295u, true, 128, true, 4294967295u);
  r.runFile(4294967295u, true, nullptr, 4294967295u, 128, 4294967295u);
  r.runFile(4294967295u, false, "save_failed", 0, 0, 4294967295u);
  r.save(4294967295u, 4294967295u, true, nullptr, true, 4294967295u,
         4294967295u);
  r.save(4294967295u, 4294967295u, false, "flash_full", false, 4294967295u, 0);
  r.runResume(4294967295u, true, nullptr, 4294967295u, false, -180000, true);
  r.runResume(4294967295u, true, nullptr, 4294967295u, true, 0, false);
  r.runResume(4294967295u, false, "not_set:resume_tol_mdeg", 4294967295u, false,
              0, false);
  uint8_t part[safecracker::kRunDataBytes];
  memset(part, 0xFF, sizeof part);
  r.runData(4294967295u, 4294967295u, part, sizeof part);  // the longest line
  r.runData(1, 0, part, 1);
  r.runRead(4294967295u, 4294967295u, true, nullptr, 4294967295u, 4294967295u,
            4294967295u);
  r.runRead(4294967295u, 4294967295u, false, "wrong_state", 4294967295u,
            4294967295u, 4294967295u);
  r.runRead(4294967295u, 4294967295u, false, "stopped", 4294967295u,
            4294967295u, 4294967295u);
  r.runCopied(4294967295u, 4294967295u, true, nullptr);
  r.runCopied(4294967295u, 4294967295u, false, "copy_mismatch");
  for (size_t i = 0; i < safecracker::kKeyCount; ++i) {
    r.setting(safecracker::Settings::def(static_cast<safecracker::Key>(i)),
              i % 2 == 0, -2147483647);
  }
  EXPECT_EQ(r.dropped(), 0u);
  ASSERT_EQ(link.lines.size(), 52u + safecracker::kKeyCount);
  for (const std::string& line : link.lines) {
    EXPECT_LE(line.size(), safecracker::kMaxLine) << line;
    EXPECT_EQ(line.rfind("{\"t\":\"", 0), 0u) << line;
    EXPECT_EQ(line.find('\n'), std::string::npos);
    JsonDocument doc;
    EXPECT_EQ(deserializeJson(doc, line), DeserializationError::Ok) << line;
  }
  // The sample message keeps the dashboard document's field names and units.
  JsonDocument d;
  ASSERT_EQ(deserializeJson(d, link.lines[4]), DeserializationError::Ok);
  EXPECT_EQ(d["s"], 4294967295u);
  EXPECT_EQ(d["us"], 4294967296123LL);
  EXPECT_EQ(d["raw"], -8388608);
  EXPECT_EQ(d["am"], -2147483647);  // whole 0.001 degrees, exact
}

TEST(Reporter, UnsetSettingReportsNull) {
  sim::CaptureLink link;
  safecracker::Reporter r(link);
  r.setting(safecracker::Settings::def(safecracker::Key::TorqueLimitUnm), false,
            0);
  JsonDocument d;
  ASSERT_EQ(deserializeJson(d, link.lines[0]), DeserializationError::Ok);
  EXPECT_TRUE(d["v"].isNull());
  EXPECT_EQ(d["k"], "torque_lim_unm");
}

// Found 7 Dec 2026: while the angle went as degrees, ArduinoJson sent
// 146514.375 as 146514.4, because a float holds it exactly. Whole 0.001
// degrees go out as they are.
TEST(Reporter, DialAnglesGoAsWhole0001Degrees) {
  sim::CaptureLink link;
  safecracker::Reporter r(link);
  r.sample({1, 2, 3, 146514375, 4, 0});
  r.dialZero(5, true, 12345125);
  r.fault(safecracker::Fault::FollowingError, 1, safecracker::State::Execute, 6,
          7, 146514375, 8, nullptr);
  ASSERT_EQ(link.lines.size(), 3u);
  EXPECT_NE(link.lines[0].find(R"("am":146514375,)"), std::string::npos)
      << link.lines[0];
  EXPECT_NE(link.lines[1].find(R"("am":12345125)"), std::string::npos)
      << link.lines[1];
  EXPECT_NE(link.lines[2].find(R"("am":146514375,)"), std::string::npos)
      << link.lines[2];
}

TEST(Protocol, JogStopParses) {
  safecracker::Message m{};
  ASSERT_EQ(parse(R"({"t":"cmd","id":3,"op":"jog_stop"})", m),
            safecracker::ParseResult::Ok);
  EXPECT_EQ(m.op, safecracker::Op::JogStop);
}

TEST(Protocol, TheDiagWireCheckHasASwitchAndARead) {
  safecracker::Message m{};
  ASSERT_EQ(parse(R"({"t":"cmd","id":3,"op":"diag_test","on":true})", m),
            safecracker::ParseResult::Ok);
  EXPECT_EQ(m.op, safecracker::Op::DiagTest);
  EXPECT_TRUE(m.on);
  ASSERT_EQ(parse(R"({"t":"cmd","id":3,"op":"diag_test","on":false})", m),
            safecracker::ParseResult::Ok);
  EXPECT_FALSE(m.on);
  ASSERT_EQ(parse(R"({"t":"cmd","id":3,"op":"diag"})", m),
            safecracker::ParseResult::Ok);
  EXPECT_EQ(m.op, safecracker::Op::Diag);
  // The switch says which way: no default, and a number is not a yes.
  EXPECT_EQ(parse(R"({"t":"cmd","id":3,"op":"diag_test"})", m),
            safecracker::ParseResult::BadField);
  EXPECT_EQ(parse(R"({"t":"cmd","id":3,"op":"diag_test","on":1})", m),
            safecracker::ParseResult::BadField);
}

TEST(Protocol, StallTestNamesItsDirection) {
  safecracker::Message m{};
  ASSERT_EQ(parse(R"({"t":"cmd","id":3,"op":"stall_test","dir":-1})", m),
            safecracker::ParseResult::Ok);
  EXPECT_EQ(m.op, safecracker::Op::StallTest);
  EXPECT_EQ(m.dir, -1);
  // The test turns one way, so it needs that way: no default, and 0 is not
  // a way.
  EXPECT_EQ(parse(R"({"t":"cmd","id":3,"op":"stall_test"})", m),
            safecracker::ParseResult::BadField);
  EXPECT_EQ(parse(R"({"t":"cmd","id":3,"op":"stall_test","dir":0})", m),
            safecracker::ParseResult::BadField);
}

TEST(Protocol, DriverRegisterReadNamesAnAddressOfSevenBits) {
  safecracker::Message m{};
  ASSERT_EQ(parse(R"({"t":"cmd","id":3,"op":"driver_reg","reg":111})", m),
            safecracker::ParseResult::Ok);
  EXPECT_EQ(m.op, safecracker::Op::DriverReg);
  EXPECT_EQ(m.reg, 111);
  EXPECT_EQ(parse(R"({"t":"cmd","id":3,"op":"driver_reg"})", m),
            safecracker::ParseResult::BadField);
  EXPECT_EQ(parse(R"({"t":"cmd","id":3,"op":"driver_reg","reg":128})", m),
            safecracker::ParseResult::BadField);
  EXPECT_EQ(parse(R"({"t":"cmd","id":3,"op":"driver_reg","reg":-1})", m),
            safecracker::ParseResult::BadField);
  EXPECT_EQ(parse(R"({"t":"cmd","id":3,"op":"driver_reg","reg":"IOIN"})", m),
            safecracker::ParseResult::BadField);
}

}  // namespace
