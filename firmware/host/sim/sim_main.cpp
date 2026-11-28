// Software-in-the-loop simulator: the firmware's Core and a simulated lock,
// serving the JSON Lines protocol on a local TCP port. The dashboard connects
// to it as it does to a robot. The `hello` reply carries "sim":true.
//
//   sc_simulator [--port N] [--seed N] [--preset] [--speed N]
//                [--left DEG] [--right DEG] [--hard-stop DEG]
//
// --preset loads the simulator's own settings, so that Start is accepted
// without sending every robot setting first. --speed N runs the simulated
// clock N times faster than real time (default 1); the host heartbeat is
// counted in simulated time, so a test must ping N times as often.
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

class TcpLink : public sc::HostLink {
 public:
  void writeLine(const char* line, size_t len) override {
    if (fd < 0) {
      return;  // no host: live lines are dropped, as on the robot
    }
    out.append(line, len);
    out.push_back('\n');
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
  int port = 8765;
  bool preset = false;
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

// Accepts a host, or reads what the connected host sent and passes each
// complete line to the firmware.
void serviceHost(int server, TcpLink& link, std::string& in,
                 sc::Machine& machine) {
  if (link.fd < 0) {
    link.fd = accept(server, nullptr, nullptr);
    if (link.fd >= 0) {
      int yes = 1;
      setNonBlocking(link.fd);
      setsockopt(link.fd, IPPROTO_TCP, TCP_NODELAY, &yes, sizeof(yes));
      in.clear();
    }
    return;
  }
  char buf[1024];
  const ssize_t n = recv(link.fd, buf, sizeof(buf), 0);
  if (n > 0) {
    in.append(buf, static_cast<size_t>(n));
  } else if (n == 0 || (errno != EAGAIN && errno != EWOULDBLOCK)) {
    close(link.fd);
    link.fd = -1;
    link.out.clear();
  }
  size_t eol = 0;
  while ((eol = in.find('\n')) != std::string::npos) {
    machine.handleLine(in.data(), eol);
    in.erase(0, eol + 1);
  }
  if (in.size() > 4 * sc::kMaxLine) {
    in.clear();  // a line that never ends is dropped
  }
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
    sim::presetSettings(world->store);
  }
  world->machine.begin(sc::ResetReason::PowerOn);
  (void)printf("safeCracker simulator on 127.0.0.1:%d, seed %u\n", o.port,
               o.params.seed);
  (void)fflush(stdout);

  std::string in;
  const int64_t wall0 = wallUs();
  for (;;) {
    serviceHost(server, link, in, world->machine);
    // Advance the simulated clock to the wall clock times the speed.
    const int64_t target = (wallUs() - wall0) * o.speed;
    for (int i = 0; i < 1000 && world->clock.now < target; ++i) {
      world->step();
    }
    link.flush();
    usleep(200);
  }
}
