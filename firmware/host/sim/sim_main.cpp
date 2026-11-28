// Software-in-the-loop simulator: the firmware's Core and a simulated lock,
// serving the JSON Lines protocol on a local TCP port. The dashboard connects
// to it as it does to a robot. The `hello` reply carries "sim":true.
//
// The TCP stream stands for the robot's USB serial port, so it also carries
// Improv Wi-Fi packets. A serial library that opens socket:// addresses
// (pySerial does) can run the Wi-Fi setup against it. The simulated station
// knows the network "SimNet" with the passphrase "simulator" and the open
// network "OpenNet".
//
//   safecracker_simulator [--port N] [--seed N] [--preset] [--speed N]
//                [--left DEG] [--right DEG] [--hard-stop DEG] [--wheel-pack]
//                [--angle-src N]
//
// --preset loads the simulator's own settings, so that Start is accepted
// without sending every robot setting first. --speed N runs the simulated
// clock N times faster than real time (default 1); the host heartbeat is
// counted in simulated time, so a test must ping N times as often.
//
// --wheel-pack replaces the single contact region with the wheel-pack model
// (lock_model.h, docs/firmware/lock-simulator.md): three wheels with the
// combination 35-80-53, lost motion, gates and a bolt that retracts. --left,
// --right and --hard-stop then have no effect, and --preset sets the torque
// limit to 0.3 N.m.
//
// --angle-src 1 starts the robot with the setting angle_src at 1: the dial
// angle is the step count, as on a robot without an angle sensor
// (docs/firmware-architecture.md, "Dial angle from the step count"). The
// simulator keeps no settings from one start to the next, so this stands
// for the setting and the restart that applies it.
//
// One line is for the simulator alone and never reaches the firmware. It
// stands for a hand on the robot's Stop button:
//   {"t":"sim","op":"stop_button","pressed":true}
// The reply repeats the line with "ok":true, or "ok":false if it was not
// understood. OctoPrint's virtual printer takes its test commands the same
// way, in the stream, with a prefix of their own ("!!DEBUG:").
#include <ArduinoJson.h>
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <netinet/tcp.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

#include <memory>
#include <string>

#include "sim.h"

namespace {

class TcpLink : public safecracker::HostLink, public safecracker::ByteSink {
 public:
  void writeLine(const char* line, size_t len) override {
    if (fd < 0) {
      return;  // no host: live lines are dropped, as on the robot
    }
    out.append(line, len);
    out.push_back('\n');
  }
  void writeBytes(const uint8_t* data, size_t len) override {
    if (fd >= 0) {
      out.append(reinterpret_cast<const char*>(data), len);
    }
  }
  void flush() {
    while (fd >= 0 && !out.empty()) {
      const ssize_t n = send(fd, out.data(), out.size(), MSG_NOSIGNAL);
      if (n > 0) {
        out.erase(0, static_cast<size_t>(n));
      } else if (errno == EAGAIN || errno == EWOULDBLOCK) {
        break;
      } else {
        close(fd);
        fd = -1;
        out.clear();
      }
    }
  }
  int fd = -1;
  std::string out;
};

int64_t wallUs() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<int64_t>(ts.tv_sec) * 1000000 + ts.tv_nsec / 1000;
}

// A number from the command line; a bad one ends the program.
double number(const char* text) {
  char* end = nullptr;
  const double v = strtod(text, &end);
  if (end == text || *end != '\0') {
    (void)fprintf(stderr, "not a number: %s\n", text);
    exit(2);
  }
  return v;
}

void setNonBlocking(int fd) {
  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL, 0) | O_NONBLOCK);
}

struct Options {
  int port = safecracker::kDefaultTcpPort;
  bool preset = false;
  int angleSrc = 0;
  int speed = 1;
  sim::LockParams params;
};

bool parseArgs(int argc, char** argv, Options& o) {
  for (int i = 1; i < argc; ++i) {
    const std::string a = argv[i];
    const bool more = i + 1 < argc;
    if (a == "--preset") {
      o.preset = true;
    } else if (a == "--speed" && more) {
      o.speed = static_cast<int>(number(argv[++i]));
    } else if (a == "--port" && more) {
      o.port = static_cast<int>(number(argv[++i]));
    } else if (a == "--seed" && more) {
      o.params.seed = static_cast<uint32_t>(number(argv[++i]));
    } else if (a == "--left" && more) {
      o.params.leftContactDeg = number(argv[++i]);
    } else if (a == "--right" && more) {
      o.params.rightContactDeg = number(argv[++i]);
    } else if (a == "--hard-stop" && more) {
      o.params.hardStopDeg = number(argv[++i]);
    } else if (a == "--angle-src" && more) {
      o.angleSrc = static_cast<int>(number(argv[++i]));
    } else if (a == "--wheel-pack") {
      o.params.wheelPack = sim::LockModelParams();
    } else {
      (void)fprintf(stderr, "unknown argument: %s\n", a.c_str());
      return false;
    }
  }
  if (o.speed < 1 || o.speed > 100) {
    (void)fprintf(stderr, "--speed must be 1 to 100\n");
    return false;
  }
  return true;
}

