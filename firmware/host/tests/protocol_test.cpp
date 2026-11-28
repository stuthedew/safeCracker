#include "sc/protocol.h"

#include <ArduinoJson.h>
#include <gtest/gtest.h>

#include <string>

#include "sim.h"

namespace {

sc::ParseResult parse(const std::string& line, sc::Message& m) {
  static sc::Parser parser;
  return parser.parse(line.c_str(), line.size(), m);
}

TEST(Parser, PackmlCommands) {
  for (const char* op :
       {"reset", "start", "stop", "hold", "unhold", "abort", "clear"}) {
    sc::Message m{};
    ASSERT_EQ(
        parse(std::string("{\"t\":\"cmd\",\"id\":7,\"op\":\"") + op + "\"}", m),
        sc::ParseResult::Ok);
    EXPECT_EQ(m.type, sc::MsgType::Cmd);
    EXPECT_EQ(m.op, sc::Op::Packml);
    EXPECT_EQ(m.id, 7u);
    EXPECT_STREQ(sc::commandName(m.command), op);
  }
}

TEST(Parser, MovesAndSettings) {
  sc::Message m{};
  ASSERT_EQ(parse(R"({"t":"cmd","id":1,"op":"jog","dir":-1,"nps":0.5})", m),
            sc::ParseResult::Ok);
  EXPECT_EQ(m.op, sc::Op::Jog);
  EXPECT_EQ(m.dir, -1);
  EXPECT_EQ(m.mnps, 500);
  ASSERT_EQ(
      parse(
          R"({"t":"cmd","id":2,"op":"read","to":45.0,"dir":1,"nps":1.0,"stop_mNm":30})",
          m),
      sc::ParseResult::Ok);
  EXPECT_EQ(m.op, sc::Op::Read);
  EXPECT_EQ(m.toMnum, 45000);
  EXPECT_EQ(m.stopUnm, 30000);
  ASSERT_EQ(
      parse(R"({"t":"cmd","id":3,"op":"goto","to":12.5,"dir":1,"turns":4})", m),
      sc::ParseResult::Ok);
  EXPECT_EQ(m.toMnum, 12500);
  EXPECT_EQ(m.turns, 4);
  ASSERT_EQ(
      parse(R"({"t":"cmd","id":4,"op":"set","k":"torque_lim_unm","v":30000})",
            m),
      sc::ParseResult::Ok);
  EXPECT_STREQ(m.key, "torque_lim_unm");
  EXPECT_EQ(m.value, 30000);
  ASSERT_EQ(parse(R"({"t":"cmd","id":5,"op":"mode","mode":"manual"})", m),
            sc::ParseResult::Ok);
  EXPECT_EQ(m.mode, sc::UnitMode::Manual);
  ASSERT_EQ(parse(R"({"t":"hello","proto":1})", m), sc::ParseResult::Ok);
  ASSERT_EQ(parse(R"({"t":"ping","n":88})", m), sc::ParseResult::Ok);
  EXPECT_EQ(m.n, 88u);
  ASSERT_EQ(parse(R"({"t":"resend","from":123401})", m), sc::ParseResult::Ok);
  EXPECT_EQ(m.from, 123401u);
}

TEST(Parser, RefusesBadLines) {
  sc::Message m{};
  EXPECT_EQ(parse("", m), sc::ParseResult::BadJson);
  EXPECT_EQ(parse("{\"t\":\"cmd\",\"id\":1,\"op\":\"st", m),
            sc::ParseResult::BadJson);
  EXPECT_EQ(parse("[1,2,3]", m), sc::ParseResult::BadJson);
  EXPECT_EQ(parse(R"({"t":"bogus"})", m), sc::ParseResult::UnknownType);
  EXPECT_EQ(parse(R"({"t":"cmd","op":"start"})", m),
            sc::ParseResult::BadField);  // no id
  EXPECT_EQ(parse(R"({"t":"cmd","id":1,"op":"fly"})", m),
            sc::ParseResult::BadField);
  EXPECT_EQ(parse(R"({"t":"cmd","id":1,"op":"jog","dir":2})", m),
            sc::ParseResult::BadField);
  EXPECT_EQ(
      parse(
          R"({"t":"cmd","id":1,"op":"set","k":"a_key_that_is_far_too_long","v":1})",
          m),
      sc::ParseResult::BadField);
  EXPECT_EQ(parse(R"({"t":"cmd","id":1,"op":"set","k":"grad","v":"x"})", m),
            sc::ParseResult::BadField);
  EXPECT_EQ(parse(R"({"t":"cmd","id":1,"op":"dial","n":-3})", m),
            sc::ParseResult::BadField);
  const std::string longLine =
      "{\"t\":\"ping\",\"n\":1,\"pad\":\"" + std::string(300, 'x') + "\"}";
  EXPECT_EQ(parse(longLine, m), sc::ParseResult::TooLong);
}

// Every message the firmware writes is one JSON object of at most 256 bytes
// that starts with its type "t".
TEST(Reporter, EveryMessageIsValidAndFits) {
  sim::CaptureLink link;
  sc::Reporter r(link);
  sc::HelloInfo h{"v0.1.0-123-gabcdef12-dirty",
                  true,
                  "AS5600",
                  4096,
                  2200,
                  "HX711",
                  0,
                  "fram",
                  true,
                  "power_on"};
  r.hello(h);
  r.ack(4294967295u, false, "not_set:lc_cnt_per_mnm");
  r.done(17, "torque_stop", 1200, 1980);
  r.doneReading(4294967295u, "torque_stop", 4294967295u, 4294967295u,
                "out_of_range", true, 99999);
  r.sample(
      {4294967295u, 4294967296123LL, -2147483647, -2147483647, -8388608, 31});
  r.state(sc::State::Unholding, sc::UnitMode::Production, 4294967295u);
  r.fault(sc::Fault::FollowingError, 0xFFFFu, sc::State::Unholding, 4294967295u,
          4294967296123LL, -2147483647, -8388608);
  r.event("reading_rejected", 4294967295u);
  r.eventValue("tare", 4294967295u, "counts", -8388608);
  r.selfTest(false, false, false, 16777215, 4294967295u);
  r.reading(1, 8, "too_few_points", true, 99999, 4294967295u);
  r.position(99999, 99999, 99999, 4294967295u);
  r.pong(88);
  for (size_t i = 0; i < sc::kKeyCount; ++i) {
    r.setting(sc::Settings::def(static_cast<sc::Key>(i)), i % 2 == 0,
              -2147483647);
  }
  EXPECT_EQ(r.dropped(), 0u);
  ASSERT_EQ(link.lines.size(), 13u + sc::kKeyCount);
  for (const std::string& line : link.lines) {
    EXPECT_LE(line.size(), sc::kMaxLine) << line;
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
  EXPECT_DOUBLE_EQ(d["a"].as<double>(), -2147483.647);
}

TEST(Reporter, UnsetSettingReportsNull) {
  sim::CaptureLink link;
  sc::Reporter r(link);
  r.setting(sc::Settings::def(sc::Key::TorqueLimitUnm), false, 0);
  JsonDocument d;
  ASSERT_EQ(deserializeJson(d, link.lines[0]), DeserializationError::Ok);
  EXPECT_TRUE(d["v"].isNull());
  EXPECT_EQ(d["k"], "torque_lim_unm");
}

}  // namespace