// Listening socket on this computer only, or -1.
int listenOn(int port) {
  const int server = socket(AF_INET, SOCK_STREAM, 0);
  int yes = 1;
  sockaddr_in addr{};
  addr.sin_family = AF_INET;
  addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
  addr.sin_port = htons(static_cast<uint16_t>(port));
  if (server < 0 ||
      setsockopt(server, SOL_SOCKET, SO_REUSEADDR, &yes, sizeof(yes)) != 0 ||
      bind(server, reinterpret_cast<sockaddr*>(&addr), sizeof(addr)) != 0 ||
      listen(server, 1) != 0) {
    return -1;
  }
  setNonBlocking(server);
  return server;
}

// The host's side of the simulated USB port: the line reader and the Wi-Fi
// setup service that share its bytes.
struct Port {
  safecracker::LineReader reader;
  safecracker::ImprovSerial& improv;
  sim::World& world;
};

// A line for the simulator alone. True if it was one, answered or not.
bool simLine(const char* line, size_t len, sim::World& world, TcpLink& link) {
  JsonDocument doc;
  if (deserializeJson(doc, line, len) != DeserializationError::Ok ||
      doc["t"] != "sim") {
    return false;
  }
  const bool ok = doc["op"] == "stop_button" && doc["pressed"].is<bool>();
  if (ok && doc["pressed"].as<bool>()) {
    world.stepper.pressStopButton();
  } else if (ok) {
    world.stepper.releaseStopButton();
  }
  doc["ok"] = ok;
  char out[safecracker::kMaxLine];
  const size_t n = serializeJson(doc, out, sizeof(out));
  link.writeLine(out, n);
  return true;
}

// Accepts a host, or reads what the connected host sent. Each byte goes to
// the Wi-Fi setup service or to the line reader, as on the robot's USB port.
void serviceHost(int server, TcpLink& link, Port& port) {
  if (link.fd < 0) {
    link.fd = accept(server, nullptr, nullptr);
    if (link.fd >= 0) {
      int yes = 1;
      setNonBlocking(link.fd);
      setsockopt(link.fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
      port.reader.reset();
    }
    return;
  }
  uint8_t buf[1024];
  const ssize_t n = recv(link.fd, buf, sizeof(buf), 0);
  if (n == 0 || (n < 0 && errno != EAGAIN && errno != EWOULDBLOCK)) {
    close(link.fd);
    link.fd = -1;
    link.out.clear();
  }
  for (ssize_t i = 0; i < n; ++i) {
    if (port.improv.feed(buf[i], port.reader.atLineStart())) {
      continue;
    }
    if (port.reader.feed(buf[i]) &&
        !simLine(port.reader.line(), port.reader.length(), port.world, link)) {
      port.world.machine.handleLine(port.reader.line(), port.reader.length());
    }
  }
}

// Tells the firmware where the simulator can be reached, as the robot does
// once it has joined a network.
void reportNetwork(sim::SimWifi& wifi, int tcpPort, const char* host,
                   safecracker::Machine& machine) {
  safecracker::NetworkInfo info{false, "", host,
                                static_cast<uint16_t>(tcpPort)};
  info.online = wifi.address(info.ip, sizeof(info.ip));
  machine.onNetwork(info);
}

}  // namespace

int main(int argc, char** argv) {
  Options o;
  if (!parseArgs(argc, argv, o)) {
    return 2;
  }
  const int server = listenOn(o.port);
  if (server < 0) {
    perror("listen");
    return 1;
  }
  TcpLink link;
  auto world = std::make_unique<sim::World>(o.params, &link);
  if (o.preset) {
    sim::presetSettings(world->store, o.params.wheelPack.has_value());
  }
  if (o.angleSrc != 0) {
    world->store.values["angle_src"] = o.angleSrc;
  }
  world->machine.begin(safecracker::ResetReason::PowerOn);
  (void)printf("safeCracker simulator on 127.0.0.1:%d, seed %u\n", o.port,
               o.params.seed);
  (void)fflush(stdout);

  sim::SimWifi wifi(world->clock);
  sim::MemCredentials credentials;
  // The simulator's name is "localhost" until one is set, so that a host
  // that follows the reported name still reaches this computer.
  sim::MemNames names;
  names.stored = "localhost";
  safecracker::HostName hostName(
      safecracker::HostName::Deps{names, names, world->stepper, world->flash});
  hostName.begin();
  safecracker::ImprovSerial improv(
      safecracker::ImprovSerial::Deps{world->clock, wifi, credentials, link,
                                      world->stepper, world->flash, hostName},
      safecracker::DeviceInfo{"safeCracker", "sim", "simulator",
                              hostName.name()});
  improv.begin();
  Port port{safecracker::LineReader(), improv, *world};
  const int64_t wall0 = wallUs();
  for (;;) {
    serviceHost(server, link, port);
    improv.tick();
    (void)hostName.tick();
    reportNetwork(wifi, o.port, hostName.name(), world->machine);
    // Advance the simulated clock to the wall clock times the speed.
    const int64_t target = (wallUs() - wall0) * o.speed;
    for (int i = 0; i < 1000 && world->clock.now < target; ++i) {
      world->step();
    }
    link.flush();
    usleep(200);
  }
}
